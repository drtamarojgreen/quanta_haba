// PageDocument.h - a large text document edited page by page.
//
// The document is the concatenation of its pages, byte for byte. Only a small description of every page
// (size, title, thumbnail) stays in memory; the text of the current page and its nearest neighbours in the
// page graph is loaded from the PageStore, everything else stays there.
//
// Positions are byte offsets into the whole document. The edit methods belong to one (UI) thread; while a
// job (load, save, replaceAll) runs on another thread they refuse to do anything, but pages can be read.
#pragma once
#include "PageStore.h"
#include "RichText.h"
#include <atomic>
#include <deque>
#include <mutex>
#include <optional>

namespace haba {

// How much text makes a page: about one printed page.
const size_t kPageLines = 48;
const size_t kPageBytes = 3200;
const size_t kMaxLineBytes = 16384;  // longer lines are split between pages

// Length of the first page of `n` bytes; 0: more data is needed (never when `end`).
size_t firstPageLength(const char* p, size_t n, bool end);
std::vector<std::string> paginate(const std::string& text);
std::string pageTitle(const std::string& text);
std::string pageShape(const std::string& text);

struct TextQuery {
    std::string text;
    bool matchCase = false;
    bool wholeWord = false;
    bool operator==(const TextQuery& o) const { return text == o.text && matchCase == o.matchCase && wholeWord == o.wholeWord; }
};
// Same-length case folding: ASCII, Latin-1, Latin Extended-A, Greek and Cyrillic.
std::string foldCase(const std::string& utf8);

struct TextSpan {
    uint64_t offset = 0;
    uint32_t length = 0;
};

class PageDocument {
public:
    explicit PageDocument(std::unique_ptr<PageStore> store);
    ~PageDocument();

    // ---- jobs (any thread). `progress` gets 0..1; returning false cancels. They throw StoreError / std::runtime_error.
    using Progress = std::function<bool(double)>;
    void createEmpty();
    // Text, or a binary .habad document. save() writes the one the file name asks for.
    void importFile(const std::string& path, const Progress& progress = nullptr);
    void loadGraph();                                  // reopens a stored graph, with its unsaved edits
    void save(const std::string& path, const Progress& progress = nullptr);  // atomic; also "Save As"
    size_t replaceAll(const TextQuery& q, const std::string& with, const Progress& progress = nullptr);  // one undo step
    bool busy() const { return busy_; }

    // ---- state
    size_t pageCount() const;
    uint64_t size() const;
    bool dirty() const { return dirty_; }
    const std::string& source() const { return source_; }
    bool sourceChangedOnDisk() const;                  // somebody else wrote the file since it was read or saved
    uint64_t revision() const { return revision_; }    // changes with every edit
    std::string title(size_t page) const;
    std::string shape(size_t page) const;
    PageId pageId(size_t page) const;
    uint64_t pageStart(size_t page) const;
    size_t pageAt(uint64_t offset) const;              // the end of the document belongs to the last page

    // ---- the pages in memory: the current page and its nearest neighbours
    static constexpr size_t kNeighbours = 1;
    void setCurrent(size_t page);                      // loads and evicts pages; throws StoreError
    size_t current() const;
    bool isLoaded(size_t page) const;
    const std::string& text(size_t page) const { return rich(page).text(); }  // loaded pages only
    const RichText& rich(size_t page) const;           // with its fonts and styles
    size_t loadedPages() const;

    // ---- editing; false: busy or the store failed (see lastError()), nothing was changed
    bool replace(uint64_t offset, uint64_t length, const std::string& with);  // looks like what it replaces or follows
    bool replace(uint64_t offset, uint64_t length, const RichText& with);
    std::string textRange(uint64_t offset, uint64_t length) { return richRange(offset, length).text(); }
    RichText richRange(uint64_t offset, uint64_t length);
    // The style of the character at `offset`; `typed`: the one a character typed there gets.
    CharStyle style(uint64_t offset, bool typed);
    // Changes fonts and styles: a job for long ranges. What is done when it is cancelled or fails can be undone.
    void restyle(uint64_t offset, uint64_t length, const StyleChange& change, const Progress& progress = nullptr);
    bool formatted() const;                            // has text that is not in the usual font and style
    bool lossy() const { return lossy_; }              // was saved as plain text, without them
    // The new caret position; nothing when there is nothing to undo. Undoing a large "replace all" takes a
    // while (undoIsLarge()) and can run on another thread as a job.
    std::optional<uint64_t> undo(const Progress& progress = nullptr);
    std::optional<uint64_t> redo(const Progress& progress = nullptr);
    bool undoIsLarge(bool redo = false) const;
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    void endUndoGroup() { grouping_ = false; }         // the next typed character starts a new undo step
    bool flush();                                      // writes edited pages in memory to the store
    bool hasUnflushed() const;
    const std::string& lastError() const { return error_; }

