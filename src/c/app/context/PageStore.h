// PageStore.h - where the context editor keeps the pages of a document.
//
// A document is a graph: every page is a node holding its text and `prev`/`next` edges. Page kRootPage
// is an empty sentinel whose `next` edge points at the first page. TissDbStore.h keeps the graph in
// TissDB; the tests use an in-memory store.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace haba {

using PageId = uint32_t;
const PageId kNoPage = 0;
const PageId kRootPage = 1;

struct StoredPage {
    PageId id = kNoPage, prev = kNoPage, next = kNoPage;
    std::string title;  // first words of the page, shown in the graph panel
    std::string shape;  // one digit per printed row: how full it is (thumbnail)
    std::string text;   // exact bytes of this part of the document
    std::string format; // RichText::format()
};

struct StoredNode {  // a page without its text
    PageId id = kNoPage, next = kNoPage;
    std::string title, shape;
    uint32_t bytes = 0;
    bool formatted = false;
};

class StoreError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class StoreInUse : public StoreError {  // another editor has the document open
public:
    using StoreError::StoreError;
};

using Meta = std::map<std::string, std::string>;

// All methods throw StoreError. Implementations are safe to call from several threads.
class PageStore {
public:
    virtual ~PageStore() = default;
    virtual void insert(const std::vector<StoredPage>& pages) = 0;  // new ids only
    virtual void put(const StoredPage& page) = 0;                   // creates or replaces
    virtual StoredPage get(PageId id) = 0;
    virtual void erase(PageId id) = 0;
    virtual std::vector<StoredNode> graph() = 0;                    // every node, any order
    // Pages containing `probe` (non-empty). With foldCase, `probe` is lower-case ASCII and ASCII case is ignored.
    virtual std::vector<PageId> search(const std::string& probe, bool foldCase) = 0;
    virtual Meta meta() = 0;
    virtual void setMeta(const Meta& m) = 0;
    virtual void drop() = 0;                                        // deletes the whole graph
};

// Meta keys: "source" (absolute path or ""), "size", "mtime" (of the source when it was read or saved),
// "dirty" ("1": the graph has edits that are not in the source file), "kind" ("text" or "presentation"),
// "lossy" ("1": the source was saved as plain text, without the fonts and sizes the graph has).
class PageLibrary {
public:
    virtual ~PageLibrary() = default;
    using Log = std::function<void(const std::string&)>;
    // False: what it needs has to be installed first (TissDB), and prepare() would fail.
    virtual bool available() const { return true; }
    // Makes the library usable; may start TissDB. Throws StoreError.
    virtual void prepare(const Log& log) = 0;
    virtual std::unique_ptr<PageStore> create() = 0;
    // The graph kept for a source file (null: none); "" finds an unsaved document that never had a file.
    // Throws StoreInUse when another editor has it open.
    virtual std::unique_ptr<PageStore> find(const std::string& source) = 0;
    // Whether find() would throw StoreInUse. Only after prepare(); does not throw.
    virtual bool inUse(const std::string& source) { (void)source; return false; }
    virtual std::string description() const = 0;  // status bar, e.g. "TissDB 127.0.0.1:9886"
    virtual void cancel() {}                      // from another thread: makes prepare() give up
};

}  // namespace haba
