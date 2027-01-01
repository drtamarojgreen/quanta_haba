#include "PageDocument.h"
#include "HabadFile.h"
#include "I18n.h"
#include "Os.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#if defined(__GLIBC__)
#include <malloc.h>
#endif

namespace haba {

namespace fs = std::filesystem;

namespace {

const size_t kUndoBytes = 64u << 20;  // beyond this (or kUndoSteps) the oldest steps are forgotten
const size_t kUndoSteps = 2000;
const size_t kSmallPage = 400;        // smaller pages are merged with a neighbour after deleting

bool continuation(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }
size_t countLines(const std::string& s) { return static_cast<size_t>(std::count(s.begin(), s.end(), '\n')); }
bool fits(const std::string& s, size_t factor) { return s.size() <= factor * kPageBytes && countLines(s) <= factor * kPageLines; }
bool endsLine(const std::string& s) { return !s.empty() && s.back() == '\n'; }
bool isAscii(const std::string& s) { return std::all_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; }); }

bool wordByte(char ch) {
    unsigned char c = static_cast<unsigned char>(ch);
    return c >= 0x80 || c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

void releaseMemory() {
#if defined(__GLIBC__)
    ::malloc_trim(0);
#endif
}

std::vector<RichText> paginate(const RichText& text) {
    std::vector<RichText> out;
    size_t pos = 0;
    for (const std::string& page : haba::paginate(text.text())) {
        out.push_back(text.substr(pos, page.size()));
        pos += page.size();
    }
    return out;
}

}  // namespace

size_t firstPageLength(const char* p, size_t n, bool end) {
    size_t pos = 0, lines = 0;
    while (pos < n) {
        const void* nl = std::memchr(p + pos, '\n', n - pos);
        size_t next = nl ? static_cast<size_t>(static_cast<const char*>(nl) - p) + 1 : n;
        if (next - pos > kMaxLineBytes) {
            if (pos > 0) return pos;
            size_t cut = kMaxLineBytes;
            while (cut > kMaxLineBytes / 2 && p[cut - 1] != ' ') --cut;
            if (p[cut - 1] != ' ') cut = kMaxLineBytes;
            while (cut > 1 && continuation(p[cut])) --cut;
            if (p[cut] == '\n' && p[cut - 1] == '\r') --cut;
            return cut;
        }
        if (!nl && !end) return 0;
        if (pos > 0 && next > kPageBytes * 3 / 2) return pos;  // a long paragraph starts the next page
        pos = next;
        if (++lines < kPageLines && pos < kPageBytes) continue;
        // The empty line after a paragraph stays with it.
        if (pos + 2 > n && !end) return 0;
        if (pos < n && p[pos] == '\n') ++pos;
        else if (pos + 1 < n && p[pos] == '\r' && p[pos + 1] == '\n') pos += 2;
        return pos;
    }
    return end ? n : 0;
}

std::vector<std::string> paginate(const std::string& text) {
    std::vector<std::string> out;
    for (size_t pos = 0; pos < text.size();) {
        size_t n = firstPageLength(text.data() + pos, text.size() - pos, true);
        out.push_back(text.substr(pos, n));
        pos += n;
    }
    return out;
}

std::string pageTitle(const std::string& text) {
    size_t b = text.find_first_not_of(" \t\r\n#*=-<>");
    if (b == std::string::npos) return "";
    size_t e = std::min(text.find_first_of("\r\n", b), text.size());
    if (e - b > 40) {
        e = b + 40;
        while (e > b && continuation(text[e])) --e;
        size_t space = text.rfind(' ', e);
        if (space != std::string::npos && space > b + 20) e = space;
    }
    std::string t = text.substr(b, e - b);
    for (char& c : t) if (static_cast<unsigned char>(c) < 0x20) c = ' ';
    return t;
}

std::string pageShape(const std::string& text) {
    const size_t width = 90;
    std::string out;
    for (size_t pos = 0; pos < text.size() && out.size() < kPageLines;) {
        size_t e = std::min(text.find('\n', pos), text.size());
        size_t len = e - pos;
        do {
            size_t row = std::min(len, width);
            out += static_cast<char>('0' + (row * 9 + width - 1) / width);
            len -= row;
        } while (len > 0 && out.size() < kPageLines);
        pos = e + 1;
    }
    return out;
}

std::string foldCase(const std::string& s) {
    std::string o = s;
    for (size_t i = 0; i < o.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(o[i]);
        if (c >= 'A' && c <= 'Z') { o[i] = static_cast<char>(c + 32); continue; }
        if (c < 0xC3 || c > 0xD0 || i + 1 >= o.size() || !continuation(o[i + 1])) continue;
        unsigned cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(o[i + 1]) & 0x3Fu), lo = cp;
        if (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7) lo = cp + 0x20;
        else if ((cp >= 0x100 && cp <= 0x12F) || (cp >= 0x132 && cp <= 0x137) || (cp >= 0x14A && cp <= 0x177)) lo = cp | 1;
        else if ((cp >= 0x139 && cp <= 0x148) || (cp >= 0x179 && cp <= 0x17E)) lo = cp + (cp & 1);
        else if (cp == 0x178) lo = 0xFF;
        else if (cp == 0x386) lo = 0x3AC;
        else if (cp >= 0x388 && cp <= 0x38A) lo = cp + 37;
        else if (cp == 0x38C) lo = 0x3CC;
        else if (cp == 0x38E || cp == 0x38F) lo = cp + 63;
        else if (cp >= 0x391 && cp <= 0x3AB && cp != 0x3A2) lo = cp + 0x20;
        else if (cp >= 0x400 && cp <= 0x40F) lo = cp + 0x50;
        else if (cp >= 0x410 && cp <= 0x42F) lo = cp + 0x20;
        o[i] = static_cast<char>(0xC0 | (lo >> 6));
        o[i + 1] = static_cast<char>(0x80 | (lo & 0x3F));
        ++i;
    }
    return o;
}

