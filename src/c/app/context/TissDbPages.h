// TissDbPages.h - keeps the pages of the context editor's documents in TissDB, through the connector.
// Each document is a database of its own: collection "pages" has one document per page (links, preview, text),
// "meta" one about the source file.
#pragma once
#include "PageStore.h"
#include "TissDbConnector.h"

namespace haba {

class TissDbLibrary : public PageLibrary {
public:
    explicit TissDbLibrary(TissDbOptions options) : db_(std::move(options)) {}
    bool available() const override { return db_.available(); }
    void prepare(const Log& log) override;
    std::unique_ptr<PageStore> create() override;
    std::unique_ptr<PageStore> find(const std::string& source) override;
    bool inUse(const std::string& source) override;
    std::string description() const override { return db_.description(); }
    void cancel() override { db_.cancel(); }
    TissDbConnector& connector() { return db_; }

    // Documents without unsaved edits are only a cache; beyond this many bytes the oldest are dropped.
    uint64_t cacheLimit = 64u << 20;

private:
    void prune(const std::vector<std::string>& databases);
    TissDbConnector db_;
};

}  // namespace haba
