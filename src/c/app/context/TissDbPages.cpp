#include "TissDbPages.h"
#include "I18n.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <sstream>

namespace haba {

namespace fs = std::filesystem;

namespace {

const char* kPrefix = "haba_ctx_";  // names of our databases

std::string pageKey(PageId id) { return "p" + std::to_string(id); }

PageId parseKey(const std::string& s) {
    return s.size() > 1 && s[0] == 'p' ? static_cast<PageId>(std::strtoul(s.c_str() + 1, nullptr, 10)) : kNoPage;
}

// The document only knows StoreError.
template <class F>
auto guarded(F f) -> decltype(f()) {
    try {
        return f();
    } catch (const TissDbError& e) {
        throw StoreError(e.what());
    }
}

TissDbDocument encode(const StoredPage& p) {
    return {pageKey(p.id), {{"prev", pageKey(p.prev)}, {"next", pageKey(p.next)}, {"title", p.title}, {"shape", p.shape}, {"text", p.text}, {"format", p.format}}};
}

class TissDbStore : public PageStore {
public:
    // `lock`: the exclusive lock of this document.
    TissDbStore(TissDbConnector& c, std::string db, os::FileLock lock) : c_(c), db_(std::move(db)), lock_(std::move(lock)) {}

    void insert(const std::vector<StoredPage>& pages) override {
        std::vector<TissDbDocument> documents;
        documents.reserve(pages.size());
        for (const auto& p : pages) documents.push_back(encode(p));
        guarded([&] { c_.insert(db_, "pages", documents); });
    }
    void put(const StoredPage& p) override { guarded([&] { c_.put(db_, "pages", encode(p)); }); }
    StoredPage get(PageId id) override {
        auto d = guarded([&] { return c_.get(db_, "pages", pageKey(id)); });
        if (!d || !d->has("text")) throw StoreError("TissDB: page " + pageKey(id) + " is missing");
        return {id, parseKey(d->text("prev")), parseKey(d->text("next")), d->text("title"), d->text("shape"), d->text("text"), d->text("format")};
    }
    void erase(PageId id) override { guarded([&] { c_.erase(db_, "pages", pageKey(id)); }); }
    // Everything but the text: the links and previews that stay in memory.
    std::vector<StoredNode> graph() override {
        std::vector<StoredNode> out;
        for (const auto& d : guarded([&] { return c_.query(db_, "SELECT _id, next, title, shape, LENGTH(text) AS bytes, LENGTH(format) AS styled FROM pages"); }))
            out.push_back({parseKey(d.id), parseKey(d.text("next")), d.text("title"), d.text("shape"), static_cast<uint32_t>(d.number("bytes")), d.number("styled") > 0});
        return out;
    }
    // INSTR, not LIKE: in an unpatched TissDB (docs/tissdb_patch.md), LIKE does not match across the line breaks of a page.
    std::vector<PageId> search(const std::string& probe, bool foldCase) override {
        std::vector<PageId> out;
        std::string where = std::string("INSTR(") + (foldCase ? "LOWER(text)" : "text") + ", ?) > 0";
        for (const auto& d : guarded([&] { return c_.query(db_, "SELECT _id FROM pages WHERE " + where, {probe}); })) out.push_back(parseKey(d.id));
        return out;
    }
    Meta meta() override {
        Meta m;
        if (auto d = guarded([&] { return c_.get(db_, "meta", "document"); }))
            for (const auto& f : d->fields) if (f.second.text()) m[f.first] = *f.second.text();
        return m;
    }
    void setMeta(const Meta& m) override {
        TissDbDocument d{"document", {}};
        for (const auto& kv : m) d.fields[kv.first] = kv.second;
        guarded([&] { c_.put(db_, "meta", d); });
    }
    void drop() override { guarded([&] { c_.dropDatabase(db_); }); }

private:
    TissDbConnector& c_;
    std::string db_;
    os::FileLock lock_;
};

}  // namespace

// ------------------------------------------------------------------ library
namespace {
os::FileLock lockGraph(const std::string& home, const std::string& db) {  // held() is false when another editor has it
    std::error_code ec;
    fs::create_directories(fs::u8path(home) / "run", ec);
    os::FileLock lock;
    lock.lock((fs::u8path(home) / "run" / (db + ".lock")).u8string(), true, false);
    return lock;
}
}  // namespace

void TissDbLibrary::prepare(const Log& log) { guarded([&] { db_.connect(log); }); }

std::unique_ptr<PageStore> TissDbLibrary::create() {
    static std::random_device rd;
    std::ostringstream name;
    name << kPrefix << std::hex << std::chrono::system_clock::now().time_since_epoch().count() << "_" << (rd() & 0xffff);
    std::string db = name.str();
    return guarded([&] {
        auto store = std::make_unique<TissDbStore>(db_, db, lockGraph(db_.options().home, db));
        db_.createDatabase(db);
        db_.createCollection(db, "pages");
        db_.createCollection(db, "meta");
        return store;
    });
}

std::unique_ptr<PageStore> TissDbLibrary::find(const std::string& source) {
    std::vector<std::string> names;
    for (const auto& name : guarded([&] { return db_.databases(); }))
        if (name.rfind(kPrefix, 0) == 0) names.push_back(name);
    prune(names);
    for (const auto& db : names) {
        Meta m = TissDbStore(db_, db, os::FileLock()).meta();
        if (m.empty() || m["source"] != source || (source.empty() && m["dirty"] != "1")) continue;
        os::FileLock lock = lockGraph(db_.options().home, db);
        if (!lock.held() && source.empty()) continue;
        if (!lock.held()) throw StoreInUse(format(tr("{path} is already open in another editor window."), {{"path", source}}));
        return std::make_unique<TissDbStore>(db_, db, std::move(lock));
    }
    return nullptr;
}

bool TissDbLibrary::inUse(const std::string& source) {
    try {
        for (const auto& db : db_.databases())
            if (db.rfind(kPrefix, 0) == 0 && TissDbStore(db_, db, os::FileLock()).meta()["source"] == source && !lockGraph(db_.options().home, db).held()) return true;
    } catch (const std::exception&) {  // opening it will tell
    }
    return false;
}

void TissDbLibrary::prune(const std::vector<std::string>& databases) {
    // Names start with the creation time: newest first.
    std::vector<std::string> sorted(databases.rbegin(), databases.rend());
    std::sort(sorted.begin(), sorted.end(), std::greater<std::string>());
    uint64_t total = 0;
    for (const auto& db : sorted) {
        std::error_code ec;
        {
            os::FileLock lock = lockGraph(db_.options().home, db);
            if (!lock.held()) continue;  // open in another editor
            TissDbStore store(db_, db, std::move(lock));
            Meta m = store.meta();
            if (m["dirty"] == "1") continue;  // unsaved edits are never dropped
            fs::path data = fs::u8path(db_.options().home) / "data" / db;
            uint64_t size = fs::file_size(data / "wal.log", ec);
            if (ec) size = std::strtoull(m["size"].c_str(), nullptr, 10);
            total += size;
            // wal.log keeps every version of every page; opening the file again starts a new one.
            uint64_t text = std::strtoull(m["size"].c_str(), nullptr, 10);
            if (!m["source"].empty() && total <= cacheLimit && size <= 4 * text + (8u << 20)) continue;
            store.drop();
        }
        fs::remove(fs::u8path(db_.options().home) / "run" / (db + ".lock"), ec);
    }
}

}  // namespace haba
