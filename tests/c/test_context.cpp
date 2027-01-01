// Tests for the context editor's core (src/c/app/context): paging, the page graph, the pages kept in
// memory, editing, undo, find and replace, crash safety, spell checking, and TissDB itself.
#include "simple_test_framework.h"
#include "HababIO.h"  // crc32
#include "HabadFile.h"
#include "PageDocument.h"
#include "SpellChecker.h"
#include "TissDbPages.h"
#include "memory_store.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <set>
#include <sstream>
#include <thread>
#if !defined(_WIN32)
#include <sys/stat.h>
#include <unistd.h>
#endif

using namespace haba;
namespace fs = std::filesystem;

namespace {

void setEnv(const std::string& name, const std::string& value) {
#if defined(_WIN32)
    _putenv_s(name.c_str(), value.c_str());
#else
    ::setenv(name.c_str(), value.c_str(), 1);
#endif
}

const bool kWindows =
#if defined(_WIN32)
    true;
#else
    false;
#endif

struct TempDir {
    fs::path path;
    TempDir() {
        std::random_device rd;
        do path = fs::temp_directory_path() / fs::u8path("haba-context-\xC3\xBC\xE6\x97\xA5-" + std::to_string(rd())); while (!fs::create_directory(path));
        path = fs::canonical(path);
    }
    ~TempDir() { std::error_code ec; fs::remove_all(path, ec); }
    std::string file(const std::string& name) const { return (path / fs::u8path(name)).make_preferred().u8string(); }  // UTF-8
};

void writeFile(const std::string& path, const std::string& text) { std::ofstream(fs::u8path(path), std::ios::binary) << text; }
std::string readFile(const std::string& path) {
    std::ifstream f(fs::u8path(path), std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::string sample(size_t lines, unsigned seed = 1) {
    static const char* words[] = {"the", "graph", "page", "Garden", "keeps", "only", "its", "neighbours", "while", "you", "write", "\xC3\x89tude"};
    std::mt19937 rng(seed);
    std::string out;
    for (size_t i = 0; i < lines; ++i) {
        if (i % 40 == 0) out += "Chapter " + std::to_string(i / 40) + "\n";
        size_t n = rng() % 18;
        for (size_t k = 0; k < n; ++k) out += std::string(k ? " " : "") + words[rng() % 12];
        out += "\n";
    }
    return out;
}

struct Fixture {
    TempDir dir;
    std::shared_ptr<MemoryDatabase> db = std::make_shared<MemoryDatabase>();
    std::unique_ptr<PageDocument> doc;
    explicit Fixture(const std::string& text) {
        writeFile(dir.file("doc.txt"), text);
        doc = std::make_unique<PageDocument>(std::make_unique<MemoryStore>(db));
        doc->importFile(dir.file("doc.txt"));
        doc->setCurrent(0);
    }
    std::string all() { return doc->textRange(0, doc->size()); }
    void reopen() {
        doc = std::make_unique<PageDocument>(std::make_unique<MemoryStore>(db));
        doc->loadGraph();
        doc->setCurrent(0);
    }
};

// What the stored graph says the document is, ignoring everything in memory.
std::string storedText(const std::shared_ptr<MemoryDatabase>& db) {
    std::string out;
    for (PageId id = db->pages.at(kRootPage).next; id != kNoPage; id = db->pages.at(id).next) out += db->pages.at(id).text;
    return out;
}

// ------------------------------------------------------------------ paging
bool Context_PagesAreCutAtLineEnds() {
    std::string text = sample(500);
    size_t pos = 0, pages = 0;
    while (pos < text.size()) {
        size_t n = firstPageLength(text.data() + pos, text.size() - pos, true);
        ASSERT_TRUE(n > 0);
        std::string page = text.substr(pos, n);
        ASSERT_TRUE(page.back() == '\n');
        ASSERT_TRUE(page.size() <= kPageBytes * 3 / 2);
        ASSERT_TRUE(static_cast<size_t>(std::count(page.begin(), page.end(), '\n')) <= kPageLines + 1);
        pos += n;
        ++pages;
    }
    ASSERT_TRUE(pages >= 500 / kPageLines);
    // Not enough data to tell where the page ends.
    ASSERT_EQ(size_t(0), firstPageLength("short\n", 6, false));
    ASSERT_EQ(size_t(6), firstPageLength("short\n", 6, true));
    // One endless line is cut after a space, never inside a character.
    std::string longLine;
    while (longLine.size() < 3 * kMaxLineBytes) longLine += "\xE6\x97\xA5\xE6\x9C\xAC";
    size_t n = firstPageLength(longLine.data(), longLine.size(), true);
    ASSERT_TRUE(n <= kMaxLineBytes && n % 3 == 0);
    longLine.replace(kMaxLineBytes - 103, 3, "   ");
    ASSERT_EQ(kMaxLineBytes - 100, firstPageLength(longLine.data(), longLine.size(), true));
    return true;
}

bool Context_TitlesAndShapes() {
    ASSERT_EQ(std::string("Chapter one"), pageTitle("\n\n  ## Chapter one\r\nText"));
    ASSERT_EQ(std::string(""), pageTitle("\n \n"));
    std::string t = pageTitle(std::string(200, 'x'));
    ASSERT_EQ(size_t(40), t.size());
    ASSERT_EQ(std::string("901"), pageShape(std::string(90, 'a') + "\n\nab\n"));
    ASSERT_EQ(std::string("992"), pageShape(std::string(200, 'a')));
    return true;
}

bool Context_ImportKeepsEveryByte() {
    std::string binary;
    for (int i = 0; i < 70000; ++i) binary += static_cast<char>((i * 7919) >> 3);
    for (const std::string& text : {std::string(), std::string("x"), std::string("\n"), std::string("no newline at end"), sample(3000),
                                    std::string("a\r\nb\r\n"), binary, std::string(100000, 'q'), std::string(5000, '\n')}) {
        Fixture f(text);
        ASSERT_EQ(text.size(), f.doc->size());
        ASSERT_TRUE(f.all() == text);
        ASSERT_EQ(std::string(), f.doc->checkStore());
        ASSERT_TRUE(!f.doc->dirty());
        f.reopen();
        ASSERT_TRUE(f.all() == text);
    }
    return true;
}

// ------------------------------------------------------------------ fonts and styles
std::string errorOf(const std::function<void()>& f) {
    try { f(); } catch (const std::exception& e) { return e.what(); }
    return "";
}

CharStyle randomStyle(std::mt19937& r) {
    CharStyle c;
    c.bold = r() % 2;
    c.italic = r() % 3 == 0;
    c.underline = r() % 4 == 0;
    c.size = r() % 3 ? 0 : 8 + static_cast<int>(r() % 30);
    if (r() % 3 == 0) c.font = r() % 2 ? "DejaVu Serif" : "Font: 12;b";
    c.font.erase(std::remove(c.font.begin(), c.font.end(), ';'), c.font.end());
    return c;
}
StyleChange all(const CharStyle& c) { return {c.bold, c.italic, c.underline, c.size, c.font}; }

bool Rich_MatchesAStylePerCharacter() {
    std::mt19937 r(5);
    RichText t;
    std::vector<CharStyle> want;
    for (int i = 0; i < 3000; ++i) {
        size_t at = t.size() ? r() % (t.size() + 1) : 0, n = std::min<size_t>(r() % 12, t.size() - at);
        if (r() % 3 && t.size() < 300) {  // insert
            CharStyle c = r() % 3 ? randomStyle(r) : CharStyle();
            RichText next = t.substr(0, at);
            next.append(RichText(std::string(n + 1, 'x'), c)).append(t, at);
            t = next;
            want.insert(want.begin() + static_cast<long>(at), n + 1, c);
        } else if (r() % 2) {  // erase
            RichText next = t.substr(0, at);
            next.append(t, at + n);
            t = next;
            want.erase(want.begin() + static_cast<long>(at), want.begin() + static_cast<long>(at + n));
        } else {
            StyleChange change;
            if (r() % 2) change.bold = r() % 2;
            else change.size = r() % 2 ? 0 : 20;
            t.restyle(at, n, [&](CharStyle& c) { change.apply(c); });
            for (size_t k = at; k < at + n; ++k) change.apply(want[k]);
        }
        ASSERT_EQ(want.size(), t.size());
        for (size_t k = 0; k < want.size(); ++k) ASSERT_TRUE(t.styleAt(k) == want[k]);
        for (size_t k = 1; k < t.runs().size(); ++k) ASSERT_TRUE(!(t.runs()[k].style == t.runs()[k - 1].style));
        ASSERT_TRUE(t.formatted() == std::any_of(want.begin(), want.end(), [](const CharStyle& c) { return !c.plain(); }));
        RichText again(t.text());
        ASSERT_TRUE(again.setFormat(t.format()) && again.format() == t.format());
    }
    RichText five("12345");
    for (const char* bad : {"5:", "6:b", "4:b", "5:b;", "0:b;5", "5:x", "5:s", "5:s0", "5:s99999999999", "99999999999999999999:b", "b", ";", "2:b;;3", "-5:b"}) {
        bool valid = five.setFormat(bad);
        ASSERT_TRUE(valid == (std::string(bad) == "5:") && !five.formatted());
    }
    return true;
}

bool Context_StyledEditsUndoAndReopen() {
    Fixture f(sample(700));
    std::mt19937 r(11);
    std::string text = f.all();
    std::vector<CharStyle> want(text.size());
    using State = std::pair<std::string, std::vector<CharStyle>>;
    std::vector<State> history{{text, want}};
    auto same = [&] {
        RichText now = f.doc->richRange(0, f.doc->size());
        if (now.text() != text || f.doc->formatted() != now.formatted()) return false;
        size_t k = 0;
        for (const auto& run : now.runs()) for (; k < run.end; ++k) if (!(want[k] == run.style)) return false;
        return now.formatted() || std::all_of(want.begin(), want.end(), [](const CharStyle& c) { return c.plain(); });
    };
    for (int i = 0; i < 120; ++i) {
        size_t at = r() % text.size(), n = std::min<size_t>(r() % (i % 10 ? 200 : 20000), text.size() - at);
        f.doc->setCurrent(f.doc->pageAt(at));
        f.doc->endUndoGroup();
        if (r() % 2) {
            StyleChange c = all(randomStyle(r));
            if (n == 0) continue;
            f.doc->restyle(at, n, c);
            for (size_t k = at; k < at + n; ++k) c.apply(want[k]);
        } else {
            CharStyle c = randomStyle(r);
            std::string with = sample(static_cast<int>(r() % 6), i);
            if (n == 0 && with.empty()) continue;
            ASSERT_TRUE(f.doc->replace(at, n, RichText(with, c)));
            text.replace(at, n, with);
            want.erase(want.begin() + static_cast<long>(at), want.begin() + static_cast<long>(at + n));
            want.insert(want.begin() + static_cast<long>(at), with.size(), c);
        }
        history.push_back({text, want});
        ASSERT_TRUE(same());
        if (i % 20 == 0) ASSERT_EQ(std::string(), f.doc->checkStore());
    }
    size_t last = history.size() - 1;
    for (size_t i = last; i-- > 0;) { ASSERT_TRUE(f.doc->undo()); std::tie(text, want) = history[i]; ASSERT_TRUE(same()); }
    ASSERT_TRUE(!f.doc->formatted());
    for (size_t i = 1; i <= last; ++i) { ASSERT_TRUE(f.doc->redo()); std::tie(text, want) = history[i]; ASSERT_TRUE(same()); }
    ASSERT_EQ(std::string(), f.doc->checkStore());
    ASSERT_TRUE(f.doc->flush());
    f.reopen();
    ASSERT_TRUE(same());

    // Files: .habad keeps everything, plain text only the text - and is not shown with styles again.
    TempDir dir;
    std::string habad = dir.file("s.habad"), txt = dir.file("s.txt");
    f.doc->save(habad);
    ASSERT_TRUE(!f.doc->lossy() && readHabad(habad) == text);
    auto db = std::make_shared<MemoryDatabase>();
    PageDocument again(std::make_unique<MemoryStore>(db));
    again.importFile(habad);
    ASSERT_TRUE(again.richRange(0, again.size()).format() == f.doc->richRange(0, f.doc->size()).format() && again.pageCount() == f.doc->pageCount());
    std::string good = readFile(habad);
    for (size_t i = 0; i < good.size(); i += 997) {
        std::string bad = good;
        bad[i] = static_cast<char>(bad[i] ^ 4);
        writeFile(dir.file("bad.habad"), bad);
        ASSERT_TRUE(!errorOf([&] { readHabad(dir.file("bad.habad")); }).empty());
    }
    again.save(txt);
    ASSERT_TRUE(again.lossy() && readFile(txt) == text);
    PageDocument reopened(std::make_unique<MemoryStore>(db));
    reopened.loadGraph();
    ASSERT_TRUE(reopened.lossy());
    return true;
}

bool Context_NewTextLooksLikeItsSurroundings() {
    Fixture f("one two\nthree\n\nfour");
    StyleChange bold;
    bold.bold = true;
    f.doc->restyle(4, 3, bold);                                   // "two"
    ASSERT_TRUE(f.doc->style(4, false).bold && !f.doc->style(4, true).bold && f.doc->style(7, true).bold && !f.doc->style(8, true).bold);
    f.doc->restyle(8, 5, bold);                                   // "three"
    ASSERT_TRUE(f.doc->style(8, true).bold);                      // at the start of the line
    ASSERT_TRUE(f.doc->replace(13, 0, "!"));
    ASSERT_TRUE(f.doc->style(13, false).bold);
    ASSERT_TRUE(f.doc->replace(4, 3, "zwei"));                    // replaces: looks like it
    ASSERT_TRUE(f.doc->style(4, false).bold && f.doc->style(7, false).bold && !f.doc->style(8, false).bold);
    TextQuery q;
    q.text = "e";
    std::string before = f.doc->richRange(0, f.doc->size()).format(), text = f.all();
    ASSERT_EQ(size_t(4), f.doc->replaceAll(q, "EE"));
    ASSERT_EQ(std::string("onEE zwEEi\nthrEEEE!\n\nfour"), f.all());
    ASSERT_TRUE(!f.doc->style(2, false).bold && f.doc->style(7, false).bold);
    std::string after = f.doc->richRange(0, f.doc->size()).format();
    ASSERT_TRUE(f.doc->undo() && f.all() == text && f.doc->richRange(0, f.doc->size()).format() == before);
    ASSERT_TRUE(f.doc->redo() && f.doc->richRange(0, f.doc->size()).format() == after);
    // Cancelled: what was done can be undone.
    Fixture g(sample(2000));
    int calls = 0;
    g.doc->restyle(0, g.doc->size(), bold, [&](double) { return ++calls < 4; });
    ASSERT_TRUE(g.doc->style(0, false).bold && !g.doc->style(g.doc->size() - 1, false).bold);
    ASSERT_TRUE(g.doc->undo() && !g.doc->formatted());
    ASSERT_EQ(std::string(), g.doc->checkStore());
    return true;
}

// ------------------------------------------------------------------ binary documents
bool Habad_KeepsEveryByteAndThePages() {
    TempDir dir;
    std::string path = dir.file("d.habad"), binary;
    for (int i = 0; i < 70000; ++i) binary += static_cast<char>((i * 7919) >> 3);
    for (const std::string& text : {std::string(), std::string("x"), sample(3000), std::string("a\r\nb\r\n"), binary, std::string(100000, 'q')}) {
        writeHabad(path, HabadKind::Presentation, text);
        HabadKind kind = HabadKind::Text;
        ASSERT_TRUE(isHabadFile(path) && readHabad(path, &kind) == text && kind == HabadKind::Presentation);
        Fixture f(text);
        f.doc->setCurrent(f.doc->pageCount() / 2);
        ASSERT_TRUE(f.doc->replace(f.doc->pageStart(f.doc->current()), 0, "edited\n"));
        std::string now = f.all();
        f.doc->save(path);
        ASSERT_TRUE(!f.doc->dirty() && f.doc->source() == path && readHabad(path, &kind) == now && kind == HabadKind::Text);
        auto db = std::make_shared<MemoryDatabase>();
        PageDocument again(std::make_unique<MemoryStore>(db));
        again.importFile(path);
        ASSERT_TRUE(again.textRange(0, again.size()) == now);
        if (!text.empty()) {
            ASSERT_EQ(f.doc->pageCount(), again.pageCount());
            for (size_t i = 0; i < again.pageCount(); ++i) ASSERT_EQ(f.doc->pageStart(i), again.pageStart(i));
        }
        ASSERT_EQ(std::string(), again.checkStore());
        again.save(dir.file("d.txt"));  // and back to plain text
        ASSERT_TRUE(readFile(dir.file("d.txt")) == now);
    }
    return true;
}

bool Habad_DamageIsNoticed() {
    TempDir dir;
    std::string path = dir.file("d.habad"), text = sample(120);
    writeHabad(path, HabadKind::Text, text);
    std::string good = readFile(path);
    auto opens = [&](const std::string& bytes) {
        writeFile(path, bytes);
        return errorOf([&] { readHabad(path); }).empty();
    };
    ASSERT_TRUE(opens(good));
    for (size_t i = 0; i < good.size(); i += i < 60 ? 1 : 37) {
        std::string bad = good;
        bad[i] = static_cast<char>(bad[i] ^ 0x10);
        ASSERT_TRUE(!opens(bad));
        ASSERT_TRUE(!opens(good.substr(0, i)));
    }
    ASSERT_TRUE(!opens(good + "x"));
    // A text file of that name is not opened as text: saving would change what it is.
    writeFile(path, "plain text");
    PageDocument d(std::make_unique<MemoryStore>(std::make_shared<MemoryDatabase>()));
    ASSERT_TRUE(errorOf([&] { d.importFile(path); }).find("not a binary Haba document") != std::string::npos);
    ASSERT_TRUE(readFile(path) == "plain text");
    // The content counts, not the name.
    writeFile(dir.file("renamed.txt"), good);
    PageDocument r(std::make_unique<MemoryStore>(std::make_shared<MemoryDatabase>()));
    r.importFile(dir.file("renamed.txt"));
    ASSERT_TRUE(r.textRange(0, r.size()) == text);
    return true;
}

bool Habad_PresentationsStayPresentations() {
    TempDir dir;
    std::string haba = dir.file("talk.haba"), habad = dir.file("talk.HABAD");
    writeFile(haba, "<content_layer>\nHello\n</content_layer>\n");
    auto db = std::make_shared<MemoryDatabase>();
    HabadKind kind = HabadKind::Text;
    {
        PageDocument d(std::make_unique<MemoryStore>(db));
        d.importFile(haba);
        d.save(habad);
    }
    readHabad(habad, &kind);
    ASSERT_TRUE(kind == HabadKind::Presentation);
    PageDocument d(std::make_unique<MemoryStore>(db));  // also after the stored pages were opened again
    d.loadGraph();
    d.save(habad);
    readHabad(habad, &kind);
    ASSERT_TRUE(kind == HabadKind::Presentation);
    return true;
}

// The store fails in the middle of every kind of change: it says so, and the text is the old or the new one on
// every page. Afterwards the document can still be edited and saved.
bool Context_StoreFailuresAreReported() {
    const std::string text = sample(900);
    StyleChange bold;
    bold.bold = true;
    {
        Fixture f(text);
        PageDocument& d = *f.doc;
        ASSERT_TRUE(!d.hasUnflushed() && d.replace(0, 0, "x") && d.hasUnflushed());
        f.db->failAfterWrites = 0;
        ASSERT_TRUE(!d.flush() && d.lastError() == "store is down" && d.hasUnflushed());
        ASSERT_EQ(std::string("store is down"), d.checkStore());
        ASSERT_TRUE(!d.replace(d.size() - 5, 2, "y") && d.lastError() == "store is down");  // on a page that has to be read
        ASSERT_TRUE(!d.replace(d.size() - 5, 0, "y"));
        ASSERT_EQ(std::string("store is down"), errorOf([&] { d.save(f.dir.file("other.txt")); }));
        ASSERT_TRUE(!fs::exists(f.dir.file("other.txt")));
        f.db->failAfterWrites = -1;
        ASSERT_TRUE(d.flush() && !d.hasUnflushed() && f.all() == "x" + text && d.checkStore().empty());
    }
    {   // "Replace all" after some pages: what was replaced is one undo step.
        Fixture f(text);
        PageDocument& d = *f.doc;
        TextQuery q;
        q.text = "Chapter";
        d.setCurrent(d.pageCount() / 2);
        f.db->failAfterWrites = 4;
        ASSERT_EQ(std::string("store is down"), errorOf([&] { d.replaceAll(q, "Part"); }));
        f.db->failAfterWrites = -1;
        std::string now = f.all();
        ASSERT_TRUE(now.find("Part") != std::string::npos && now.find("Chapter") != std::string::npos);
        ASSERT_TRUE(d.undo() && f.all() == text && d.checkStore().empty());
        // Undoing fails half way: the steps no longer fit the text, so there are none. The pages are whole.
        ASSERT_TRUE(d.replaceAll(q, "Part") > 10);
        f.db->failAfterWrites = 3;
        ASSERT_EQ(std::string("store is down"), errorOf([&] { d.undo(); }));
        f.db->failAfterWrites = -1;
        ASSERT_TRUE(!d.canUndo() && !d.canRedo() && d.dirty() && d.checkStore().empty());
        now = f.all();
        for (size_t at = 0; (at = now.find("Part", at)) != std::string::npos;) now.replace(at, 4, "Chapter");
        ASSERT_TRUE(now == text);
    }
    {   // Fonts and styles.
        Fixture f(text);
        PageDocument& d = *f.doc;
        d.setCurrent(d.pageCount() - 1);
        f.db->failAfterWrites = 3;
        ASSERT_EQ(std::string("store is down"), errorOf([&] { d.restyle(0, d.size(), bold); }));
        f.db->failAfterWrites = -1;
        ASSERT_TRUE(d.style(0, false).bold && !d.style(d.size() - 2, false).bold && f.all() == text);
        ASSERT_TRUE(d.undo() && !d.formatted() && d.checkStore().empty());
    }
    return true;
}

bool Context_UndoHasALimitAndDeletingIsOneStep() {
    Fixture f("abcdefghij\n" + sample(50));
    PageDocument& d = *f.doc;
    std::string text = f.all();
    d.endUndoGroup();
    for (int i = 0; i < 4; ++i) ASSERT_TRUE(d.replace(2, 1, std::string()));  // the Delete key
    ASSERT_EQ(std::string("abghij"), d.textRange(0, 6));
    for (int i = 0; i < 2; ++i) ASSERT_TRUE(d.replace(1 - static_cast<uint64_t>(i), 1, std::string()));  // then Backspace
    ASSERT_EQ(std::string("ghij"), d.textRange(0, 4));
    ASSERT_TRUE(d.undo() && f.all() == text && !d.canUndo());
    // Only so many steps are kept; the newest ones.
    for (int i = 0; i < 3000; ++i) { d.endUndoGroup(); ASSERT_TRUE(d.replace(0, 0, i % 2 ? "1" : "0")); }
    int steps = 0;
    while (d.undo()) ++steps;
    ASSERT_TRUE(steps >= 100 && steps < 3000);
    ASSERT_EQ(text.size() + 3000 - static_cast<size_t>(steps), f.all().size());
    ASSERT_TRUE(f.all().substr(f.all().size() - text.size()) == text);
    return true;
}

// Pages of a binary document that are longer than this editor makes them (another program wrote it) are split.
bool Habad_LongPagesAreSplit() {
    TempDir dir;
    std::string text = sample(9000), path = dir.file("long.habad");
    {
        HabadWriter w(path, HabadKind::Text, 1, text.size(), false);
        w.page(RichText(text));
        w.commit();
    }
    PageDocument d(std::make_unique<MemoryStore>(std::make_shared<MemoryDatabase>()));
    d.importFile(path);
    ASSERT_TRUE(d.pageCount() > 50 && d.textRange(0, d.size()) == text && d.checkStore().empty());
    // Of a later version: says so instead of guessing.
    std::string bytes = readFile(path);
    bytes[8] = 3;
    uint32_t crc = hg::crc32(reinterpret_cast<const uint8_t*>(bytes.data()), 28);
    for (int i = 0; i < 4; ++i) bytes[static_cast<size_t>(28 + i)] = static_cast<char>(crc >> (8 * i));
    writeFile(path, bytes);
    ASSERT_TRUE(errorOf([&] { readHabad(path); }).find("newer version") != std::string::npos);
    return true;
}

// ------------------------------------------------------------------ memory
bool Context_OnlyNearestNeighboursAreLoaded() {
    Fixture f(sample(20000));
    size_t n = f.doc->pageCount();
    ASSERT_TRUE(n > 300);
    ASSERT_EQ(size_t(2), f.doc->loadedPages());  // the first page has one neighbour
    f.doc->setCurrent(100);
    ASSERT_EQ(size_t(3), f.doc->loadedPages());
    ASSERT_TRUE(f.doc->isLoaded(99) && f.doc->isLoaded(100) && f.doc->isLoaded(101) && !f.doc->isLoaded(0) && !f.doc->isLoaded(102));
    int reads = f.db->reads;
    f.doc->setCurrent(101);  // one step: one page is read
    ASSERT_EQ(reads + 1, f.db->reads);
    // An edited page is written to the store when it leaves memory, not before.
    int writes = f.db->writes;
    ASSERT_TRUE(f.doc->replace(f.doc->pageStart(101), 0, "Edited "));
    ASSERT_EQ(writes, f.db->writes);
    f.doc->setCurrent(300);
    ASSERT_TRUE(f.db->writes > writes);
    ASSERT_EQ(std::string(), f.doc->checkStore());
    return true;
}

// ------------------------------------------------------------------ editing, checked against a plain string
bool Context_RandomEditsMatchAString() {
    std::mt19937 rng(7);
    for (int round = 0; round < 12; ++round) {
        std::string model = sample(round % 3 == 0 ? 30 : 900, static_cast<unsigned>(round));
        if (round % 4 == 1) { std::string crlf; for (char c : model) { if (c == '\n') crlf += '\r'; crlf += c; } model = crlf; }
        if (round % 4 == 3) model += std::string(60000, 'z') + "\nend";
        Fixture f(model);
        std::vector<std::string> history{model};
        for (int step = 0; step < 250; ++step) {
            uint64_t at = model.empty() ? 0 : rng() % (model.size() + 1);
            if (rng() % 3 == 0) at = std::min<uint64_t>(model.size(), f.doc->pageStart(rng() % f.doc->pageCount()));  // page borders
            uint64_t len = 0;
            std::string with;
            switch (rng() % 7) {
                case 0: len = 1; break;
                case 1: len = rng() % 200; break;
                case 2: len = rng() % 20000; with = sample(rng() % 4, rng()); break;
                case 3: with = "\n"; break;
                case 4: with = sample(rng() % 300, rng()); break;
                case 5: len = rng() % 30; with = "word"; break;
                default: with = "typed text "; break;
            }
            if (at > 0 && len == 1) --at;
            len = std::min<uint64_t>(len, model.size() - at);
            f.doc->setCurrent(f.doc->pageAt(at));
            f.doc->endUndoGroup();
            ASSERT_TRUE(f.doc->replace(at, len, with));
            if (len == 0 && with.empty()) continue;
            model.replace(static_cast<size_t>(at), static_cast<size_t>(len), with);
            history.push_back(model);
            ASSERT_EQ(model.size(), f.doc->size());
            if (step % 25 == 0) {
                ASSERT_TRUE(f.all() == model);
                ASSERT_EQ(std::string(), f.doc->checkStore());
            }
        }
        ASSERT_TRUE(f.all() == model);
        ASSERT_EQ(std::string(), f.doc->checkStore());
        std::string saved = model;
        f.doc->save(f.dir.file("out.txt"));
        ASSERT_TRUE(readFile(f.dir.file("out.txt")) == model);
        // All the way back and forth again.
        for (size_t i = history.size() - 1; i-- > 0;) {
            ASSERT_TRUE(f.doc->undo().has_value());
            ASSERT_EQ(history[i].size(), f.doc->size());
            if (i % 40 == 0) ASSERT_TRUE(f.all() == history[i]);
        }
        ASSERT_TRUE(!f.doc->canUndo() && !f.doc->undo());
        for (size_t i = 1; i < history.size(); ++i) ASSERT_TRUE(f.doc->redo().has_value());
        ASSERT_TRUE(f.all() == saved);
        ASSERT_EQ(std::string(), f.doc->checkStore());
    }
    return true;
}

bool Context_PagesSplitAndMerge() {
    Fixture f(sample(600));
    size_t before = f.doc->pageCount();
    f.doc->setCurrent(3);
    ASSERT_TRUE(f.doc->replace(f.doc->pageStart(3), 0, sample(400)));  // a large paste
    ASSERT_TRUE(f.doc->pageCount() > before + 5);
    // Deleting the line break at the end of a page joins the next page's line to it.
    uint64_t border = f.doc->pageStart(4);
    size_t count = f.doc->pageCount();
    ASSERT_TRUE(f.doc->replace(border - 1, 1, ""));
    ASSERT_TRUE(f.doc->pageCount() <= count);
    ASSERT_TRUE(f.all()[static_cast<size_t>(border) - 1] != '\n' || f.doc->pageStart(4) != border - 1);
    // Deleting everything leaves one empty page.
    ASSERT_TRUE(f.doc->replace(0, f.doc->size(), ""));
    ASSERT_EQ(size_t(1), f.doc->pageCount());
    ASSERT_EQ(std::string(), f.doc->checkStore());
    ASSERT_TRUE(f.doc->undo().has_value());
    ASSERT_EQ(std::string(), f.doc->checkStore());
    return true;
}

bool Context_TypingIsOneUndoStep() {
    Fixture f("start\n");
    for (char c : std::string("hello")) ASSERT_TRUE(f.doc->replace(static_cast<uint64_t>(f.doc->size()) - 1, 0, std::string(1, c)));
    ASSERT_EQ(std::string("starthello\n"), f.all());
    f.doc->endUndoGroup();
    for (int i = 0; i < 3; ++i) ASSERT_TRUE(f.doc->replace(f.doc->size() - 2, 1, ""));
    ASSERT_EQ(std::string("starthe\n"), f.all());
    ASSERT_EQ(uint64_t(10), *f.doc->undo());
    ASSERT_EQ(std::string("starthello\n"), f.all());
    ASSERT_EQ(uint64_t(5), *f.doc->undo());
    ASSERT_EQ(std::string("start\n"), f.all());
    ASSERT_TRUE(!f.doc->canUndo());
    return true;
}

// ------------------------------------------------------------------ crash safety
// Stops the store after every possible number of writes during an edit that splits, joins or deletes pages:
// what is stored must always be the document before or after the edit.
bool Context_InterruptedEditsNeverLoseText() {
    struct Edit { uint64_t at, len; std::string with; };
    std::string text = sample(400);
    std::vector<Edit> edits = {{5000, 0, sample(300)}, {4000, 12000, ""}, {0, 9000, "x"}, {text.size() - 5000, 5000, ""}, {0, text.size(), ""}};
    for (const Edit& e : edits) {
        std::string after = text;
        after.replace(static_cast<size_t>(e.at), static_cast<size_t>(e.len), e.with);
        bool finished = false;
        int sawOld = 0, sawNew = 0;
        for (int writes = 1; !finished; ++writes) {
            ASSERT_TRUE(writes < 200);
            Fixture f(text);
            f.db->failAfterWrites = writes;
            bool ok = f.doc->replace(e.at, e.len, e.with);
            finished = f.db->failAfterWrites > 0;
            f.db->failAfterWrites = -1;
            if (!ok) {  // refused: the document in memory is unchanged and still works
                ASSERT_TRUE(f.all() == text);
                ASSERT_TRUE(!f.doc->lastError().empty());
                ASSERT_TRUE(f.doc->replace(e.at, e.len, e.with));
                ASSERT_TRUE(f.all() == after);
                continue;
            }
            ASSERT_TRUE(f.all() == after);
            f.doc->flush();
            std::string stored = storedText(f.db);
            ASSERT_TRUE(stored == after);
            f.reopen();
            ASSERT_TRUE(f.doc->dirty());
            ASSERT_TRUE(f.all() == after);
            ASSERT_EQ(f.doc->pageCount() + 1, f.db->pages.size());  // nothing left behind
        }
        // The same without repairing in memory: the process is gone after N writes.
        for (int writes = 1; writes < 200; ++writes) {
            Fixture f(text);
            f.db->failAfterWrites = writes;
            f.doc->replace(e.at, e.len, e.with);
            bool complete = f.db->failAfterWrites > 0;
            f.db->failAfterWrites = -1;
            f.reopen();
            std::string now = f.all();
            ASSERT_TRUE(now == text || now == after);
            (now == text ? sawOld : sawNew)++;
            ASSERT_EQ(f.doc->pageCount() + 1, f.db->pages.size());
            if (complete) break;
        }
        ASSERT_TRUE(sawOld > 0 && sawNew > 0);
    }
    return true;
}

bool Context_UnsavedEditsSurviveACrash() {
    Fixture f(sample(500));
    std::string original = f.all();
    ASSERT_TRUE(f.doc->replace(100, 0, "unsaved "));
    ASSERT_TRUE(f.doc->flush());
    std::string expected = f.all();
    f.reopen();  // without saving
    ASSERT_TRUE(f.doc->dirty());
    ASSERT_TRUE(f.all() == expected);
    ASSERT_TRUE(readFile(f.dir.file("doc.txt")) == original);  // the file only changes on save
    ASSERT_TRUE(!f.doc->sourceChangedOnDisk());
    f.doc->save(f.doc->source());
    ASSERT_TRUE(!f.doc->dirty());
    ASSERT_TRUE(readFile(f.dir.file("doc.txt")) == expected);
    f.reopen();
    ASSERT_TRUE(!f.doc->dirty());
    return true;
}

bool Context_SavingIsAtomicAndKeepsTheFileMode() {
    Fixture f(sample(500));
    std::string path = f.dir.file("doc.txt"), original = readFile(path);
#if !defined(_WIN32)
    ::chmod(path.c_str(), 0640);
#endif
    ASSERT_TRUE(f.doc->replace(0, 0, "New first line\n"));
    // Cancelled half way: the old file stays and no temporary file is left.
    bool threw = false;
    try { f.doc->save(path, [](double) { return false; }); } catch (const std::exception&) { threw = true; }
    ASSERT_TRUE(threw && f.doc->dirty() && !f.doc->busy());
    ASSERT_TRUE(readFile(path) == original);
    ASSERT_EQ(ptrdiff_t(1), std::distance(fs::directory_iterator(f.dir.path), fs::directory_iterator()));
#if defined(_WIN32)
    f.doc->save(path);
    ASSERT_EQ(ptrdiff_t(1), std::distance(fs::directory_iterator(f.dir.path), fs::directory_iterator()));
    ASSERT_TRUE(readFile(path) == f.all());
#else
    // Through a symbolic link: the link stays a link.
    fs::create_symlink(path, f.dir.path / "link.txt");
    f.doc->save(f.dir.file("link.txt"));
    ASSERT_TRUE(fs::is_symlink(f.dir.path / "link.txt"));
    ASSERT_TRUE(readFile(path) == f.all());
    struct stat st;
    ::stat(path.c_str(), &st);
    ASSERT_EQ(0640, static_cast<int>(st.st_mode & 0777));
#endif
    // Somebody else changes the file.
    ASSERT_TRUE(!f.doc->sourceChangedOnDisk());
    writeFile(path, "replaced");
    ASSERT_TRUE(f.doc->sourceChangedOnDisk());
    threw = false;
    try { f.doc->save(f.dir.file("missing/folder/x.txt")); } catch (const std::exception&) { threw = true; }
    ASSERT_TRUE(threw);
    return true;
}

// ------------------------------------------------------------------ find and replace
std::vector<size_t> allOf(const std::string& text, const TextQuery& q) {
    std::vector<size_t> out;
    for (const auto& m : PageDocument::matches(text, q)) out.push_back(static_cast<size_t>(m.offset));
    return out;
}

bool Context_FindWalksTheWholeDocument() {
    std::string text = sample(2000);
    text.insert(text.size() / 2, "\nNeedle here\n");
    text += "last needle";
    Fixture f(text);
    TextQuery q{"needle"};
    std::vector<size_t> expected = allOf(text, q);
    ASSERT_EQ(size_t(2), expected.size());
    auto m = f.doc->find(q, 0);
    ASSERT_EQ(expected[0], m->offset);
    m = f.doc->find(q, m->offset + m->length);
    ASSERT_EQ(expected[1], m->offset);
    m = f.doc->find(q, m->offset + m->length);  // wraps around
    ASSERT_EQ(expected[0], m->offset);
    m = f.doc->find(q, m->offset, false);       // and backwards
    ASSERT_EQ(expected[1], m->offset);
    m = f.doc->find(q, m->offset, false);
    ASSERT_EQ(expected[0], m->offset);
    q.matchCase = true;
    ASSERT_EQ(size_t(1), f.doc->candidates(q).size());
    ASSERT_EQ(expected[1], f.doc->find(q, 0)->offset);
    ASSERT_TRUE(!f.doc->find({"not in the text"}, 0));
    // Every match in order, from a very common word, also right after an edit.
    ASSERT_TRUE(f.doc->replace(0, 0, "Graph graph\n"));
    text.insert(0, "Graph graph\n");
    TextQuery common{"graph"};
    expected = allOf(text, common);
    uint64_t at = 0;
    for (size_t e : expected) {
        m = f.doc->find(common, at);
        ASSERT_EQ(e, m->offset);
        at = m->offset + m->length;
    }
    for (size_t i = expected.size(); i-- > 0;) {
        m = f.doc->find(common, at, false);
        ASSERT_EQ(expected[i], m->offset);
        at = m->offset;
    }
    return true;
}

bool Context_FindOptions() {
    std::string t = "cat concat Cat cat_ cat.\n";
    ASSERT_EQ(size_t(5), allOf(t, {"cat"}).size());
    ASSERT_EQ(size_t(4), allOf(t, {"cat", true}).size());
    ASSERT_EQ(size_t(3), allOf(t, {"cat", false, true}).size());
    ASSERT_EQ(std::string("\xC3\xA9t\xC3\xBC\xC3\x9F \xCF\x89 \xD0\xB6\xD1\x91"), foldCase("\xC3\x89T\xC3\x9C\xC3\x9F \xCE\xA9 \xD0\x96\xD0\x81"));
    Fixture f("\xC3\x89tude and \xC3\xA9tude\n\xC3\x89\xC3\xA9\n");
    ASSERT_EQ(uint64_t(0), f.doc->find({"\xC3\xA9TUDE"}, 0)->offset);   // searched by its ASCII part
    ASSERT_EQ(uint64_t(18), f.doc->find({"\xC3\xA9\xC3\xA9"}, 0)->offset);  // no ASCII part
    return true;
}

bool Context_ReplaceAllIsOneUndoStep() {
    for (const char* with : {"", "x", "a much longer replacement\nwith a second line, many many times over"}) {
        std::string text = sample(3000);
        Fixture f(text);
        f.doc->setCurrent(5);
        TextQuery q{"garden", false, true};
        std::string expected;
        size_t pos = 0, count = 0;
        for (const auto& m : PageDocument::matches(text, q)) {
            expected += text.substr(pos, static_cast<size_t>(m.offset) - pos) + with;
            pos = static_cast<size_t>(m.offset) + m.length;
            ++count;
        }
        expected += text.substr(pos);
        double last = 0;
        ASSERT_EQ(count, f.doc->replaceAll(q, with, [&](double p) { last = p; return true; }));
        ASSERT_EQ(1.0, last);
        ASSERT_TRUE(f.all() == expected);
        ASSERT_EQ(std::string(), f.doc->checkStore());
        ASSERT_TRUE(f.doc->loadedPages() <= 3);
        ASSERT_TRUE(f.doc->undo().has_value());
        ASSERT_TRUE(f.all() == text);
        ASSERT_EQ(std::string(), f.doc->checkStore());
        ASSERT_TRUE(f.doc->redo().has_value());
        ASSERT_TRUE(f.all() == expected);
        ASSERT_EQ(size_t(0), f.doc->replaceAll({"garden"}, "y"));
    }
    // Stopped in the middle: what was done can be undone.
    std::string text = sample(3000);
    Fixture f(text);
    int calls = 0;
    size_t n = f.doc->replaceAll({"page"}, "leaf", [&](double) { return ++calls < 20; });
    ASSERT_TRUE(n > 0 && f.all() != text);
    ASSERT_TRUE(f.doc->undo().has_value());
    ASSERT_TRUE(f.all() == text);
    return true;
}

// ------------------------------------------------------------------ spelling
bool Context_SpellableWords() {
    std::string t = "Don\xE2\x80\x99t check http://x.org/abc me@mail.com file.txt snake_case x1 2nd /usr/bin and/or (hello) "
                    "'quoted' \xE6\x97\xA5\xE6\x9C\xAC <styles> na\xC3\xAFve\n";
    std::string got;
    for (const auto& w : spellableWords(t)) got += t.substr(w.start, w.end - w.start) + "|";
    ASSERT_EQ(std::string("Don\xE2\x80\x99t|check|and|or|hello|quoted|styles|na\xC3\xAFve|"), got);
    return true;
}

bool Context_SpellCheckerWithDictionary() {
    TempDir dir;
    writeFile(dir.file("xx_XX.aff"), "SET ISO8859-1\nTRY aeinrst\nSFX S Y 1\nSFX S 0 s .\n");
    writeFile(dir.file("xx_XX.dic"), "4\npage/S\ngraph/S\nna\xEFve\ncouldn't\n");
    if (kWindows) { std::cout << "(skipped: uses the system's checker, see SpellWindows) "; return true; }
    setEnv("DICPATH", dir.path.string());
    auto names = SpellChecker::dictionaries();
    ASSERT_TRUE(std::find(names.begin(), names.end(), "xx_XX") != names.end());
    ASSERT_EQ(std::string("xx_XX"), SpellChecker::dictionaryFor("xx", names));
    ASSERT_EQ(std::string(), SpellChecker::dictionaryFor("qq", names));
    SpellChecker s(dir.file("words.txt"));
    ASSERT_TRUE(s.check("enything goes").empty());  // off
    if (!s.load("xx_XX")) {
        std::cout << "(skipped: " << s.problem() << ") ";
        return true;
    }
    std::string t = "pages graph na\xC3\xAFve couldn\xE2\x80\x99t grahp Habab";
    auto wrong = s.check(t);
    ASSERT_EQ(size_t(2), wrong.size());
    ASSERT_EQ(std::string("grahp"), t.substr(wrong[0].start, wrong[0].end - wrong[0].start));
    auto ideas = s.suggest("grahp");
    ASSERT_TRUE(!ideas.empty() && ideas[0] == "graph");
    uint64_t r = s.revision();
    s.addToDictionary("Habab");
    ASSERT_TRUE(s.revision() != r && s.check(t).size() == 1);
    s.ignore("grahp");
    ASSERT_TRUE(s.check(t).empty());
    SpellChecker again(dir.file("words.txt"));  // only the added word is remembered
    ASSERT_TRUE(again.load("xx_XX"));
    ASSERT_EQ(size_t(1), again.check(t).size());
    ASSERT_TRUE(!again.load("zz_ZZ") && !again.problem().empty() && !again.active());
    return true;
}

// ------------------------------------------------------------------ operating system
bool Os_LocksAndProcesses() {
    TempDir dir;
    std::string path = dir.file("a.lock");
    os::FileLock a, b, c;
    ASSERT_TRUE(a.lock(path, false, false) && b.lock(path, false, false));  // shared
    ASSERT_TRUE(!c.lock(path, true, false) && !c.held());
    { os::FileLock gone(std::move(b)); }
    ASSERT_TRUE(a.lock(path, true, false));  // the last one may have it alone
    ASSERT_TRUE(!c.lock(path, false, false));
    { os::FileLock gone(std::move(a)); }
    ASSERT_TRUE(c.lock(path, true, false));

    std::atomic<os::ProcessId> running{0};
    std::string out;
    auto collect = [&](const std::string& l) { out += l + "|"; };
    std::vector<std::string> echo = kWindows ? std::vector<std::string>{"cmd", "/c", "echo one& echo two& exit 3"}
                                             : std::vector<std::string>{"sh", "-c", "echo one; echo two >&2; exit 3"};
    ASSERT_EQ(3, os::runCommand(echo, dir.path.u8string(), collect, running));
    ASSERT_EQ(std::string("one|two|"), out);
    ASSERT_EQ(127, os::runCommand({"no-such-program-anywhere"}, dir.path.u8string(), collect, running));
    // A command and what it started are stopped from another thread.
    std::vector<std::string> slow = kWindows ? std::vector<std::string>{"cmd", "/c", "ping -n 30 127.0.0.1"} : std::vector<std::string>{"sh", "-c", "sleep 30; echo late"};
    std::thread stopper([&] {
        while (running == 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        os::cancelCommand(running);
    });
    auto start = std::chrono::steady_clock::now();
    int code = os::runCommand(slow, dir.path.u8string(), [](const std::string&) {}, running);
    stopper.join();
    ASSERT_TRUE(code != 0 && std::chrono::steady_clock::now() - start < std::chrono::seconds(15));
    ASSERT_TRUE(!os::isRunning(0));
    return true;
}

// ------------------------------------------------------------------ the real TissDB
std::string realTissDb() {
    TissDbOptions o = TissDbOptions::fromEnvironment((fs::path(std::getenv("HOME") ? std::getenv("HOME") : ".") / ".quanta_haba").string(), "");
    return findTissDb(o);
}

bool TissDb_DocumentsSurviveRestartsAndCrashes() {
    std::string exe = realTissDb();
    if (exe.empty()) { std::cout << "(skipped: TissDB is not installed) "; return true; }
    TempDir dir;
    TissDbOptions o;
    o.home = dir.file("tissdb home");
    o.executable = exe;
    std::string text = "O'Neill \"quotes\" \\ ? % _ \t \x01 \xE6\x97\xA5 \xFF\xFE end\n12345\n" + sample(4000), path = dir.file("big.txt");
    text.insert(text.size() / 2, 1, '\0');
    writeFile(path, text);
    std::string edited;
    auto quiet = [](const std::string&) {};
    {
        TissDbLibrary lib(o);
        lib.prepare(quiet);
        os::ProcessId pid = lib.connector().serverPid();
        ASSERT_TRUE(pid > 0);
        ASSERT_TRUE(lib.find(path) == nullptr);
        PageDocument d(lib.create());
        d.importFile(path);
        d.setCurrent(0);
        ASSERT_TRUE(d.textRange(0, d.size()) == text);
        ASSERT_EQ(std::string(), d.checkStore());
        // Searches the pages across line breaks, and numbers-only text, like the in-memory matcher.
        for (const TextQuery& q : {TextQuery{"graph page"}, TextQuery{"GARDEN"}, TextQuery{"Garden", true}, TextQuery{"12345"},
                                   TextQuery{"O'Neill \"quotes\" \\ ? %"}, TextQuery{"\xC3\xA9tude keeps"}}) {
            size_t found = 0;
            uint64_t at = 0;
            std::vector<size_t> want = allOf(text, q);
            ASSERT_TRUE(!want.empty());
            for (size_t i = 0; i < std::min<size_t>(want.size(), 200); ++i) {
                auto m = d.find(q, at);
                ASSERT_TRUE(m && m->offset == want[i]);
                at = m->offset + m->length;
                ++found;
            }
            ASSERT_TRUE(found > 0);
        }
        ASSERT_TRUE(d.replaceAll({"keeps"}, "remembers") > 100);
        ASSERT_TRUE(d.replace(10, 3000, sample(200, 9)));
        edited = d.textRange(0, d.size());
        ASSERT_EQ(std::string(), d.checkStore());

        // A second editor shares the server, and cannot open the same file.
        TissDbLibrary other(o);
        other.prepare(quiet);
        ASSERT_EQ(pid, other.connector().serverPid());
        bool refused = false;
        try { other.find(path); } catch (const StoreInUse&) { refused = true; }
        ASSERT_TRUE(refused && other.inUse(path) && !other.inUse(path + "x"));

        // The server is killed: the next request starts it again and nothing stored is lost.
        os::terminate(pid);
        ASSERT_TRUE(os::waitForExit(pid, 5000));
        ASSERT_TRUE(d.replace(0, 0, "After the crash. "));
        ASSERT_TRUE(d.flush());
        ASSERT_TRUE(lib.connector().serverPid() != pid);
        edited = "After the crash. " + edited;
        d.setCurrent(d.pageCount() - 1);
        ASSERT_TRUE(d.textRange(0, d.size()) == edited);
    }
    {
        TissDbLibrary lib(o);  // the last editor stopped the server; start over
        ASSERT_TRUE(!fs::exists(fs::u8path(o.home) / "server.json"));
        lib.cacheLimit = 0;    // clean documents may go, this one has unsaved edits
        lib.prepare(quiet);
        auto store = lib.find(path);
        ASSERT_TRUE(store != nullptr);
        PageDocument d(std::move(store));
        d.loadGraph();
        ASSERT_TRUE(d.dirty());
        ASSERT_TRUE(d.textRange(0, d.size()) == edited);
        ASSERT_EQ(std::string(), d.checkStore());
        d.save(path);
        ASSERT_TRUE(readFile(path) == edited);
    }
    {
        TissDbLibrary lib(o);
        lib.cacheLimit = 0;
        lib.prepare(quiet);
        ASSERT_TRUE(lib.find(path) == nullptr);  // saved: only a cache, dropped
    }
    return true;
}

bool TissDb_FindsExecutableAndCheckout() {
    TempDir dir;
    const char* oldPath = std::getenv("PATH");
    std::string keep = oldPath ? oldPath : "";
    setEnv("PATH", kWindows ? "" : dir.path.string());
    TissDbOptions o;
    o.home = dir.file("home");
    o.exeDir = dir.file("work/quanta_haba/src/c/build");
    fs::create_directories(fs::u8path(o.exeDir));
    bool ok = findTissDb(o).empty() && findTissDbCheckout(o).empty();
    std::string exe = os::executableName("tissdb");
    auto same = [&](const std::string& found, const std::string& name) {
        return !found.empty() && fs::equivalent(fs::u8path(found), fs::u8path(dir.file(name)));
    };
    writeFile(dir.file(exe), "#!/bin/sh\n");
#if !defined(_WIN32)
    ok = ok && findTissDb(o).empty();  // not executable
    ::chmod(dir.file(exe).c_str(), 0755);
    ok = ok && same(findTissDb(o), exe);
#endif
    fs::copy_file(fs::u8path(dir.file(exe)), fs::u8path(o.exeDir) / exe);
    ok = ok && same(findTissDb(o), "work/quanta_haba/src/c/build/" + exe);  // installed with the editor
    fs::create_directories(fs::u8path(dir.file("home/bin")));
    fs::copy_file(fs::u8path(dir.file(exe)), fs::u8path(dir.file("home/bin/" + exe)));
    ok = ok && same(findTissDb(o), "home/bin/" + exe);  // the one it built itself first
    fs::create_directories(fs::u8path(dir.file("work/quanta_tissu-main/tissdb")));
    ok = ok && findTissDbCheckout(o).empty();  // no sources in it
    writeFile(dir.file("work/quanta_tissu-main/tissdb/Makefile"), "all:\n");
    writeFile(dir.file("work/quanta_tissu-main/tissdb/main.cpp"), "");
    ok = ok && same(findTissDbCheckout(o), "work/quanta_tissu-main");
    setEnv("PATH", keep);
    ASSERT_TRUE(ok);
    return true;
}

// Installing from a folder on this computer: a checkout, the tissdb folder in it, or one with a built TissDB.
bool TissDb_InstallsFromAFolder() {
    TempDir dir;
    auto quiet = [](const std::string&) {};
    const std::string exe = os::executableName("tissdb");
    TissDbOptions o;
    o.home = dir.file("user/.quanta_haba/tissdb");
    o.repository = "file:///nowhere";
    const char* oldPath = std::getenv("PATH");
    std::string keep = oldPath ? oldPath : "";
    setEnv("PATH", kWindows ? "" : dir.path.string());
    bool missing = !TissDbConnector(o).available();
    std::string error = errorOf([&] { TissDbConnector(o).connect(quiet); });
    setEnv("PATH", keep);
    ASSERT_TRUE(missing && error == "TissDB is not installed." && !fs::exists(fs::u8path(o.home)));  // nothing is installed unasked
    ASSERT_TRUE(errorOf([&] { TissDbConnector(o).installFromFolder(dir.file("none"), quiet); }).find("none") != std::string::npos);
    fs::create_directories(fs::u8path(dir.file("built")));
    writeFile(dir.file("built/" + exe), "#!/bin/sh\n");
    fs::permissions(fs::u8path(dir.file("built/" + exe)), fs::perms::owner_all);
    TissDbConnector(o).installFromFolder(dir.file("built"), quiet);
    ASSERT_TRUE(fs::exists(fs::u8path(o.home + "/bin/" + exe)) && TissDbConnector(o).available());
    ASSERT_EQ(std::string(), suggestTissDbFolder(o));
    fs::create_directories(fs::u8path(dir.file("user/Uploads/quanta_tissu-main/tissdb")));
    writeFile(dir.file("user/Uploads/quanta_tissu-main/tissdb/main.cpp"), "");
    writeFile(dir.file("user/Uploads/quanta_tissu-main/tissdb/Makefile"), "BUILD_DIR = build\nall:\n\t@printf '#!/bin/sh\\n' > $(BUILD_DIR)/tissdb\n\t@chmod +x $(BUILD_DIR)/tissdb\n");
    std::string found = suggestTissDbFolder(o);
    ASSERT_TRUE(!found.empty() && fs::equivalent(fs::u8path(found), fs::u8path(dir.file("user/Uploads/quanta_tissu-main"))));
    if (kWindows || std::system("make --version >/dev/null 2>&1") != 0) return true;
    for (const std::string& from : {found, found + "/tissdb", found + "/tissdb/"}) {
        fs::remove(fs::u8path(o.home + "/bin/" + exe));
        TissDbInstallation job(o, from);
        while (!job.finished()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        ASSERT_EQ(std::string(), job.error());
        ASSERT_TRUE(!job.newLines().empty() && fs::exists(fs::u8path(o.home + "/bin/" + exe)));
    }
    return true;
}

// Installing with a stand-in repository: a TissDB whose Makefile copies a script.
bool TissDb_InstallsFromTheRepository() {
    if (kWindows) { std::cout << "(skipped: needs a shell) "; return true; }
    if (std::system("git --version >/dev/null 2>&1 && make --version >/dev/null 2>&1") != 0) { std::cout << "(skipped: no git or make) "; return true; }
    TempDir dir;
    fs::create_directories(fs::u8path(dir.file("repo/tissdb")));
    writeFile(dir.file("repo/tissdb/main.cpp"), "");
    writeFile(dir.file("repo/tissdb/Makefile"), "BUILD_DIR = build\nall:\n\t@echo compiling\n\t@printf '#!/bin/sh\\n' > $(BUILD_DIR)/tissdb\n\t@chmod +x $(BUILD_DIR)/tissdb\n");
    std::string git = "cd '" + dir.file("repo") + "' && git init -q && git add . && git -c user.name=t -c user.email=t@t commit -qm t";
    ASSERT_EQ(0, std::system(git.c_str()));
    TissDbOptions o;
    o.home = dir.file("home with spaces");
    o.repository = "file://" + dir.file("repo");
    std::string log;
    TissDbConnector(o).install([&](const std::string& l) { log += l + "\n"; });
    ASSERT_TRUE(fs::exists(fs::u8path(o.home + "/bin/tissdb")));
    ASSERT_TRUE(log.find("compiling") != std::string::npos && log.find(o.repository) != std::string::npos);
    ASSERT_TRUE(!fs::exists(fs::u8path(dir.file("repo/tissdb/build"))));
    // Errors say what went wrong and leave nothing half installed.
    o.home = dir.file("home2");
    o.repository = "file://" + dir.file("nowhere");
    std::string error;
    try { TissDbConnector(o).install([](const std::string&) {}); } catch (const TissDbError& e) { error = e.what(); }
    ASSERT_TRUE(error.find("nowhere") != std::string::npos && !fs::exists(fs::u8path(o.home + "/src")) && !fs::exists(fs::u8path(o.home + "/src.new")));
    o.repository = "file://" + dir.file("repo");
    TissDbConnector cancelled(o);
    cancelled.cancel();
    error.clear();
    try { cancelled.install([](const std::string&) {}); } catch (const TissDbError& e) { error = e.what(); }
    ASSERT_TRUE(!error.empty());
    return true;
}

struct Register {
    Register() {
        add_test_case("Context_PagesAreCutAtLineEnds", Context_PagesAreCutAtLineEnds);
        add_test_case("Context_TitlesAndShapes", Context_TitlesAndShapes);
        add_test_case("Context_ImportKeepsEveryByte", Context_ImportKeepsEveryByte);
        add_test_case("Rich_MatchesAStylePerCharacter", Rich_MatchesAStylePerCharacter);
        add_test_case("Context_StyledEditsUndoAndReopen", Context_StyledEditsUndoAndReopen);
        add_test_case("Context_NewTextLooksLikeItsSurroundings", Context_NewTextLooksLikeItsSurroundings);
        add_test_case("Habad_KeepsEveryByteAndThePages", Habad_KeepsEveryByteAndThePages);
        add_test_case("Habad_DamageIsNoticed", Habad_DamageIsNoticed);
        add_test_case("Habad_PresentationsStayPresentations", Habad_PresentationsStayPresentations);
        add_test_case("TissDb_InstallsFromAFolder", TissDb_InstallsFromAFolder);
        add_test_case("Context_StoreFailuresAreReported", Context_StoreFailuresAreReported);
        add_test_case("Context_UndoHasALimitAndDeletingIsOneStep", Context_UndoHasALimitAndDeletingIsOneStep);
        add_test_case("Habad_LongPagesAreSplit", Habad_LongPagesAreSplit);
        add_test_case("Context_OnlyNearestNeighboursAreLoaded", Context_OnlyNearestNeighboursAreLoaded);
        add_test_case("Context_RandomEditsMatchAString", Context_RandomEditsMatchAString);
        add_test_case("Context_PagesSplitAndMerge", Context_PagesSplitAndMerge);
        add_test_case("Context_TypingIsOneUndoStep", Context_TypingIsOneUndoStep);
        add_test_case("Context_InterruptedEditsNeverLoseText", Context_InterruptedEditsNeverLoseText);
        add_test_case("Context_UnsavedEditsSurviveACrash", Context_UnsavedEditsSurviveACrash);
        add_test_case("Context_SavingIsAtomicAndKeepsTheFileMode", Context_SavingIsAtomicAndKeepsTheFileMode);
        add_test_case("Context_FindWalksTheWholeDocument", Context_FindWalksTheWholeDocument);
        add_test_case("Context_FindOptions", Context_FindOptions);
        add_test_case("Context_ReplaceAllIsOneUndoStep", Context_ReplaceAllIsOneUndoStep);
        add_test_case("Context_SpellableWords", Context_SpellableWords);
        add_test_case("Context_SpellCheckerWithDictionary", Context_SpellCheckerWithDictionary);
        add_test_case("Os_LocksAndProcesses", Os_LocksAndProcesses);
        add_test_case("TissDb_FindsExecutableAndCheckout", TissDb_FindsExecutableAndCheckout);
        add_test_case("TissDb_InstallsFromTheRepository", TissDb_InstallsFromTheRepository);
        add_test_case("TissDb_DocumentsSurviveRestartsAndCrashes", TissDb_DocumentsSurviveRestartsAndCrashes);
    }
} reg;

}  // namespace
