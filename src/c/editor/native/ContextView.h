// ContextView.h - the context editor: large text documents, edited as a graph of pages.
//
// Only the page being edited and its nearest neighbours are in memory, laid out and spell-checked
// (PageDocument); the graph panel on the right scrolls through all pages.
#pragma once
#include "PageDocument.h"
#include "SpellChecker.h"
#include "Views.h"
#include <atomic>
#include <deque>
#include <mutex>
#include <set>
#include <thread>

namespace haba {
namespace ui {

// The sheets of paper in the middle: the current page with its neighbours above and below.
class PageEditor : public Widget {
public:
    PageEditor(Widget* parent, SpellChecker& spell);
    void setDocument(PageDocument* d);  // null: nothing to show
    void setLocked(bool locked) { locked_ = locked; update(); }  // read only while a job runs
    bool locked() const { return locked_; }

    uint64_t caret() const { return caret_; }
    uint64_t selectionStart() const { return std::min(caret_, anchor_); }
    uint64_t selectionEnd() const { return std::max(caret_, anchor_); }
    std::string selectedText() const;
    bool copy();                              // false: nothing selected, or the store failed
    void paste();
    // The style of the selected text, or of what is typed next.
    CharStyle style();
    void setTypingStyle(const CharStyle& s) { typing_ = s; update(); }
    void select(uint64_t from, uint64_t to);  // moves to it
    void goToPage(size_t page);               // its first line, with the caret
    bool insert(const std::string& text);     // replaces the selection
    bool nextMisspelling();                   // on this page or its neighbours
    // Misspelt words of a loaded page, in bytes of the page.
    const std::vector<WordSpan>& misspellings(size_t page);
    void showMenu(int x, int y);              // spelling suggestions and clipboard (widget coordinates)
    std::vector<MenuItem> menuAt(uint64_t offset);
    void setHighlight(const TextQuery& q) { highlight_ = q; update(); }
    // Around a change of the whole document (replace all): stays on the same page.
    std::pair<size_t, uint64_t> place() const;
    void restore(std::pair<size_t, uint64_t> place);

    std::function<void()> onEdited;
    std::function<void()> onMoved;            // the current page or caret changed
    std::function<void(const std::string&)> onError;
    std::function<void(bool redo)> onHistory;
    std::function<void()> onMode;             // insert or overwrite
    std::function<void(char)> onStyleKey;     // Ctrl+B, Ctrl+I, Ctrl+U

    void paint(Painter& p) override;
    void layout() override;
    bool mouseDown(const MouseEvent& e) override { return guarded([&] { return pressed(e); }); }
    bool mouseMove(const MouseEvent& e) override;
    bool mouseUp(const MouseEvent& e) override;
    bool wheel(int steps, int x, int y, Mods m) override;
    bool key(int k, Mods m) override { return guarded([&] { return handleKey(k, m); }); }
    bool claimsKey(int k, Mods m) const override;
    bool textInput(const std::string& t) override { return guarded([&] { return typed(t); }); }
    Cursor cursor(int x, int) const override { return doc_ && x < width() - kScrollbarWidth ? Cursor::IBeam : Cursor::Arrow; }

private:
    struct Row {
        uint32_t start, end;      // bytes of the page, without the line break
        int y = 0, height = 0;    // from the top of the first row
        int base = 0;             // from y to the line the letters stand on
    };
    struct Piece {                // text in one font
        uint32_t start, end;
        FontSpec font;
        bool underline;
    };
    struct Sheet {
        PageId id = kNoPage;
        uint64_t revision = 0, spellRevision = 0, format = 0;
        int width = 0;
        bool last = false;
        std::vector<Piece> pieces;
        std::vector<Row> rows;
        int height = 0;           // of all rows
        std::vector<WordSpan> wrong;
        bool checked = false;
    };
    // Pages that are not in memory come from the store. When it fails the action ends there, and says why.
    bool guarded(const std::function<bool()>& action);
    bool pressed(const MouseEvent& e);
    bool handleKey(int k, Mods m);
    bool typed(const std::string& t);
    static FontSpec font(const CharStyle& s);
    int rowHeight() const { return Painter::metrics(font(CharStyle())).lineHeight; }  // of the usual font
    Rect sheetRect() const;                   // horizontal extent of the paper
    Sheet& sheet(size_t page);
    int sheetHeight(size_t page);
    int sheetTop(size_t page);                // relative to the top of the current page; neighbours only
    void wrap(const RichText& text, int width, bool last, Sheet& s) const;
    size_t pieceOf(const Sheet& s, uint32_t local) const;
    size_t rowOf(const Sheet& s, uint32_t local) const;
    size_t rowAtY(const Sheet& s, int y) const;
    int xOf(const Sheet& s, const std::string& text, uint32_t from, uint32_t to) const;
    uint32_t byteAt(const Sheet& s, const std::string& text, const Row& r, int x) const;
    void drawText(Painter& p, const Sheet& s, const std::string& text, const Row& r, uint32_t from, uint32_t to, int x, int y, Color c) const;
    Rect bar() const { return Rect(width() - kScrollbarWidth, 0, kScrollbarWidth, height()); }
    double shownPart() const;
    void scrollToBar(int y);
    std::optional<uint64_t> hit(int x, int y);
    bool setPage(size_t page);
    void settle();                            // makes the page in the middle the current one, stops at the ends
    void showCaret(bool center = false);
    void moveCaret(uint64_t to, bool select);
    void moveRows(int rows, bool select);
    uint64_t next(uint64_t at);
    uint64_t previous(uint64_t at);
    uint64_t wordEdge(uint64_t at, bool forward);
    bool edit(uint64_t at, uint64_t length, const std::string& with);
    bool edit(uint64_t at, uint64_t length, const RichText& with);
    bool finishEdit(bool done, uint64_t caret);
    bool usesCrLf(uint64_t at) const;         // the line breaks near a position