    // ---- searching the whole document
    std::optional<TextSpan> find(const TextQuery& q, uint64_t from, bool forward = true);  // wraps around
    // Pages that can contain a match, found by the store. Exactly the pages with a match when isExact(q).
    std::vector<size_t> candidates(const TextQuery& q);
    static bool isExact(const TextQuery& q);
    static std::vector<TextSpan> matches(const std::string& text, const TextQuery& q);

    // "" when the stored graph equals the one in memory (tests).
    std::string checkStore();

    // Hold this while using text() if a job may be running.
    std::unique_lock<std::recursive_mutex> lock() const { return std::unique_lock<std::recursive_mutex>(m_); }

    PageStore& store() { return *store_; }

private:
    struct Node {
        PageId id;
        std::string title, shape;
        bool formatted = false;
    };
    struct Loaded {
        PageId id;
        RichText text;
        bool dirty = false;
    };
    struct Change {  // text at `offset` went from `removed` to `inserted`
        uint64_t offset;
        RichText removed, inserted;
    };
    struct Step {  // one undo step: a single change, or a "replace all"
        std::vector<Change> changes;
        std::vector<TextSpan> spans;  // replace all: what was replaced, ascending, in the old document
        RichText removed;             // ... the replaced texts one after the other
        std::string inserted;         // ... the replacement
        StyleChange change;           // restyle(): ...
        uint64_t offset = 0, length = 0;
        std::vector<std::pair<uint64_t, CharStyle>> styles;  // ... and what was there: end (from offset) and style
        size_t bytes() const;
    };
    class Job;
    Loaded* loaded(PageId id);
    const Loaded* loaded(PageId id) const;
    RichText fetch(size_t page);
    void rewrite(size_t first, size_t count, const RichText& text);
    void applyRaw(uint64_t offset, uint64_t length, const RichText& with);
    // Hands every page of a range to `change`, with the part of the page that is in it; returns how much was done.
    uint64_t eachPage(uint64_t offset, uint64_t length, const std::function<void(RichText&, size_t from, size_t n)>& change, const Progress& progress);
    // Last span first; returns how many spans at the front were not replaced (cancelled).
    void applySpans(const std::vector<TextSpan>& spans, const std::function<RichText(size_t)>& with, const Progress& progress,
                    size_t& remaining);
    void writePage(size_t page, const RichText& text);
    uint64_t apply(const Step& s, bool forward, const Progress& progress);
    std::optional<uint64_t> history(bool redo, const Progress& progress);
    StoredPage stored(size_t page, const RichText& text) const;
    void beginWrite();
    void reloadWindow();
    void pushUndo(Step s);
    void edited();
    void saveMeta(bool dirty);
    void noteSource(const std::string& path);
    void append(const StoredPage& p);
    size_t undoBytes_ = 0;

    std::unique_ptr<PageStore> store_;
    mutable std::recursive_mutex m_;
    std::vector<uint32_t> order_;   // node index of every page, in reading order
    std::vector<uint32_t> bytes_;   // size of every page, parallel to order_
    std::vector<Node> nodes_;
    std::vector<uint32_t> free_;    // unused entries of nodes_
    uint64_t total_ = 0;
    PageId nextId_ = kRootPage + 1;
    std::vector<Loaded> loaded_;
    size_t current_ = 0;
    std::atomic<bool> busy_{false};
    std::atomic<bool> dirty_{false};
    bool storedDirty_ = false;      // what the store's meta data says
    std::string source_, sourceSize_, sourceTime_;
    bool lossy_ = false;
    bool presentation_ = false;     // the text is a .haba presentation: noted in .habad files
    std::atomic<uint64_t> revision_{1};
    std::deque<Step> undo_;
    std::vector<Step> redo_;
    bool grouping_ = false;
    std::string error_;
    // Cached result of candidates().
    TextQuery cachedQuery_;
    uint64_t cachedRevision_ = 0;
    std::vector<size_t> cachedPages_;
};

}  // namespace haba