// ------------------------------------------------------------------ jobs
class PageDocument::Job {
public:
    explicit Job(PageDocument& d, bool large = true) : d_(d), large_(large) {
        if (d_.busy_.exchange(true)) throw StoreError(tr("The document is busy."));
    }
    ~Job() {
        if (large_) releaseMemory();
        d_.busy_ = false;
    }
private:
    PageDocument& d_;
    bool large_;
};

PageDocument::PageDocument(std::unique_ptr<PageStore> store) : store_(std::move(store)) {}
PageDocument::~PageDocument() = default;

size_t PageDocument::Step::bytes() const {
    size_t n = 200 + styles.size() * sizeof(styles[0]) + removed.runs().size() * sizeof(RichText::Run) + spans.size() * sizeof(TextSpan) + removed.size() + inserted.size();
    for (const auto& c : changes) n += c.removed.size() + c.inserted.size() + (c.removed.runs().size() + c.inserted.runs().size()) * sizeof(RichText::Run);
    return n;
}

void PageDocument::append(const StoredPage& p) {
    nodes_.push_back({p.id, p.title, p.shape, !p.format.empty()});
    order_.push_back(static_cast<uint32_t>(nodes_.size() - 1));
    bytes_.push_back(static_cast<uint32_t>(p.text.size()));
    total_ += p.text.size();
    nextId_ = std::max(nextId_, p.id + 1);
}

void PageDocument::createEmpty() {
    StoredPage root, page;
    root.id = page.prev = kRootPage;
    root.next = page.id = nextId_;
    store_->insert({root, page});
    {
        auto l = lock();
        append(page);
    }
    saveMeta(false);
}

void PageDocument::importFile(const std::string& path, const Progress& progress) {
    Job job(*this);
    noteSource(path);
    std::error_code ec;
    if (!fs::is_regular_file(fs::u8path(path), ec)) throw std::runtime_error(format(tr("Could not load file: {error}"), {{"error", path}}));
    // What it is counts, not what it is called; but a file called .habad has to be one.
    std::unique_ptr<HabadReader> binary;
    if (hasExtension(path, ".habad") || isHabadFile(path)) binary = std::make_unique<HabadReader>(path);
    presentation_ = binary ? binary->kind() == HabadKind::Presentation : hasExtension(path, ".haba");
    std::ifstream in(fs::u8path(path), std::ios::binary);
    if (!in) throw std::runtime_error(format(tr("Could not load file: {error}"), {{"error", path}}));
    double fileSize = std::max(1.0, std::strtod(sourceSize_.c_str(), nullptr));
    uint64_t done = 0;

    std::vector<StoredPage> batch;
    StoredPage root;
    root.id = kRootPage;
    root.next = nextId_;
    batch.push_back(root);
    PageId id = nextId_;
    size_t batchSize = 4;  // the first pages appear at once
    auto send = [&](bool last) {
        StoredPage held;  // whether another page follows it is not known yet
        if (!last) { held = std::move(batch.back()); batch.pop_back(); }
        store_->insert(batch);
        {
            auto l = lock();
            for (const auto& p : batch) if (p.id != kRootPage) append(p);
        }
        for (const auto& p : batch) done += p.text.size();
        batch.clear();
        if (!last) batch.push_back(std::move(held));
        batchSize = 64;
        if (progress && !progress(static_cast<double>(done) / fileSize)) throw StoreError(tr("Cancelled."));
    };
    auto add = [&](const RichText& text) {
        StoredPage p;
        p.id = id;
        p.prev = id == root.next ? kRootPage : id - 1;
        p.next = id + 1;
        p.title = pageTitle(text.text());
        p.shape = pageShape(text.text());
        p.text = text.text();
        p.format = text.format();
        ++id;
        batch.push_back(std::move(p));
        if (batch.size() > batchSize) send(false);
    };

    RichText page;
    while (binary && binary->next(page)) {  // keeps the pages it was saved with
        if (page.size() <= 2 * kMaxLineBytes) { if (!page.empty()) add(page); }
        else for (const RichText& p : paginate(page)) add(p);
    }
    std::string buf;
    std::vector<char> chunk(1 << 18);
    for (bool end = binary != nullptr; !end;) {
        in.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
        buf.append(chunk.data(), static_cast<size_t>(in.gcount()));
        if (in.bad()) throw std::runtime_error(format(tr("Could not load file: {error}"), {{"error", path}}));
        end = !in;
        size_t pos = 0;
        while (pos < buf.size()) {
            size_t n = firstPageLength(buf.data() + pos, buf.size() - pos, end);
            if (n == 0) break;
            add(RichText(buf.substr(pos, n)));
            pos += n;
        }
        buf.erase(0, pos);
    }
    if (id == root.next) add(RichText());  // empty file
    batch.back().next = kNoPage;
    send(true);
    saveMeta(false);
}

