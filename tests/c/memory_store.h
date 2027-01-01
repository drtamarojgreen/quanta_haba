// memory_store.h - an in-memory PageStore for tests. The "database" outlives the store, so a test can
// drop a document at any moment and open what was stored, as after a crash.
#pragma once
#include "PageStore.h"
#include <mutex>

namespace haba {

struct MemoryDatabase {
    std::map<PageId, StoredPage> pages;
    Meta meta;
    std::mutex m;
    int reads = 0, writes = 0;
    std::vector<PageId> read;  // the pages asked for, in order
    int failAfterWrites = -1;  // >= 0: this many writes still succeed, then everything fails
    bool dropped = false;
};

class MemoryStore : public PageStore {
public:
    explicit MemoryStore(std::shared_ptr<MemoryDatabase> db) : db_(std::move(db)) {}
    void insert(const std::vector<StoredPage>& pages) override {
        for (const auto& p : pages) {
            auto l = write();
            if (!db_->pages.emplace(p.id, p).second) throw StoreError("duplicate page");
        }
    }
    void put(const StoredPage& p) override { auto l = write(); db_->pages[p.id] = p; }
    StoredPage get(PageId id) override {
        std::lock_guard<std::mutex> l(db_->m);
        if (db_->failAfterWrites == 0) throw StoreError("store is down");
        ++db_->reads;
        db_->read.push_back(id);
        auto it = db_->pages.find(id);
        if (it == db_->pages.end()) throw StoreError("no page " + std::to_string(id));
        return it->second;
    }
    void erase(PageId id) override { auto l = write(); db_->pages.erase(id); }
    std::vector<StoredNode> graph() override {
        std::lock_guard<std::mutex> l(db_->m);
        std::vector<StoredNode> out;
        for (const auto& kv : db_->pages)
            out.push_back({kv.first, kv.second.next, kv.second.title, kv.second.shape, static_cast<uint32_t>(kv.second.text.size()), !kv.second.format.empty()});
        return out;
    }
    std::vector<PageId> search(const std::string& probe, bool fold) override {
        std::lock_guard<std::mutex> l(db_->m);
        std::vector<PageId> out;
        for (const auto& kv : db_->pages) {
            std::string t = kv.second.text;
            if (fold) for (char& c : t) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
            if (t.find(probe) != std::string::npos) out.push_back(kv.first);
        }
        return out;
    }
    Meta meta() override { std::lock_guard<std::mutex> l(db_->m); return db_->meta; }
    void setMeta(const Meta& m) override { auto l = write(); db_->meta = m; }
    void drop() override { std::lock_guard<std::mutex> l(db_->m); db_->pages.clear(); db_->meta.clear(); db_->dropped = true; }

private:
    std::unique_lock<std::mutex> write() {
        std::unique_lock<std::mutex> l(db_->m);
        if (db_->failAfterWrites == 0) throw StoreError("store is down");
        if (db_->failAfterWrites > 0) --db_->failAfterWrites;
        ++db_->writes;
        return l;
    }
    std::shared_ptr<MemoryDatabase> db_;
};

class MemoryLibrary : public PageLibrary {
public:
    std::vector<std::shared_ptr<MemoryDatabase>> databases;
    std::string failure;  // prepare() fails with this message
    std::string busy;     // this file is open in another editor
    int prepared = 0;
    bool inUse(const std::string& source) override { return !busy.empty() && source == busy; }
    bool installed = true;
    bool available() const override { return installed; }
    void prepare(const Log& log) override {
        ++prepared;
        log("Preparing the test store");
        if (!failure.empty()) throw StoreError(failure);
    }
    std::unique_ptr<PageStore> create() override {
        databases.push_back(std::make_shared<MemoryDatabase>());
        return std::make_unique<MemoryStore>(databases.back());
    }
    std::unique_ptr<PageStore> find(const std::string& source) override {
        if (inUse(source)) throw StoreInUse(source + " is already open in another editor window.");
        for (auto& db : databases) {
            if (db->meta.empty() || db->meta["source"] != source || (source.empty() && db->meta["dirty"] != "1")) continue;
            return std::make_unique<MemoryStore>(db);
        }
        return nullptr;
    }
    std::string description() const override { return "memory"; }
};

}  // namespace haba