    SpellChecker& spell_;
    PageDocument* doc_ = nullptr;
    std::vector<Sheet> sheets_;
    std::vector<WordSpan> none_;
    uint64_t caret_ = 0, anchor_ = 0;
    int scroll_ = 0;     // top of the view, relative to the top of the current page
    int goalX_ = -1;     // column kept while moving up and down
    bool dragging_ = false, draggingBar_ = false;
    std::optional<CharStyle> typing_;  // chosen without a selection, until the caret moves
    RichText copied_;                  // the clipboard has its text only
    double lastKey_ = 0;
    bool locked_ = false;
    TextQuery highlight_;
};

// The panel on the right: the page graph, drawn as small pages joined by their edges. The nearer a page is
// to the current one, the larger its preview.
class GraphPanel : public Widget {
public:
    explicit GraphPanel(Widget* parent);
    void setDocument(PageDocument* d) { doc_ = d; update(); }
    void setMatches(std::set<size_t> pages) { matches_ = std::move(pages); update(); }
    std::function<void(size_t)> onGoTo;
    std::function<void(const std::string&)> onType;  // typed while browsing ("": Enter): continue in the page
    struct Preview { size_t page; Rect rect; };
    std::vector<Preview> previews() const;    // what is visible, top to bottom

    void paint(Painter& p) override;
    bool mouseDown(const MouseEvent& e) override;
    bool mouseMove(const MouseEvent& e) override;
    bool mouseUp(const MouseEvent&) override { bar_ = false; return true; }
    void mouseLeave() override { hover_ = size_t(-1); update(); }
    bool wheel(int steps, int x, int y, Mods m) override;
    bool key(int k, Mods m) override;
    bool claimsKey(int k, Mods) const override {
        return k == KeyUp || k == KeyDown || k == KeyPageUp || k == KeyPageDown || k == KeyHome || k == KeyEnd || k == KeyReturn;
    }
    bool textInput(const std::string& t) override;
    bool paintsBackground() const override { return true; }
    Cursor cursor(int, int) const override { return Cursor::Hand; }

private:
    void go(long page);
    size_t atBar(int y) const;
    PageDocument* doc_ = nullptr;
    std::set<size_t> matches_;
    size_t hover_ = size_t(-1);
    bool bar_ = false;
};

class ContextView : public Widget {
public:
    // Survives rebuilding the view (language change).
    struct State {
        std::unique_ptr<PageDocument> doc;
        uint64_t caret = 0;
        std::string dictionary;
        bool spelling = true;
        std::vector<std::string> favorites;   // dictionaries
    };
    ContextView(Widget* parent, Host& host, PageLibrary& library, State state);
    ~ContextView() override;
    State release();                          // waits for a running job