void PageDocument::loadGraph() {
    Job job(*this);
    std::vector<StoredNode> all = store_->graph();
    std::unordered_map<PageId, StoredNode*> byId;
    for (auto& n : all) byId[n.id] = &n;
    auto l = lock();
    auto root = byId.find(kRootPage);
    for (PageId id = root == byId.end() ? kNoPage : root->second->next; id != kNoPage;) {
        auto it = byId.find(id);
        if (it == byId.end()) throw StoreError(tr("The stored pages are damaged."));  // missing, or a cycle
        StoredNode& n = *it->second;
        nodes_.push_back({n.id, std::move(n.title), std::move(n.shape), n.formatted});
        order_.push_back(static_cast<uint32_t>(nodes_.size() - 1));
        bytes_.push_back(n.bytes);
        total_ += n.bytes;
        id = n.next;
        byId.erase(it);
    }
    if (order_.empty()) throw StoreError(tr("The stored pages are damaged."));
    for (const auto& n : all) nextId_ = std::max(nextId_, n.id + 1);
    byId.erase(kRootPage);
    for (const auto& kv : byId) store_->erase(kv.first);  // left behind by an edit that was interrupted
    Meta m = store_->meta();
    source_ = m["source"];
    sourceSize_ = m["size"];
    sourceTime_ = m["mtime"];
    presentation_ = m["kind"] == "presentation";
    lossy_ = m["lossy"] == "1";
    dirty_ = storedDirty_ = m["dirty"] == "1";
}

void PageDocument::save(const std::string& path, const Progress& progress) {
    Job job(*this);
    if (!flush()) throw StoreError(error_);
    size_t count = pageCount();
    auto report = [&](size_t i) {
        if (progress && !progress(static_cast<double>(i + 1) / static_cast<double>(count))) throw std::runtime_error(tr("Cancelled."));
    };
    if (hasExtension(path, ".haba")) presentation_ = true;
    else if (!hasExtension(path, ".habad")) presentation_ = false;
    bool styled = formatted(), lossy = false;
    if (hasExtension(path, ".habad")) {
        // The presentation editor knows no fonts: with them it is a text for this one.
        HabadWriter file(path, presentation_ && !styled ? HabadKind::Presentation : HabadKind::Text, count, total_, styled);
        for (size_t i = 0; i < count; ++i) {
            file.page(fetch(i));
            if (i % 64 == 63) report(i);
        }
        file.commit();
    } else {
        std::error_code ec;
        fs::path target = fs::weakly_canonical(fs::u8path(path), ec);  // writes through symbolic links
        if (ec) target = fs::u8path(path);
        os::AtomicFile file(target.u8string());
        std::string out;
        uint64_t written = 0;
        for (size_t i = 0; i < count; ++i) {
            out += fetch(i).text();
            if (out.size() < (1u << 18) && i + 1 < count) continue;
            file.write(out);
            written += out.size();
            out.clear();
            report(i);
        }
        if (written != total_) throw std::runtime_error(tr("The stored pages are damaged."));  // never replace the file with less
        file.commit();
        lossy = styled;
    }
    lossy_ = lossy;
    noteSource(path);
    dirty_ = false;
    saveMeta(false);
}

void PageDocument::noteSource(const std::string& path) {
    std::error_code ec;
    source_ = fs::absolute(fs::u8path(path), ec).lexically_normal().u8string();
    os::fileStamp(source_, sourceSize_, sourceTime_);
}

bool PageDocument::sourceChangedOnDisk() const {
    std::string size, time;
    return !source_.empty() && (!os::fileStamp(source_, size, time) || size != sourceSize_ || time != sourceTime_);
}

void PageDocument::saveMeta(bool dirty) {
    store_->setMeta({{"source", source_}, {"size", sourceSize_}, {"mtime", sourceTime_}, {"dirty", dirty ? "1" : "0"},
                      {"kind", presentation_ ? "presentation" : "text"}, {"lossy", lossy_ ? "1" : "0"}});
    storedDirty_ = dirty;
}

// ------------------------------------------------------------------ state
size_t PageDocument::pageCount() const { auto l = lock(); return order_.size(); }
uint64_t PageDocument::size() const { auto l = lock(); return total_; }
std::string PageDocument::title(size_t p) const { auto l = lock(); return nodes_[order_.at(p)].title; }
std::string PageDocument::shape(size_t p) const { auto l = lock(); return nodes_[order_.at(p)].shape; }
PageId PageDocument::pageId(size_t p) const { auto l = lock(); return nodes_[order_.at(p)].id; }

uint64_t PageDocument::pageStart(size_t p) const {
    auto l = lock();
    uint64_t at = 0;
    for (size_t i = 0; i < p && i < bytes_.size(); ++i) at += bytes_[i];
    return at;
}

size_t PageDocument::pageAt(uint64_t offset) const {
    auto l = lock();
    uint64_t end = 0;
    for (size_t i = 0; i < bytes_.size(); ++i) {
        end += bytes_[i];
        if (offset < end) return i;
    }
    return bytes_.empty() ? 0 : bytes_.size() - 1;
}

// ------------------------------------------------------------------ pages in memory
PageDocument::Loaded* PageDocument::loaded(PageId id) {
    for (auto& l : loaded_) if (l.id == id) return &l;
    return nullptr;
}
const PageDocument::Loaded* PageDocument::loaded(PageId id) const { return const_cast<PageDocument*>(this)->loaded(id); }

namespace {
RichText toRich(StoredPage p) {
    RichText t(std::move(p.text));
    t.setFormat(p.format);
    return t;
}
}  // namespace