    void start();                             // shows an empty (or recovered) document unless one is open
    bool open(const std::string& path);       // asks about unsaved changes first
    void newDocument();
    bool save(bool ask);                      // false: cancelled or failed
    bool confirmClose();                      // asks about unsaved changes; false: keep editing
    void undo() { history(false); }
    void redo() { history(true); }
    void showFind(bool replace);
    void findNext(bool forward);
    void nextMisspelling();
    void goToPageDialog();
    std::string path() const { return doc_ ? doc_->source() : std::string(); }
    std::string displayName() const;
    std::string info() const;                 // Tools > Document Info
    std::function<void(const std::string&, bool)> onSpelling;  // the user chose a dictionary, or turned checking off
    std::function<void(const std::vector<std::string>&)> onFavorites;  // ... starred dictionaries
    void restyle(const StyleChange& change);  // the selection, or what is typed next

    // A job (installing, loading, saving, replacing) runs on its own thread.
    bool busy() const { return running_; }
    void wait();                              // until it has finished
    PageDocument* document() { return doc_.get(); }
    PageEditor* editor() { return pages_; }
    GraphPanel* panel() { return graph_; }
    std::string statusText() const { return status_->text(); }

    void layout() override;
    void paint(Painter& p) override;
    bool paintsBackground() const override { return true; }

private:
    struct Job {
        std::string label;                                        // status bar
        std::function<void(const PageDocument::Progress&)> work;  // on the worker thread; throws on failure
        std::function<void(const std::string& error)> done;       // on the UI thread; "" = success
    };
    void run(Job job);
    void poll();
    void load(const std::string& path);       // "" = new or recovered document
    void adopt(std::unique_ptr<PageDocument> doc, const std::string& message);
    void closeDocument(bool discard);
    void history(bool redo);
    void fail(const std::string& title, const std::string& error);
    void showInUse(const std::string& path);
    TextQuery query() const;
    void queryChanged();
    void replaceOne();
    void replaceAll();
    void hideFind();
    void chooseDictionary(int item);
    void countMatches();
    void refreshStatus();
    void refreshStyle();
    void refreshMode();
    void toggleStyle(char which);
    void fillFonts();
    void scheduleFlush();

    Host& host_;
    PageLibrary& library_;
    SpellChecker spell_;
    std::unique_ptr<PageDocument> doc_;

    PageEditor* pages_;
    GraphPanel* graph_;
    Label *status_, *findStatus_, *spellLabel_, *findLabel_, *replaceLabel_;
    LineEdit *findEdit_, *replaceEdit_;
    Button *case_, *word_, *prev_, *next_, *replace_, *replaceAll_, *closeFind_, *findBtn_, *retry_;
    Button* mode_;                            // insert or overwrite, in the status bar
    Button *bold_, *italic_, *underline_, *copy_, *paste_;
    ComboBox *dictionary_, *font_, *size_;
    bool fontsListed_ = false;
    int toolbar_ = 0;                         // its height
    std::string plainText_;                   // file the user agreed to save without fonts and styles
    std::vector<std::string> dictionaries_;
    bool spelling_ = true;
    bool findVisible_ = false, replaceVisible_ = false;

    std::thread thread_;
    std::atomic<bool> running_{false}, finished_{false}, cancel_{false};
    std::atomic<double> progress_{0};
    double lastProgress_ = 0;
    Job job_;
    std::string jobError_;
    std::mutex logMutex_;                     // guards log_ and incoming_
    std::unique_ptr<PageDocument> incoming_;  // loaded by the job, shown as soon as it has pages
    std::deque<std::string> log_;             // output of installing TissDB, shown while nothing is open
    std::string problem_;                     // why nothing could be opened
    std::function<void()> again_;
    std::string message_;                     // last result, until the next edit
    int pollTimer_ = 0, flushTimer_ = 0, countTimer_ = 0;
};

}  // namespace ui
}  // namespace haba