void PageDocument::setCurrent(size_t page) {
    auto l = lock();
    if (order_.empty()) return;
    page = std::min(page, order_.size() - 1);
    size_t first = page - std::min(page, kNeighbours), last = std::min(order_.size() - 1, page + kNeighbours);
    std::vector<Loaded> keep;
    for (size_t i = first; i <= last; ++i) {
        PageId id = nodes_[order_[i]].id;
        const Loaded* have = loaded(id);
        keep.push_back(have ? *have : Loaded{id, toRich(store_->get(id)), false});
    }
    // Pages leaving memory are written first; if that fails they stay.
    for (const auto& old : loaded_) {
        bool stays = std::any_of(keep.begin(), keep.end(), [&](const Loaded& k) { return k.id == old.id; });
        if (!stays && old.dirty && !flush()) throw StoreError(error_);
    }
    for (auto& k : keep) if (const Loaded* have = loaded(k.id)) k.dirty = have->dirty;
    loaded_.swap(keep);
    current_ = page;
}

void PageDocument::reloadWindow() {
    try {
        setCurrent(current_);
    } catch (const StoreError& e) {
        error_ = e.what();
    }
}

size_t PageDocument::current() const { auto l = lock(); return current_; }
size_t PageDocument::loadedPages() const { auto l = lock(); return loaded_.size(); }
bool PageDocument::isLoaded(size_t p) const { auto l = lock(); return p < order_.size() && loaded(nodes_[order_[p]].id); }

bool PageDocument::formatted() const {
    auto l = lock();
    return std::any_of(order_.begin(), order_.end(), [&](uint32_t i) { return nodes_[i].formatted; });
}

const RichText& PageDocument::rich(size_t p) const {
    auto l = lock();
    const Loaded* page = loaded(nodes_[order_.at(p)].id);
    if (!page) throw StoreError("page is not loaded");
    return page->text;
}

RichText PageDocument::fetch(size_t p) {
    PageId id;
    {
        auto l = lock();
        id = nodes_[order_.at(p)].id;
        if (const Loaded* page = loaded(id)) return page->text;
    }
    return toRich(store_->get(id));
}

// ------------------------------------------------------------------ writing pages
StoredPage PageDocument::stored(size_t p, const RichText& text) const {
    const Node& n = nodes_[order_[p]];
    StoredPage s;
    s.id = n.id;
    s.prev = p > 0 ? nodes_[order_[p - 1]].id : kRootPage;
    s.next = p + 1 < order_.size() ? nodes_[order_[p + 1]].id : kNoPage;
    s.title = n.title;
    s.shape = n.shape;
    s.text = text.text();
    s.format = text.format();
    return s;
}

// Before the first edit reaches the store: from now on it holds something the file does not.
void PageDocument::beginWrite() { if (!storedDirty_) saveMeta(true); }

bool PageDocument::hasUnflushed() const {
    auto l = lock();
    return std::any_of(loaded_.begin(), loaded_.end(), [](const Loaded& p) { return p.dirty; });
}

bool PageDocument::flush() {
    auto l = lock();
    try {
        for (auto& p : loaded_) {
            if (!p.dirty) continue;
            size_t lo = current_ - std::min(current_, size_t(8));
            size_t i = order_.size();
            for (size_t k = lo; k < order_.size() && i == order_.size(); ++k) if (nodes_[order_[k]].id == p.id) i = k;
            for (size_t k = 0; k < lo && i == order_.size(); ++k) if (nodes_[order_[k]].id == p.id) i = k;
            if (i == order_.size()) continue;  // the page was merged away
            beginWrite();
            store_->put(stored(i, p.text));
            p.dirty = false;
        }
        return true;
    } catch (const StoreError& e) {
        error_ = e.what();
        return false;
    }
}

void PageDocument::writePage(size_t p, const RichText& text) {
    Node& n = nodes_[order_[p]];
    Node before = n;
    n.title = pageTitle(text.text());
    n.shape = pageShape(text.text());
    n.formatted = text.formatted();
    if (Loaded* page = loaded(n.id)) {
        page->text = text;
        page->dirty = true;
    } else {
        try {
            beginWrite();
            store_->put(stored(p, text));
        } catch (...) {
            n = before;
            throw;
        }
    }
    total_ += text.size();
    total_ -= bytes_[p];
    bytes_[p] = static_cast<uint32_t>(text.size());
}

// Replaces `count` pages by `text`, split into as many pages as it needs. Anything but a change inside one
// page is copy-on-write: new pages are stored first, then the edge of the page before them is moved (a
// single write), and only then the old pages are deleted. A crash leaves the old or the new document.
void PageDocument::rewrite(size_t first, size_t count, const RichText& text) {
    std::vector<RichText> pieces;
    if (text.empty()) { if (count == order_.size()) pieces.emplace_back(); }
    else if (fits(text.text(), 2)) pieces.push_back(text);
    else pieces = paginate(text);
    if (count == 1 && pieces.size() == 1) { writePage(first, pieces[0]); return; }

    beginWrite();
    PageId before = first > 0 ? nodes_[order_[first - 1]].id : kRootPage;
    PageId after = first + count < order_.size() ? nodes_[order_[first + count]].id : kNoPage;
    std::vector<StoredPage> batch;
    std::vector<Node> added;
    std::vector<uint32_t> sizes;
    PageId id = nextId_;
    nextId_ += static_cast<PageId>(pieces.size());  // never reused, even if storing fails
    for (size_t i = 0; i < pieces.size(); ++i, ++id) {
        StoredPage p;
        p.id = id;
        p.prev = i > 0 ? id - 1 : before;
        p.next = i + 1 < pieces.size() ? id + 1 : after;
        p.title = pageTitle(pieces[i].text());
        p.shape = pageShape(pieces[i].text());
        p.text = pieces[i].text();
        p.format = pieces[i].format();
        added.push_back({id, p.title, p.shape, pieces[i].formatted()});
        sizes.push_back(static_cast<uint32_t>(p.text.size()));
        batch.push_back(std::move(p));
        if (batch.size() == 64) { store_->insert(batch); batch.clear(); }
    }
    store_->insert(batch);

    PageId head = added.empty() ? after : added.front().id;
    StoredPage edge;
    if (first > 0) edge = stored(first - 1, fetch(first - 1));
    else edge.id = kRootPage;
    edge.next = head;
    store_->put(edge);  // the new document is in place
    if (first > 0) if (Loaded* p = loaded(edge.id)) p->dirty = false;

    std::vector<PageId> old;
    for (size_t i = first; i < first + count; ++i) {
        Node& n = nodes_[order_[i]];
        old.push_back(n.id);
        total_ -= bytes_[i];
        free_.push_back(order_[i]);
        n = Node{kNoPage, "", ""};
    }
    loaded_.erase(std::remove_if(loaded_.begin(), loaded_.end(),
                                 [&](const Loaded& p) { return std::find(old.begin(), old.end(), p.id) != old.end(); }),
                  loaded_.end());
    std::vector<uint32_t> slots;
    for (size_t i = 0; i < added.size(); ++i) {
        total_ += sizes[i];
        if (free_.empty()) { nodes_.emplace_back(); free_.push_back(static_cast<uint32_t>(nodes_.size() - 1)); }
        slots.push_back(free_.back());
        free_.pop_back();
        nodes_[slots.back()] = std::move(added[i]);
    }
    auto splice = [&](std::vector<uint32_t>& v, const std::vector<uint32_t>& with) {
        auto at = v.erase(v.begin() + static_cast<long>(first), v.begin() + static_cast<long>(first + count));
        v.insert(at, with.begin(), with.end());
    };
    splice(order_, slots);
    splice(bytes_, sizes);

    try {  // the rest is tidying up; loadGraph() does it too
        size_t next = first + slots.size();
        if (next < order_.size()) {
            store_->put(stored(next, fetch(next)));
            if (Loaded* p = loaded(after)) p->dirty = false;
        }
        for (PageId gone : old) store_->erase(gone);
    } catch (const StoreError& e) {
        error_ = e.what();
    }
}

void PageDocument::applyRaw(uint64_t offset, uint64_t length, const RichText& with) {
    size_t a = pageAt(offset), b = a;
    uint64_t startA = pageStart(a), startB = startA, end = offset + length;
    while (b + 1 < order_.size() && startB + bytes_[b] < end) startB += bytes_[b++];
    RichText last = fetch(b);
    bool wasLine = endsLine(last.text());
    RichText text = (a == b ? last : fetch(a)).substr(0, static_cast<size_t>(offset - startA));
    text.append(with);
    text.append(last, static_cast<size_t>(end - startB), std::string::npos);
    size_t first = a, count = b - a + 1;
    if (length > 0 && !text.empty()) {
        // Deleting the last line break of a page joins the next page's first line to it.
        if (wasLine && !endsLine(text.text()) && b + 1 < order_.size()) {
            text.append(fetch(b + 1));
            ++count;
        } else if (text.size() < kSmallPage) {
            RichText joined;
            auto together = [&](const RichText& x, const RichText& y) {
                joined = x;
                return fits(joined.append(y).text(), 1);
            };
            if (first + count < order_.size() && bytes_[first + count] + text.size() <= kPageBytes &&
                together(text, fetch(first + count))) {
                text = joined;
                ++count;
            } else if (first > 0 && bytes_[first - 1] + text.size() <= kPageBytes && together(fetch(first - 1), text)) {
                text = joined;
                --first;
                ++count;
            }
        }
    }
    rewrite(first, count, text);
}

// ------------------------------------------------------------------ editing
void PageDocument::edited() {
    dirty_ = true;
    ++revision_;
}

void PageDocument::pushUndo(Step s) {
    redo_.clear();
    undoBytes_ += s.bytes();
    undo_.push_back(std::move(s));
    while (undo_.size() > 1 && (undo_.size() > kUndoSteps || undoBytes_ > kUndoBytes)) {
        undoBytes_ -= std::min(undoBytes_, undo_.front().bytes());
        undo_.pop_front();
    }
}

RichText PageDocument::richRange(uint64_t offset, uint64_t length) {
    auto l = lock();
    RichText out;
    length = std::min(length, total_ - std::min(total_, offset));
    if (length == 0) return out;
    size_t p = pageAt(offset);
    uint64_t start = pageStart(p);
    for (; p < order_.size() && out.size() < length; start += bytes_[p++]) {
        size_t from = offset > start ? static_cast<size_t>(offset - start) : 0;
        out.append(fetch(p), from, static_cast<size_t>(length - out.size()));
    }
    return out;
}

CharStyle PageDocument::style(uint64_t offset, bool typed) {
    auto l = lock();
    RichText after = richRange(offset, 1);
    if (!typed) return after.styleAt(0);
    RichText before = offset > 0 ? richRange(offset - 1, 1) : RichText();
    // At the start of a line it continues what stands there; in an empty one, the line before.
    bool start = before.empty() || before.text() == "\n", empty = after.empty() || after.text() == "\n" || after.text() == "\r";
    return start && (!empty || before.empty()) ? after.styleAt(0) : before.styleAt(0);
}

bool PageDocument::replace(uint64_t offset, uint64_t length, const std::string& with) {
    CharStyle s;
    try {
        if (!with.empty() && !busy_) s = style(offset, length == 0);
    } catch (const StoreError& e) {
        error_ = e.what();
        return false;
    }
    return replace(offset, length, RichText(with, s));
}

bool PageDocument::replace(uint64_t offset, uint64_t length, const RichText& with) {
    if (busy_) { error_ = tr("The document is busy."); return false; }
    auto l = lock();
    offset = std::min(offset, total_);
    length = std::min(length, total_ - offset);
    if (length == 0 && with.empty()) return true;
    Change c{offset, RichText(), with};
    try {
        c.removed = richRange(offset, length);
        applyRaw(offset, length, with);
    } catch (const StoreError& e) {
        error_ = e.what();
        return false;
    }
    edited();

    // Typing (or deleting) character by character is one undo step, also when it overwrites.
    bool typed = !with.empty() && with.size() <= 8 && length <= 8 && (with.text() + c.removed.text()).find('\n') == std::string::npos;
    bool erased = with.empty() && length <= 8;
    Change* prev = grouping_ && redo_.empty() && !undo_.empty() && undo_.back().changes.size() == 1 ? &undo_.back().changes[0] : nullptr;
    if (prev && typed && prev->offset + prev->inserted.size() == offset) {
        prev->inserted.append(with);
        prev->removed.append(c.removed);  // followed what was typed before
    } else if (prev && erased && prev->inserted.empty() && offset + length == prev->offset) {
        prev->removed = c.removed.append(prev->removed);
        prev->offset = offset;
    } else if (prev && erased && prev->inserted.empty() && offset == prev->offset) {
        prev->removed.append(c.removed);
    } else {
        Step s;
        s.changes.push_back(std::move(c));
        pushUndo(std::move(s));
    }
    grouping_ = typed || erased;
    reloadWindow();
    return true;
}

uint64_t PageDocument::eachPage(uint64_t offset, uint64_t length, const std::function<void(RichText&, size_t, size_t)>& change, const Progress& progress) {
    uint64_t done = 0, start = 0;
    size_t page = 0;
    {
        auto l = lock();
        page = pageAt(offset);
        start = pageStart(page);
    }
    while (done < length) {
        if (progress && !progress(static_cast<double>(done) / static_cast<double>(length))) break;
        auto l = lock();
        RichText text = fetch(page);
        size_t from = static_cast<size_t>(offset + done - start), n = static_cast<size_t>(std::min<uint64_t>(length - done, text.size() - from));
        std::string before = text.format();
        change(text, from, n);
        if (text.format() != before) writePage(page, text);
        start += text.size();
        done += n;
        ++page;
    }
    return done;
}

void PageDocument::restyle(uint64_t offset, uint64_t length, const StyleChange& change, const Progress& progress) {
    offset = std::min(offset, size());
    length = std::min(length, size() - offset);
    if (length == 0) return;
    Job job(*this, length > (1u << 20));
    Step s;
    s.change = change;
    s.offset = offset;
    std::string failure;
    try {
        eachPage(offset, length, [&](RichText& text, size_t from, size_t n) {
            std::vector<std::pair<uint64_t, CharStyle>> old;
            RichText part = text.substr(from, n);
            if (!part.formatted()) old.push_back({s.length + n, CharStyle()});
            for (const RichText::Run& r : part.runs()) old.push_back({s.length + r.end, r.style});
            text.restyle(from, n, [&](CharStyle& c) { change.apply(c); });
            for (auto& o : old) {
                if (!s.styles.empty() && s.styles.back().second == o.second) s.styles.back().first = o.first;
                else s.styles.push_back(std::move(o));
            }
            s.length += n;
        }, progress);
    } catch (const StoreError& e) {
        failure = e.what();
    }
    auto l = lock();
    if (s.length > 0) {
        edited();
        pushUndo(std::move(s));
        grouping_ = false;
    }
    reloadWindow();
    if (!failure.empty()) throw StoreError(failure);
}

// Works from the last span to the first, so the positions still to come stay valid, one page at a time.
void PageDocument::applySpans(const std::vector<TextSpan>& spans, const std::function<RichText(size_t)>& with,
                              const Progress& progress, size_t& remaining) {
    remaining = spans.size();
    size_t page = pageCount();
    uint64_t start = size();
    bool placed = false;
    while (remaining > 0) {
        if (progress && !progress(1.0 - static_cast<double>(remaining) / static_cast<double>(spans.size()))) return;
        auto l = lock();
        const TextSpan& last = spans[remaining - 1];
        while (!placed || start > last.offset) {
            start -= bytes_[--page];
            placed = true;
        }
        if (last.offset + last.length > start + bytes_[page]) {  // continues on the next page
            applyRaw(last.offset, last.length, with(remaining - 1));
            --remaining;
            page = order_.size();
            start = total_;
            placed = false;
            continue;
        }
        size_t k = remaining;
        while (k > 0 && spans[k - 1].offset >= start) --k;
        RichText text = fetch(page), out;
        size_t pos = 0;
        for (size_t j = k; j < remaining; ++j) {
            size_t at = static_cast<size_t>(spans[j].offset - start);
            out.append(text, pos, at - pos);
            out.append(with(j));
            pos = at + spans[j].length;
        }
        out.append(text, pos, std::string::npos);
        rewrite(page, 1, out);
        remaining = k;
    }
}

size_t PageDocument::replaceAll(const TextQuery& q, const std::string& with, const Progress& progress) {
    if (q.text.empty()) return 0;
    Job job(*this);
    std::vector<size_t> pages = candidates(q);
    std::vector<std::vector<TextSpan>> spans;  // by page, last page first
    std::vector<RichText> removed;
    std::string failure;
    size_t page = pageCount(), total = pages.size();
    uint64_t start = size();
    // From the last page to the first, so the pages still to come keep their place.
    for (size_t c = total; c-- > 0 && failure.empty();) {
        if (progress && !progress(static_cast<double>(total - c) / static_cast<double>(total))) break;
        try {
            auto l = lock();
            while (page > pages[c]) start -= bytes_[--page];
            RichText text = fetch(page), out, old;
            std::vector<TextSpan> found = matches(text.text(), q);
            if (found.empty()) continue;
            size_t pos = 0;
            for (TextSpan& m : found) {
                size_t at = static_cast<size_t>(m.offset);
                out.append(text, pos, at - pos);
                out.append(RichText(with, text.styleAt(at)));
                old.append(text, at, m.length);
                pos = at + m.length;
                m.offset += start;
            }
            out.append(text, pos, std::string::npos);
            rewrite(page, 1, out);
            spans.push_back(std::move(found));
            removed.push_back(std::move(old));
        } catch (const StoreError& e) {
            failure = e.what();
        }
    }
    auto l = lock();
    Step s;
    s.inserted = with;
    for (size_t i = spans.size(); i-- > 0;) {
        s.spans.insert(s.spans.end(), spans[i].begin(), spans[i].end());
        s.removed.append(removed[i]);
    }
    size_t done = s.spans.size();
    if (done > 0) {  // also after an error: what was replaced can be undone
        edited();
        pushUndo(std::move(s));
        grouping_ = false;
    }
    reloadWindow();
    if (!failure.empty()) throw StoreError(failure);
    return done;
}

uint64_t PageDocument::apply(const Step& s, bool forward, const Progress& progress) {
    if (s.length > 0) {
        uint64_t done = 0;
        size_t k = 0;
        eachPage(s.offset, s.length, [&](RichText& text, size_t from, size_t n) {
            if (forward) { text.restyle(from, n, [&](CharStyle& c) { s.change.apply(c); }); return; }
            for (size_t at = 0; at < n && k < s.styles.size();) {
                size_t stop = static_cast<size_t>(std::min<uint64_t>(n, s.styles[k].first - done));
                text.restyle(from + at, stop - at, [&](CharStyle& c) { c = s.styles[k].second; });
                at = stop;
                if (done + at == s.styles[k].first) ++k;
            }
            done += n;
        }, progress);
        return s.offset;
    }
    uint64_t caret = 0;
    for (const Change& c : s.changes) {
        applyRaw(c.offset, (forward ? c.removed : c.inserted).size(), forward ? c.inserted : c.removed);
        caret = c.offset + (forward ? c.inserted : c.removed).size();
    }
    if (s.spans.empty()) return caret;
    size_t remaining = 0;
    std::vector<size_t> at;  // where the old text of every span starts in `removed`
    if (forward) {
        size_t start = 0;
        for (const TextSpan& t : s.spans) { at.push_back(start); start += t.length; }
        applySpans(s.spans, [&](size_t j) { return RichText(s.inserted, s.removed.styleAt(at[j])); }, progress, remaining);
    } else {
        std::vector<TextSpan> spans;  // where the replacements are now
        spans.reserve(s.spans.size());
        at.reserve(s.spans.size());
        uint64_t added = 0, dropped = 0;
        for (const TextSpan& t : s.spans) {
            spans.push_back({t.offset + added - dropped, static_cast<uint32_t>(s.inserted.size())});
            at.push_back(static_cast<size_t>(dropped));
            added += s.inserted.size();
            dropped += t.length;
        }
        applySpans(spans, [&](size_t j) { return s.removed.substr(at[j], s.spans[j].length); }, progress, remaining);
    }
    return s.spans.front().offset;
}

bool PageDocument::undoIsLarge(bool redo) const {
    if (redo ? redo_.empty() : undo_.empty()) return false;
    const Step& s = redo ? redo_.back() : undo_.back();
    return s.bytes() > (1u << 16) || s.length > (1u << 16);
}

std::optional<uint64_t> PageDocument::history(bool redo, const Progress& progress) {
    if (busy_ || (redo ? redo_.empty() : undo_.empty())) return std::nullopt;
    Job job(*this, undoIsLarge(redo));
    Step s;
    if (redo) { s = std::move(redo_.back()); redo_.pop_back(); }
    else { s = std::move(undo_.back()); undo_.pop_back(); undoBytes_ -= std::min(undoBytes_, s.bytes()); }
    grouping_ = false;
    uint64_t caret;
    Progress report = progress ? Progress([&](double f) { progress(f); return true; }) : Progress();  // all or nothing
    try {
        caret = apply(s, redo, report);
    } catch (...) {
        // Half done: the other steps no longer fit the text.
        undo_.clear();
        redo_.clear();
        undoBytes_ = 0;
        edited();
        reloadWindow();
        throw;
    }
    if (redo) { undoBytes_ += s.bytes(); undo_.push_back(std::move(s)); }
    else redo_.push_back(std::move(s));
    edited();
    reloadWindow();
    return caret;
}

std::optional<uint64_t> PageDocument::undo(const Progress& progress) { return history(false, progress); }
std::optional<uint64_t> PageDocument::redo(const Progress& progress) { return history(true, progress); }

// ------------------------------------------------------------------ searching
std::vector<TextSpan> PageDocument::matches(const std::string& original, const TextQuery& q) {
    std::vector<TextSpan> out;
    if (q.text.empty()) return out;
    std::string folded, needle = q.matchCase ? q.text : foldCase(q.text);
    if (!q.matchCase) folded = foldCase(original);
    const std::string& text = q.matchCase ? original : folded;
    for (size_t at = 0; (at = text.find(needle, at)) != std::string::npos;) {
        size_t end = at + needle.size();
        bool ok = !q.wholeWord || ((at == 0 || !wordByte(text[at - 1]) || !wordByte(needle.front())) &&
                                   (end == text.size() || !wordByte(text[end]) || !wordByte(needle.back())));
        if (ok) out.push_back({at, static_cast<uint32_t>(needle.size())});
        at = ok ? end : at + 1;
    }
    return out;
}

bool PageDocument::isExact(const TextQuery& q) { return !q.wholeWord && (q.matchCase || isAscii(q.text)); }

std::vector<size_t> PageDocument::candidates(const TextQuery& q) {
    auto l = lock();
    if (q.text.empty()) return {};
    if (cachedRevision_ == revision_ && cachedQuery_ == q) return cachedPages_;
    std::string probe = q.text;
    if (!q.matchCase) {  // the store folds ASCII only: ask for the longest ASCII part
        std::string folded = foldCase(q.text), run;
        probe.clear();
        for (size_t i = 0; i <= folded.size(); ++i) {
            if (i < folded.size() && static_cast<unsigned char>(folded[i]) < 0x80) { run += folded[i]; continue; }
            if (run.size() > probe.size()) probe = run;
            run.clear();
        }
    }
    std::vector<size_t> pages;
    if (probe.empty()) {
        for (size_t i = 0; i < order_.size(); ++i) pages.push_back(i);
    } else {
        if (!flush()) throw StoreError(error_);
        std::vector<uint32_t> index(nextId_, 0);
        for (size_t i = 0; i < order_.size(); ++i) index[nodes_[order_[i]].id] = static_cast<uint32_t>(i + 1);
        for (PageId id : store_->search(probe, !q.matchCase)) if (id < index.size() && index[id]) pages.push_back(index[id] - 1);
        std::sort(pages.begin(), pages.end());
    }
    cachedQuery_ = q;
    cachedRevision_ = revision_;
    cachedPages_ = pages;
    return pages;
}

std::optional<TextSpan> PageDocument::find(const TextQuery& q, uint64_t from, bool forward) {
    auto l = lock();
    std::vector<size_t> pages = candidates(q);
    if (pages.empty()) return std::nullopt;
    size_t here = pageAt(from), n = pages.size();
    // Forward: matches starting at or after `from`. Backward: matches ending at or before it.
    auto pick = [&](size_t page, bool limit) -> std::optional<TextSpan> {
        uint64_t start = pageStart(page);
        std::vector<TextSpan> found = matches(fetch(page).text(), q);
        if (!forward) std::reverse(found.begin(), found.end());
        for (TextSpan m : found) {
            m.offset += start;
            if (!limit || (forward ? m.offset >= from : m.offset + m.length <= from)) return m;
        }
        return std::nullopt;
    };
    if (forward) {
        size_t k = static_cast<size_t>(std::lower_bound(pages.begin(), pages.end(), here) - pages.begin());
        for (size_t i = 0; i <= n; ++i) {
            size_t page = pages[(k + i) % n];
            if (auto m = pick(page, i == 0 && page == here)) return m;
        }
    } else {
        size_t k = static_cast<size_t>(std::upper_bound(pages.begin(), pages.end(), here) - pages.begin());
        for (size_t i = 1; i <= n + 1; ++i) {
            size_t page = pages[(k + 2 * n - i) % n];
            if (auto m = pick(page, i == 1 && page == here)) return m;
        }
    }
    return std::nullopt;
}

std::string PageDocument::checkStore() {
    auto l = lock();
    if (!flush()) return error_;
    std::vector<StoredNode> all = store_->graph();
    if (all.size() != order_.size() + 1) return "store has " + std::to_string(all.size()) + " nodes for " + std::to_string(order_.size()) + " pages";
    if (store_->get(kRootPage).next != nodes_[order_[0]].id) return "wrong first page";
    uint64_t sum = 0;
    for (size_t i = 0; i < order_.size(); ++i) {
        StoredPage p = store_->get(nodes_[order_[i]].id), want = stored(i, toRich(p));
        std::string at = "page " + std::to_string(i) + ": ";
        if (p.prev != want.prev || p.next != want.next) return at + "wrong edges";
        if (p.text.size() != bytes_[i]) return at + "wrong size";
        if (p.format != want.format || nodes_[order_[i]].formatted == p.format.empty()) return at + "wrong format";
        if (p.title != pageTitle(p.text) || p.shape != pageShape(p.text)) return at + "stale title or shape";
        if (p.text.empty() && order_.size() > 1) return at + "empty";
        if (p.text.size() > std::max(2 * kPageBytes, kMaxLineBytes)) return at + "too long";
        sum += p.text.size();
    }
    return sum == total_ ? "" : "wrong total size";
}

}  // namespace haba
