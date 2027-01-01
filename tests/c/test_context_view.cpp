// Tests for the context editor's view (ContextView, PageEditor, GraphPanel) on the headless platform,
// with documents kept in memory instead of TissDB.
#include "simple_test_framework.h"
#include "ContextView.h"
#include "EditorApp.h"
#include "HabadFile.h"
#include "NullPlatform.h"
#include "Settings.h"
#include "TissDbPages.h"
#include "Themes.h"
#include "memory_store.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unistd.h>

using namespace haba;
using namespace haba::ui;
namespace fs = std::filesystem;

namespace {

NullPlatform& platform() {
    auto* p = dynamic_cast<NullPlatform*>(&Platform::instance());
    if (!p) {
        p = new NullPlatform();
        p->quitWhenIdle = true;
        Platform::install(std::unique_ptr<Platform>(p));
    }
    setLocaleDirectory(std::string(HABA_SOURCE_ROOT) + "/src/p/locales");
    setLanguage("en");
    setCurrentTheme("greenhouse");
    Application::instance().resume();
    return *p;
}

// An editor with its own configuration folder, a small spelling dictionary and an in-memory library.
struct Fixture {
    fs::path dir;
    EditorApp app;
    MemoryLibrary* library = nullptr;
    static fs::path prepare() {
        platform();
        std::string t = (fs::temp_directory_path() / "haba-view-XXXXXX").string();
        fs::path d = ::mkdtemp(&t[0]);
        ::setenv("QUANTA_HABA_CONFIG_DIR", (d / "config").c_str(), 1);
        ::setenv("DICPATH", d.c_str(), 1);
        std::ofstream(d / "en_US.aff") << "SET UTF-8\nTRY esianrtolcdugmphbyfvkwz\n";
        std::ofstream(d / "en_US.dic") << "8\nthe\ngarden\nline\npage\nword\nChapter\nhas\nnumber\n";
        return d;
    }
    Fixture() : dir(prepare()) {
        auto lib = std::make_unique<MemoryLibrary>();
        library = lib.get();
        app.setPageLibrary(std::move(lib));
        app.create();
        app.window()->onResize(1200, 800);
        app.window()->show();
    }
    ~Fixture() {
        app.shutdown();
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    std::string write(const std::string& name, const std::string& text) {
        std::ofstream(dir / name, std::ios::binary) << text;
        return (dir / name).string();
    }
    std::string read(const std::string& name) {
        std::ifstream f(dir / name, std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        return ss.str();
    }
    ContextView* open(const std::string& path) {
        app.openInContext(path);
        if (app.context()) app.context()->wait();
        return app.context();
    }
    void key(int k, bool ctrl = false, bool shift = false) {
        Mods m;
        m.ctrl = ctrl;
        m.shift = shift;
        app.window()->onKey(k, m);
    }
    void type(const std::string& s) { for (char c : s) app.window()->onText(std::string(1, c)); }
};

std::string lines(int n) {
    std::string out;
    for (int i = 0; i < n; ++i) out += i % 100 == 0 ? "Chapter " + std::to_string(i / 100) + "\n" : "the garden line has number " + std::to_string(i) + "\n";
    return out;
}

std::string all(ContextView* v) { return v->document()->textRange(0, v->document()->size()); }

bool ContextView_OpensEditsAndSaves() {
    Fixture f;
    std::string text = lines(5000), path = f.write("big.txt", text);
    ContextView* v = f.open(path);
    ASSERT_TRUE(v && v->document() && !v->busy());
    ASSERT_TRUE(v->document()->pageCount() > 80);
    ASSERT_TRUE(v->statusText().find("Page 1 of ") == 0 && v->statusText().find("In memory: pages 1-2") != std::string::npos);
    ASSERT_TRUE(f.app.window()->title().find("big.txt [Context Editor]") != std::string::npos);
    f.type("Hello ");
    f.key(KeyEnd);
    f.key(KeyReturn);
    f.type("new");
    ASSERT_EQ(std::string("Hello Chapter 0\nnew\n"), all(v).substr(0, 20));
    ASSERT_TRUE(f.app.window()->title().find("*big.txt") != std::string::npos);
    f.key(KeyBackspace);
    f.key('Z', true);
    ASSERT_TRUE(f.app.runMenuItem("File", "Save"));
    ASSERT_TRUE(f.read("big.txt") == all(v) && !v->document()->dirty());
    while (v->document()->canUndo()) f.key('Z', true);
    ASSERT_TRUE(all(v) == text);
    f.key('Y', true);
    ASSERT_EQ(std::string("Hello Ch"), all(v).substr(0, 8));
    ASSERT_TRUE(f.app.runMenuItem("File", "Save"));
    return true;
}

bool ContextView_CaretMovesAcrossPages() {
    Fixture f;
    std::string text = lines(2000);
    ContextView* v = f.open(f.write("a.txt", text));
    PageEditor* e = v->editor();
    PageDocument* d = v->document();
    // Down and up over a page border keeps the column; only neighbours are loaded.
    e->select(d->pageStart(1) - 3, d->pageStart(1) - 3);
    f.key(KeyDown);
    ASSERT_EQ(size_t(1), d->pageAt(e->caret()));
    f.key(KeyUp);
    ASSERT_EQ(size_t(0), d->pageAt(e->caret()));
    f.key(KeyEnd, true);
    ASSERT_EQ(d->size(), e->caret());
    ASSERT_EQ(d->pageCount() - 1, d->current());
    ASSERT_TRUE(d->loadedPages() <= 3);
    f.key(KeyHome, true);
    ASSERT_TRUE(e->caret() == 0 && d->current() == 0);
    // A whole walk down reaches the end, one row at a time.
    for (int i = 0; i < 2001; ++i) f.key(KeyDown);
    ASSERT_EQ(d->size(), e->caret());
    // Deleting at the start of a page joins it with the one before.
    uint64_t border = d->pageStart(5);
    e->select(border, border);
    f.key(KeyBackspace);
    text.erase(static_cast<size_t>(border) - 1, 1);
    ASSERT_TRUE(all(v) == text);
    // Selecting over many pages, copying and pasting.
    e->select(1000, 30000);
    f.key('X', true);
    std::string cut = text.substr(1000, 29000);
    text.erase(1000, 29000);
    ASSERT_TRUE(platform().clipboardText() == cut && all(v) == text);
    f.key('V', true);
    text.insert(1000, cut);
    ASSERT_TRUE(all(v) == text);
    ASSERT_EQ(uint64_t(30000), e->caret());
    ASSERT_EQ(std::string(), d->checkStore());
    return true;
}

bool ContextView_WheelScrollsThroughPages() {
    Fixture f;
    ContextView* v = f.open(f.write("a.txt", lines(3000)));
    PageDocument* d = v->document();
    Rect g = v->editor()->globalRect();
    size_t last = 0;
    for (int i = 0; i < 5000 && d->current() + 1 < d->pageCount(); ++i) {
        f.app.window()->onWheel(-1, g.x + 200, g.y + 200, Mods());
        ASSERT_TRUE(d->current() == last || d->current() == last + 1);  // no page is skipped
        last = d->current();
        ASSERT_TRUE(d->loadedPages() <= 3);
        f.app.window()->paintNow();
    }
    ASSERT_EQ(d->pageCount() - 1, d->current());
    for (int i = 0; i < 5000; ++i) f.app.window()->onWheel(1, g.x + 200, g.y + 200, Mods());
    ASSERT_EQ(size_t(0), d->current());
    ASSERT_EQ(uint64_t(0), v->editor()->caret());  // scrolling does not move the caret
    return true;
}

bool ContextView_GraphShowsNearPagesLarger() {
    Fixture f;
    ContextView* v = f.open(f.write("a.txt", lines(5000)));
    PageDocument* d = v->document();
    GraphPanel* g = v->panel();
    v->editor()->goToPage(40);
    auto list = g->previews();
    ASSERT_TRUE(list.size() > 8);
    size_t at = 0;
    while (list[at].page != 40) ++at;
    for (size_t i = 0; i + 1 < list.size(); ++i) {
        ASSERT_EQ(list[i].page + 1, list[i + 1].page);
        ASSERT_TRUE(list[i].rect.bottom() < list[i + 1].rect.y);
        if (i < at) ASSERT_TRUE(list[i].rect.h <= list[i + 1].rect.h && list[i].rect.w <= list[i + 1].rect.w);
        else ASSERT_TRUE(list[i].rect.h >= list[i + 1].rect.h);
    }
    ASSERT_TRUE(list[at].rect.h > list[at + 1].rect.h && list[at + 1].rect.h > list[at + 2].rect.h);
    // Click, wheel, keys and the bar all go to pages.
    Rect r = g->globalRect();
    const Rect& p = list[at + 2].rect;
    f.app.window()->onMouseDown(MouseButton::Left, r.x + p.x + p.w / 2, r.y + p.y + p.h / 2, Mods(), 1);
    f.app.window()->onMouseUp(MouseButton::Left, r.x + p.x, r.y + p.y, Mods());
    ASSERT_EQ(size_t(42), d->current());
    ASSERT_EQ(d->pageStart(42), v->editor()->caret());
    f.app.window()->onWheel(-1, r.x + 50, r.y + 50, Mods());
    ASSERT_EQ(size_t(43), d->current());
    f.key(KeyPageUp);
    ASSERT_EQ(size_t(33), d->current());
    f.app.window()->onMouseDown(MouseButton::Left, r.right() - 4, r.bottom() - 2, Mods(), 1);
    ASSERT_EQ(d->pageCount() - 1, d->current());
    f.app.window()->onMouseMove(r.right() - 4, r.y + 1, Mods(), true);
    ASSERT_EQ(size_t(0), d->current());
    f.app.window()->onMouseUp(MouseButton::Left, r.right() - 4, r.y + 1, Mods());
    ASSERT_EQ(size_t(0), g->previews().front().page);
    ASSERT_TRUE(g->previews().front().rect.y <= 12);
    f.app.window()->paintNow();
    return true;
}

// Clicks the preview of a page; false: it is not visible.
bool clickPreview(Fixture& f, GraphPanel* g, size_t page) {
    Rect r = g->globalRect();
    for (const auto& p : g->previews()) {
        if (p.page != page) continue;
        f.app.window()->onMouseDown(MouseButton::Left, r.x + p.rect.x + p.rect.w / 2, r.y + p.rect.y + p.rect.h / 2, Mods(), 1);
        f.app.window()->onMouseUp(MouseButton::Left, r.x + p.rect.x + p.rect.w / 2, r.y + p.rect.y + p.rect.h / 2, Mods());
        return true;
    }
    return false;
}

bool ContextView_SelectingAPreviewLoadsThatPageAndItsNeighbours() {
    Fixture f;
    std::string text = lines(5000);
    ContextView* v = f.open(f.write("a.txt", text));
    PageDocument* d = v->document();
    MemoryDatabase& db = *f.library->databases.back();
    v->editor()->goToPage(40);
    auto inMemory = [&] {
        std::vector<size_t> pages;
        for (size_t i = 0; i < d->pageCount(); ++i) if (d->isLoaded(i)) pages.push_back(i);
        return pages;
    };
    ASSERT_TRUE((inMemory() == std::vector<size_t>{39, 40, 41}));

    db.read.clear();
    f.app.window()->paintNow();  // the previews of all the other pages come from memory
    ASSERT_TRUE(db.read.empty() && v->panel()->previews().size() > 8);

    ASSERT_TRUE(clickPreview(f, v->panel(), 44));
    ASSERT_TRUE((inMemory() == std::vector<size_t>{43, 44, 45}));
    ASSERT_TRUE((db.read == std::vector<PageId>{d->pageId(43), d->pageId(44), d->pageId(45)}));  // these and no others
    for (size_t i = 43; i <= 45; ++i) ASSERT_TRUE(d->text(i) == text.substr(static_cast<size_t>(d->pageStart(i)), d->text(i).size()));

    // The next page along: only what is missing is read. What was edited goes to the database when it leaves memory.
    f.type("Edited ");
    PageId edited = d->pageId(44);
    ASSERT_TRUE(db.pages.at(edited).text.find("Edited ") == std::string::npos);
    db.read.clear();
    ASSERT_TRUE(clickPreview(f, v->panel(), 45));
    ASSERT_TRUE((db.read == std::vector<PageId>{d->pageId(46)}));
    ASSERT_TRUE(clickPreview(f, v->panel(), 48));
    ASSERT_TRUE((inMemory() == std::vector<size_t>{47, 48, 49}));
    ASSERT_EQ(size_t(0), db.pages.at(edited).text.find("Edited "));

    // The database does not answer: the editor stays where it is and says so.
    db.failAfterWrites = 0;
    ASSERT_TRUE(clickPreview(f, v->panel(), 52));
    ASSERT_TRUE((inMemory() == std::vector<size_t>{47, 48, 49}) && d->current() == 48);
    ASSERT_TRUE(v->statusText().find("store is down") == 0);
    db.failAfterWrites = -1;
    ASSERT_TRUE(clickPreview(f, v->panel(), 52));
    ASSERT_EQ(size_t(52), d->current());
    ASSERT_TRUE(v->statusText().find("store is down") == std::string::npos);
    ASSERT_TRUE(v->save(false));
    return true;
}

// With a real TissDB: a page is changed behind the editor's back. Selecting its preview shows the change, so
// it was read at that moment and had not been in memory.
bool ContextView_PreviewsLoadPagesFromTissDb() {
    const char* user = std::getenv("HOME");
    std::string exe = findTissDb(TissDbOptions::fromEnvironment((fs::path(user ? user : ".") / ".quanta_haba").string(), ""));
    if (exe.empty()) { std::cout << "(skipped: TissDB is not installed) "; return true; }
    Fixture f;
    TissDbOptions o;
    o.executable = exe;
    o.home = (f.dir / "tissdb").u8string();
    auto library = std::make_unique<TissDbLibrary>(o);
    TissDbConnector& db = library->connector();
    f.app.setPageLibrary(std::move(library));
    ContextView* v = f.open(f.write("a.txt", lines(5000)));
    ASSERT_TRUE(v && v->document());
    PageDocument* d = v->document();
    v->editor()->goToPage(40);

    std::string name = db.databases().at(0), id = "p" + std::to_string(d->pageId(44));
    TissDbDocument page = *db.get(name, "pages", id);
    std::string changed = page.text("text");
    changed.replace(0, 3, "NEW");
    page.fields["text"] = changed;
    db.put(name, "pages", page);

    ASSERT_TRUE(clickPreview(f, v->panel(), 44));
    ASSERT_TRUE(d->text(44) == changed && d->loadedPages() == 3);
    f.type("typed ");
    ASSERT_TRUE(clickPreview(f, v->panel(), 47));
    ASSERT_EQ(size_t(0), db.get(name, "pages", id)->text("text").find("typed NEW"));
    ASSERT_TRUE(v->save(false));
    return true;
}

bool ContextView_FindAndReplace() {
    Fixture f;
    std::string text = lines(3000);
    ContextView* v = f.open(f.write("a.txt", text));
    f.key('F', true);
    f.type("number 2999");
    f.key(KeyReturn);
    ASSERT_EQ(std::string("number 2999"), v->editor()->selectedText());
    ASSERT_EQ(v->document()->pageCount() - 1, v->document()->current());
    f.key(KeyReturn);  // the only one: found again
    ASSERT_TRUE(v->statusText().find("Continued from the start.") == 0);
    f.key(KeyEscape);
    f.type("X");       // back in the text, replacing the selection
    ASSERT_TRUE(all(v).find("number 2999") == std::string::npos);
    f.key('Z', true);
    // Replace all, undo: the editor stays on its page.
    v->editor()->goToPage(20);
    f.key('H', true);
    f.key('A', true);
    f.type("garden");
    for (int i = 0; i < 12 && all(v) == text; ++i) {
        f.key(KeyTab);  // to "Replace with", then "Replace All"
        auto* b = dynamic_cast<Button*>(f.app.window()->focusWidget());
        if (dynamic_cast<LineEdit*>(f.app.window()->focusWidget())) f.type("meadow");
        if (b && b->text() == "Replace All") { f.key(' '); v->wait(); }
    }
    std::string expected = text;
    for (size_t at = 0; (at = expected.find("garden", at)) != std::string::npos;) expected.replace(at, 6, "meadow");
    ASSERT_TRUE(all(v) == expected);
    ASSERT_TRUE(v->statusText().find("Replaced 2970 matches.") == 0);
    ASSERT_EQ(size_t(20), v->document()->current());
    v->undo();
    v->wait();
    ASSERT_TRUE(all(v) == text);
    ASSERT_EQ(size_t(20), v->document()->current());
    return true;
}

bool ContextView_SpellsOnlyNearPages() {
    Fixture f;
    std::string text = lines(3000);
    size_t far = text.size() - 200;
    text.insert(far, "fahr");
    ContextView* v = f.open(f.write("a.txt", text));
    PageEditor* e = v->editor();
    SpellChecker probe((f.dir / "none").string());
    if (!probe.load("en_US")) { std::cout << "(skipped: " << probe.problem() << ") "; return true; }
    f.type("gardn ");
    ASSERT_EQ(size_t(1), e->misspellings(0).size());
    ASSERT_EQ(size_t(0), e->misspellings(1).size());
    ASSERT_EQ(size_t(0), e->misspellings(v->document()->pageCount() - 1).size());  // not in memory: not checked
    f.app.window()->paintNow();
    // The menu offers the correction, and it is applied.
    auto items = e->menuAt(2);
    ASSERT_EQ(std::string("garden"), items.front().label);
    items.front().action();
    ASSERT_EQ(std::string("garden C"), all(v).substr(0, 8));
    f.key('Z', true);
    e->select(0, 0);
    f.key(KeyF7);
    ASSERT_EQ(std::string("gardn"), e->selectedText());
    for (const auto& it : e->menuAt(2)) if (it.label == "Ignore") { it.action(); break; }
    ASSERT_EQ(size_t(0), e->misspellings(0).size());
    f.key(KeyF7);
    ASSERT_TRUE(v->statusText().find("No more misspellings") == 0);
    e->goToPage(v->document()->pageCount() - 1);
    size_t found = e->misspellings(v->document()->pageCount() - 1).size() + e->misspellings(v->document()->pageCount() - 2).size();
    ASSERT_EQ(size_t(1), found);
    return true;
}

bool ContextView_LineEndingsAndLongLines() {
    Fixture f;
    ContextView* v = f.open(f.write("dos.txt", "one\r\ntwo\r\n"));
    PageEditor* e = v->editor();
    f.key(KeyEnd);
    ASSERT_EQ(uint64_t(3), e->caret());
    f.key(KeyRight);
    ASSERT_EQ(uint64_t(5), e->caret());  // over both characters of the line break
    f.key(KeyBackspace);
    ASSERT_EQ(std::string("onetwo\r\n"), all(v));
    f.key(KeyReturn);
    ASSERT_EQ(std::string("one\r\ntwo\r\n"), all(v));
    ASSERT_TRUE(f.app.runMenuItem("File", "Save"));
    // One endless line: wrapped, walked and edited like any other text.
    std::string line;
    for (int i = 0; i < 12000; ++i) line += i % 9 == 0 ? " " : "x";
    v = f.open(f.write("long.txt", line));
    ASSERT_TRUE(v->document()->pageCount() == 1);
    f.app.window()->paintNow();
    uint64_t before = 0;
    for (int i = 0; i < 5; ++i) { f.key(KeyDown); ASSERT_TRUE(v->editor()->caret() > before + 20); before = v->editor()->caret(); }
    f.key(KeyEnd);
    f.type("!");
    ASSERT_EQ(line.size() + 1, v->document()->size());
    ASSERT_TRUE(f.app.runMenuItem("File", "Save"));
    return true;
}

bool ContextView_RecoversAndKeepsTheDocumentOverLanguageChanges() {
    Fixture f;
    std::string path = f.write("a.txt", lines(400));
    ContextView* v = f.open(path);
    f.type("kept ");
    ASSERT_TRUE(v->document()->flush());
    // Another language rebuilds the view around the same document.
    f.app.runMenuItem("View", "Presentation Editor");
    ASSERT_TRUE(f.app.context() == nullptr);
    f.app.runMenuItem("View", "Context Editor (Large Documents)");
    v = f.app.context();
    ASSERT_TRUE(v && all(v).substr(0, 5) == "kept ");
    // "Crash": a second editor finds the edits that were never saved.
    auto db = f.library->databases.back();
    {
        MemoryLibrary other;
        other.databases.push_back(db);
        struct NoHost : Host {
            Window* mainWindow() override { return w; }
            void log(const std::string&) override {}
            void documentStateChanged() override {}
            Window* w = nullptr;
        } host;
        Window w("second", 1000, 700);
        host.w = &w;
        auto* again = new ContextView(w.root(), host, other, ContextView::State());
        again->setGeometry(0, 0, 1000, 700);
        ASSERT_TRUE(again->open(path));
        again->wait();
        ASSERT_TRUE(again->document()->dirty() && all(again).substr(0, 5) == "kept ");
        ASSERT_TRUE(again->statusText().find("Unsaved edits were restored.") == 0);
        delete again;
    }
    ASSERT_TRUE(v->save(false));
    return true;
}

bool ContextView_ShowsWhyNothingOpened() {
    Fixture f;
    f.library->failure = "TissDB could not be built.";
    ContextView* v = f.open(f.write("a.txt", "text\n"));
    ASSERT_TRUE(v && !v->document() && v->info() == f.library->failure);
    f.app.window()->paintNow();
    f.type("ignored");
    f.key(KeyF7);
    f.key('F', true);
    f.library->failure.clear();
    for (Widget* c : v->children()) if (auto* b = dynamic_cast<Button*>(c)) if (b->text() == "Try Again") { ASSERT_TRUE(b->visible()); b->onClick(); }
    v->wait();
    ASSERT_EQ(std::string("text\n"), all(v));
    ASSERT_EQ(2, f.library->prepared);
    return true;
}

// Presses a button of the dialog in front; `before` can fill in its fields.
std::function<void()> press(const std::string& text, std::function<void(Window*)> before = nullptr) {
    return [text, before] {
        Window* w = Window::all().back();
        if (before) before(w);
        for (Widget* c : w->root()->children())
            if (auto* b = dynamic_cast<Button*>(c)) if (b->text() == text && b->enabled()) { auto f = b->onClick; f(); return; }
    };
}
std::function<void(Window*)> field(size_t n, const std::string& text) {
    return [n, text](Window* w) {
        size_t i = 0;
        for (Widget* c : w->root()->children()) if (auto* e = dynamic_cast<LineEdit*>(c)) if (i++ == n) e->setText(text);
    };
}

bool ContextView_AsksBeforeInstallingTissDb() {
    Fixture f;
    f.library->installed = false;
    std::string path = f.write("a.txt", "text\n"), title;
    NullPlatform& np = platform();
    np.script = {press("Not Now", [&](Window* w) { title = w->title(); })};
    f.app.openInContext(path);
    ContextView* v = f.app.context();
    ASSERT_TRUE(np.script.empty() && title == "Install TissDB");
    ASSERT_TRUE(!v->document() && !v->busy() && v->info() == "TissDB is not installed." && f.library->prepared == 0);
    f.app.offerPageStore();  // at start-up: not a second time
    f.library->installed = true;
    for (Widget* c : v->children()) if (auto* b = dynamic_cast<Button*>(c)) if (b->text() == "Try Again") b->onClick();
    v->wait();
    ASSERT_EQ(std::string("text\n"), all(v));
    return true;
}

bool ContextView_InstallsTissDbFromAFolderAtStartUp() {
    if (std::system("make --version >/dev/null 2>&1") != 0) { std::cout << "(skipped: no make) "; return true; }
    Fixture f;
    const char* keep = std::getenv("QUANTA_HABA_TISSDB");
    std::string kept = keep ? keep : "";
    ::unsetenv("QUANTA_HABA_TISSDB");
    f.library->installed = false;
    fs::create_directories(f.dir / "quanta_tissu" / "tissdb");
    f.write("quanta_tissu/tissdb/main.cpp", "");
    f.write("quanta_tissu/tissdb/Makefile", "BUILD_DIR = build\nall:\n\t@echo compiling\n\t@printf '#!/bin/sh\\n' > $(BUILD_DIR)/tissdb\n\t@chmod +x $(BUILD_DIR)/tissdb\n");
    std::string error;
    NullPlatform& np = platform();
    Window* main = f.app.window();
    std::function<void()> untilClosed = [&] {  // the installation runs on its own thread
        if (Window::all().back() == main || !Window::all().back()->isOpen()) return;
        np.script.push_front(untilClosed);
        ::usleep(2000);
    };
    std::function<void()> untilError = [&] {
        for (Widget* c : Window::all().back()->root()->children())
            if (auto* l = dynamic_cast<Label*>(c)) if (l->text().find("No TissDB sources") == 0) { error = l->text(); return; }
        np.script.push_front(untilError);
        ::usleep(2000);
    };
    np.script = {press("Install from Local Folder", field(0, (f.dir / "nothing").string())), untilError,  // can be corrected
                 press("Install from Local Folder", field(0, (f.dir / "quanta_tissu").string())), untilClosed};
    f.app.offerPageStore();
    np.script.clear();
    if (keep) ::setenv("QUANTA_HABA_TISSDB", kept.c_str(), 1);
    ASSERT_TRUE(error.find("nothing") != std::string::npos);
    ASSERT_TRUE(fs::exists(f.dir / "config" / "tissdb" / "bin" / "tissdb"));
    return true;
}

bool ContextView_BinaryDocuments() {
    Fixture f;
    NullPlatform& np = platform();
    std::string text = lines(2000), plain = f.write("a.txt", text), habad = (f.dir / "a.habad").string();
    ContextView* v = f.open(plain);
    // Save As: the chosen type gives the name its extension.
    np.script = {press("Save", [&](Window* w) {
        field(1, (f.dir / "a").string())(w);
        for (Widget* c : w->root()->children()) if (auto* b = dynamic_cast<ComboBox*>(c)) { b->setCurrent(1); b->onChange(1); }
    })};
    ASSERT_TRUE(v->save(true));
    ASSERT_TRUE(v->path() == habad && readHabad(habad) == text && f.read("a.txt") == text);
    v->editor()->select(0, 0);
    f.type("New ");
    ASSERT_TRUE(v->save(false) && readHabad(habad) == "New " + text);
    // Opened from the presentation editor, a text document comes here and a presentation stays there.
    f.app.runMenuItem("View", "Presentation Editor");
    ASSERT_TRUE(f.app.openPath(habad) && f.app.context() != nullptr);
    f.app.context()->wait();
    ASSERT_TRUE(all(f.app.context()) == "New " + text);
    f.app.runMenuItem("View", "Presentation Editor");
    std::string talk = (f.dir / "talk.habad").string();
    writeHabad(talk, HabadKind::Presentation, "<content_layer>\nHello\n</content_layer>\n");
    ASSERT_TRUE(f.app.openPath(talk) && f.app.context() == nullptr && f.app.currentFile() == talk);
    ASSERT_TRUE(f.app.presentation()->rawText().find("Hello") != std::string::npos);
    HabadKind kind = HabadKind::Text;
    ASSERT_TRUE(f.app.runMenuItem("File", "Save") && readHabad(talk, &kind).find("Hello") != std::string::npos && kind == HabadKind::Presentation);
    // A damaged one is refused.
    f.write("bad.habad", f.read("talk.habad") + "x");
    np.script = {press("OK")};
    ASSERT_TRUE(!f.app.openPath((f.dir / "bad.habad").string()) && np.script.empty() && f.app.currentFile() == talk);
    return true;
}

Button* button(Widget* w, const std::string& text) {
    for (Widget* c : w->children()) if (auto* b = dynamic_cast<Button*>(c)) if (b->text() == text) return b;
    return nullptr;
}
std::vector<ComboBox*> combos(Widget* w) {
    std::vector<ComboBox*> out;
    for (Widget* c : w->children()) if (auto* b = dynamic_cast<ComboBox*>(c)) out.push_back(b);
    return out;
}
void click(Window* w, int x, int y) {
    w->onMouseMove(x, y, Mods(), false);
    w->onMouseDown(MouseButton::Left, x, y, Mods(), 1);
    w->onMouseUp(MouseButton::Left, x, y, Mods());
}
void click(Widget* t) { Rect g = t->globalRect(); click(t->window(), g.x + g.w / 2, g.y + g.h / 2); }

bool ContextView_FontsAndStyles() {
    Fixture f;
    std::string path = f.write("a.txt", lines(6000));
    ContextView* v = f.open(path);
    PageDocument* d = v->document();
    Button *bold = button(v, "B"), *italic = button(v, "I"), *underline = button(v, "U"), *copy = button(v, "Copy"), *paste = button(v, "Paste");
    ComboBox *font = combos(v)[0], *size = combos(v)[1];
    ASSERT_TRUE(bold && italic && underline && copy && paste && !copy->enabled() && paste->enabled() && !bold->checked());
    // The selection; typing goes on in the page.
    v->editor()->select(0, 7);
    ASSERT_TRUE(copy->enabled());
    click(bold);
    ASSERT_TRUE(v->editor()->hasFocus() && bold->checked() && d->style(0, false).bold && d->style(6, false).bold && !d->style(7, false).bold);
    ASSERT_TRUE(v->editor()->selectedText() == "Chapter" && d->dirty());
    f.key('I', true);
    f.key('U', true);
    ASSERT_TRUE(italic->checked() && underline->checked() && d->style(3, false).italic && d->style(3, false).underline);
    // A font: its box opens with the installed ones, a letter finds one.
    click(font);
    ASSERT_TRUE(f.app.window()->popup() != nullptr && font->items().size() == 3);
    for (char c : std::string("TEST SE")) f.key(c);
    f.key(KeyReturn);
    ASSERT_TRUE(f.app.window()->popup() == nullptr && d->style(0, false).font == "Test Serif" && font->current() == 2);
    size->setCurrent(9);
    size->onChange(9);
    ASSERT_EQ(24, d->style(0, false).size);
    f.app.window()->paintNow();
    // Copy and paste keep it, text from elsewhere takes the style of its surroundings.
    click(copy);
    ASSERT_EQ(std::string("Chapter"), platform().clipboard);
    v->editor()->select(d->size(), d->size());
    ASSERT_TRUE(!bold->checked());
    click(paste);
    ASSERT_TRUE(d->style(d->size() - 1, false).bold && d->style(d->size() - 1, false).font == "Test Serif");
    platform().clipboard = "other";
    v->editor()->select(20, 20);
    click(paste);
    ASSERT_TRUE(d->textRange(20, 5) == "other" && d->style(20, false).plain());
    // Without a selection: what is typed next, until the caret moves.
    click(italic);
    ASSERT_TRUE(italic->checked() && !d->style(24, false).italic);
    f.type("xy");
    click(italic);
    f.type("z");
    ASSERT_TRUE(d->style(25, false).italic && d->style(26, false).italic && !d->style(27, false).italic);
    click(bold);
    f.key(KeyLeft);
    ASSERT_TRUE(!bold->checked());
    // The whole document is a job and one undo step.
    f.key('A', true);
    click(bold);  // "Chapter" at its start is bold: off
    ASSERT_TRUE(v->busy() && !bold->enabled());
    v->wait();
    ASSERT_TRUE(bold->enabled());
    ASSERT_TRUE(!d->style(0, false).bold && !d->style(d->size() - 1, false).bold);
    size->setCurrent(0);
    size->onChange(0);
    v->wait();
    ASSERT_TRUE(d->style(0, false).size == 8 && d->style(d->size() / 2, false).size == 8 && d->style(0, false).font == "Test Serif");
    f.app.window()->paintNow();
    v->undo();
    v->wait();
    ASSERT_TRUE(d->style(0, false).size == 24 && d->style(d->size() / 2, false).size == 0);

    // Plain text cannot keep it: asks, once per file.
    NullPlatform& np = platform();
    std::string text = all(v);
    np.script = {press("Cancel")};
    ASSERT_TRUE(!v->save(false) && np.script.empty() && d->dirty());
    np.script = {press("No")};
    ASSERT_TRUE(v->save(false) && np.script.empty() && f.read("a.txt") == text && d->lossy());
    v->editor()->select(0, 0);
    f.type("A");
    ASSERT_TRUE(v->save(false) && f.read("a.txt") == "A" + text);
    v = f.open(path);  // shows what the file has
    ASSERT_TRUE(!v->document()->formatted() && all(v) == "A" + text);
    f.key('A', true);
    f.key('B', true);
    v->wait();
    np.script = {press("Yes")};
    ASSERT_TRUE(v->save(false) && np.script.empty() && fs::path(v->path()).filename() == "a.habad");
    v = f.open(v->path());
    ASSERT_TRUE(v->document()->style(5, false).bold);
    return true;
}

bool ContextView_LargeFontsLayOut() {
    Fixture f;
    ContextView* v = f.open(f.write("a.txt", lines(300)));
    PageDocument* d = v->document();
    PageEditor* e = v->editor();
    StyleChange big;
    big.size = 48;
    std::string first = d->text(0);
    size_t second = first.find('\n') + 1, third = first.find('\n', second) + 1;
    e->select(second, second + 3);
    v->restyle(big);
    f.app.window()->paintNow();
    // Up and down through rows of different heights, and back by mouse to where the caret was.
    e->select(0, 0);
    f.key(KeyDown);
    ASSERT_EQ(uint64_t(second), e->caret());
    f.key(KeyDown);
    ASSERT_TRUE(e->caret() > second);
    f.key(KeyUp);
    f.key(KeyUp);
    ASSERT_EQ(uint64_t(0), e->caret());
    std::set<uint64_t> rows;
    Rect g = e->globalRect();
    for (int y = g.y + 20; y < g.y + 320; ++y) {
        click(f.app.window(), g.x + (g.w - kScrollbarWidth) / 2 - 355, y);
        rows.insert(e->caret());
    }
    ASSERT_TRUE(rows.count(0) && rows.count(second) && rows.count(third));
    f.app.window()->paintNow();
    return true;
}

bool ContextView_PageScrollbar() {
    Fixture f;
    ContextView* v = f.open(f.write("a.txt", lines(6000)));
    Window* w = f.app.window();
    Rect g = v->editor()->globalRect();
    int x = g.right() - kScrollbarWidth / 2;
    size_t n = v->document()->pageCount();
    uint64_t caret = v->editor()->caret();
    w->onMouseDown(MouseButton::Left, x, g.y + g.h / 2, Mods(), 1);
    size_t middle = v->document()->current();
    ASSERT_TRUE(middle > n / 2 - 4 && middle < n / 2 + 4);
    w->onMouseMove(x, g.bottom() + 50, Mods(), true);
    ASSERT_EQ(n - 1, v->document()->current());
    w->onMouseMove(x, g.y - 50, Mods(), true);
    ASSERT_EQ(size_t(0), v->document()->current());
    w->onMouseUp(MouseButton::Left, x, g.y, Mods());
    w->onMouseMove(x, g.y + g.h / 2, Mods(), false);
    ASSERT_TRUE(v->document()->current() == 0 && v->editor()->caret() == caret && v->editor()->selectedText().empty());
    w->paintNow();
    return true;
}

bool ContextView_DictionaryFavorites() {
    Fixture f;
    for (int i = 0; i < 40; ++i) {
        std::string name = std::string("x") + static_cast<char>('a' + i / 10) + "_X" + static_cast<char>('A' + i % 10);
        f.write(name + ".aff", "SET UTF-8\n");
        f.write(name + ".dic", "1\nword\n");
    }
    ContextView* v = f.open(f.write("a.txt", "text\n"));
    if (combos(v)[2]->items().size() < 40) { std::cout << "(skipped: dictionaries are not listed) "; return true; }
    f.app.window()->onResize(900, 600);
    // On a narrow window the tools need two rows, and nothing lies on top of anything else.
    std::vector<Rect> tools;
    for (Widget* c : v->children()) if (c->visible() && c->geometry().y < 66 && (dynamic_cast<Button*>(c) || dynamic_cast<ComboBox*>(c))) tools.push_back(c->geometry());
    ASSERT_EQ(size_t(9), tools.size());
    for (size_t i = 0; i < tools.size(); ++i)
        for (size_t k = 0; k < i; ++k) ASSERT_TRUE(tools[i].intersect(tools[k]).empty());
    ComboBox* box = combos(v)[2];
    click(box);
    Widget* list = f.app.window()->popup();
    ASSERT_TRUE(list && list->height() < 500 && list->geometry().bottom() <= 600);  // a box, not the whole window
    for (char c : std::string("XC-XB")) f.key(c);  // xc_XB
    f.key(' ');
    ASSERT_TRUE(box->favorites == std::vector<std::string>{"xc_XB"});
    f.key(KeyEscape);
    Settings saved;
    ASSERT_EQ(std::string("xc_XB"), saved.value("spelling_favorites"));
    // Listed first: Off, the heading, the favorite. Its star takes it off the list, a click on its name chooses it.
    click(box);
    list = f.app.window()->popup();
    Rect g = list->globalRect();
    int rh = (g.h - 2) / 14;
    f.app.window()->paintNow();
    click(f.app.window(), g.x + 40, g.y + 1 + 2 * rh + rh / 2);
    ASSERT_TRUE(f.app.window()->popup() == nullptr && box->items()[static_cast<size_t>(box->current())] == "xc_XB" && Settings().value("spelling") == "xc_XB");
    // Dragging the scrollbar, then the last one.
    click(box);
    list = f.app.window()->popup();
    int bar = g.right() - kScrollbarWidth / 2;
    f.app.window()->onMouseDown(MouseButton::Left, bar, g.y + 5, Mods(), 1);
    f.app.window()->onMouseMove(bar, g.bottom() + 40, Mods(), true);
    f.app.window()->onMouseUp(MouseButton::Left, bar, g.bottom() + 40, Mods());
    ASSERT_TRUE(f.app.window()->popup() == list);
    click(f.app.window(), g.x + 40, g.bottom() - rh / 2);
    ASSERT_EQ(static_cast<int>(box->items().size()) - 1, box->current());
    click(box);
    click(f.app.window(), g.right() - kScrollbarWidth - 14, g.y + 1 + 2 * rh + rh / 2);
    ASSERT_TRUE(f.app.window()->popup() != nullptr && box->favorites.empty() && Settings().value("spelling_favorites").empty());
    f.key(KeyEscape);
    return true;
}

bool ContextView_OverwriteMode() {
    struct Restore { ~Restore() { setOverwriteMode(false); } } restore;
    Fixture f;
    ContextView* v = f.open(f.write("a.txt", "one tw\xC3\xB6 three\nnext line\r\nlast"));
    PageEditor* e = v->editor();
    Button* mode = button(v, "Insert");
    ASSERT_TRUE(mode && mode->visible());
    NullWindow* screen = platform().windows.front();
    auto caretPixels = [&] {  // of the row with the caret, in the colour of the text
        f.app.window()->paintNow();
        Rect g = e->globalRect();
        int n = 0;
        for (int y = g.y + 30; y < g.y + 70; ++y) for (int x = g.x + 40; x < g.right() - 40; ++x) n += screen->pixel(x, y) == themeColor("input_fg");
        return n;
    };
    e->select(4, 4);
    int thin = caretPixels();
    f.key(KeyInsert);
    ASSERT_TRUE(overwriteMode() && button(v, "Overwrite") == mode && caretPixels() != thin);  // the caret responds at once
    // As many characters as are typed, whole ones; together they are one undo step.
    std::string before = all(v);
    f.type("abc");
    ASSERT_EQ(std::string("one abc three\nnext line\r\nlast"), all(v));
    ASSERT_EQ(uint64_t(7), e->caret());
    v->undo();
    ASSERT_EQ(before, all(v));
    v->redo();
    ASSERT_EQ(std::string("one abc three\nnext line\r\nlast"), all(v));
    // Line breaks stay, of both kinds, and at the end of the document text is added.
    e->select(11, 11);
    f.type("EE!!");
    ASSERT_EQ(std::string("one abc thrEE!!\nnext line\r\nlast"), all(v));
    e->select(24, 24);
    f.type("XYZ");
    ASSERT_EQ(std::string("one abc thrEE!!\nnext linXYZ\r\nlast"), all(v));
    e->select(v->document()->size(), v->document()->size());
    f.type("er");
    ASSERT_EQ(std::string("one abc thrEE!!\nnext linXYZ\r\nlaster"), all(v));
    // A selection is replaced, and nothing after it. Enter and pasted text are inserted.
    e->select(0, 3);
    f.type("1");
    ASSERT_EQ(size_t(0), all(v).find("1 abc thr"));
    platform().clipboard = "__";
    f.key(KeyInsert, false, true);
    f.key(KeyReturn);
    ASSERT_EQ(size_t(0), all(v).find("1__\n abc thr"));
    e->select(0, 1);
    f.key(KeyInsert, true);
    ASSERT_TRUE(platform().clipboard == "1" && overwriteMode());
    // The new character looks like the one it replaces.
    StyleChange bold;
    bold.bold = true;
    e->select(5, 8);
    v->restyle(bold);
    e->select(5, 5);
    f.type("Q");
    ASSERT_TRUE(v->document()->style(5, false).bold && all(v)[5] == 'Q');
    // The button in the status bar, for keyboards without the key. Typing goes on in the page.
    click(mode);
    ASSERT_TRUE(!overwriteMode() && mode->text() == "Insert" && e->hasFocus());
    std::string text = all(v);
    f.type("i");
    ASSERT_EQ(text.size() + 1, all(v).size());
    return true;
}

bool ContextView_SaysInAPopupThatAFileIsOpenElsewhere() {
    Fixture f;
    NullPlatform& np = platform();
    std::string a = f.write("a.txt", "first\n"), b = f.write("b.txt", "second\n"), seen;
    auto ok = press("OK", [&](Window* w) {
        seen += w->title() + "|";
        for (Widget* c : w->root()->children()) if (auto* l = dynamic_cast<Label*>(c)) seen += l->text();
    });
    std::string expected = "File Already Open|" + a + " is already open in another editor window.";
    // The editor was started with the file: after the popup it has an empty document.
    f.library->busy = a;
    np.script = {ok};
    ContextView* v = f.open(a);
    ASSERT_TRUE(np.script.empty() && seen == expected);
    ASSERT_TRUE(v->document() && v->path().empty() && all(v).empty() && !v->busy());
    // With a document open, that one stays as it is, and nothing is asked about its unsaved changes.
    f.open(b);
    v->editor()->select(3, 3);
    f.type("X");
    seen.clear();
    np.script = {ok};
    f.app.openInContext(a);
    ASSERT_TRUE(np.script.empty() && seen == expected);
    ASSERT_TRUE(v->path() == b && all(v) == "secXond\n" && v->document()->dirty() && v->editor()->caret() == 4);
    f.type("Y");
    ASSERT_EQ(std::string("secXYond\n"), all(v));
    ASSERT_TRUE(v->save(false));
    // Closed over there: it opens.
    f.library->busy.clear();
    f.open(a);
    ASSERT_TRUE(v->path() == a && all(v) == "first\n");
    return true;
}

// Lets timers that are due run, for so many milliseconds.
void settle(int ms) {
    for (int i = 0; i * 5 < ms; ++i) { Application::instance().process(); ::usleep(5000); }
}
// The dialogs that come up, as "title|text", and an answer for each.
std::function<void()> reply(std::string& seen, const std::string& text) {
    return press(text, [&seen](Window* w) {
        seen = w->title() + "|";
        for (Widget* c : w->root()->children()) if (auto* l = dynamic_cast<Label*>(c)) seen += l->text();
    });
}

bool ContextView_AsksAboutUnsavedChanges() {
    Fixture f;
    NullPlatform& np = platform();
    std::string a = f.write("a.txt", "first\n"), b = f.write("b.txt", "second\n"), seen;
    ContextView* v = f.open(a);
    f.type("1");
    // Cancel: nothing happens. Yes: saved, then opened. No: the edits are gone.
    np.script = {reply(seen, "Cancel")};
    ASSERT_TRUE(!v->open(b) && np.script.empty() && v->path() == a && all(v) == "1first\n");
    ASSERT_EQ(std::string("Unsaved Changes|Save changes to a.txt?"), seen);
    np.script = {reply(seen, "Yes")};
    ASSERT_TRUE(v->open(b));
    v->wait();
    ASSERT_TRUE(np.script.empty() && f.read("a.txt") == "1first\n" && v->path() == b);
    f.type("2");
    np.script = {reply(seen, "No")};
    ASSERT_TRUE(v->open(a));
    v->wait();
    ASSERT_TRUE(np.script.empty() && f.read("b.txt") == "second\n" && all(v) == "1first\n");
    f.open(b);
    ASSERT_EQ(std::string("second\n"), all(v));  // not restored: the user did not want them

    // A new document asks too, has no name, and Save asks for one.
    f.type("3");
    np.script = {reply(seen, "No")};
    v->newDocument();
    v->wait();
    ASSERT_TRUE(np.script.empty() && v->path().empty() && all(v).empty() && v->displayName() == "Untitled.txt");
    f.type("text");
    np.script = {reply(seen, "Cancel")};
    ASSERT_TRUE(!v->save(false) && np.script.empty() && v->document()->dirty());
    np.script = {reply(seen, "Yes"), press("Cancel")};  // Yes, but then no name: the document stays open
    ASSERT_TRUE(!v->confirmClose() && np.script.empty() && all(v) == "text");
    np.script = {press("Save", field(1, (f.dir / "c").string()))};
    ASSERT_TRUE(v->save(false) && f.read("c.txt") == "text" && v->displayName() == "c.txt" && v->confirmClose());

    // A file that is not there.
    np.script = {reply(seen, "OK")};
    ASSERT_TRUE(!v->open((f.dir / "none.txt").string()) && np.script.empty() && seen.find("File Load Error|") == 0 && seen.find("none.txt") != std::string::npos);
    ASSERT_EQ(std::string("text"), all(v));
    return true;
}

bool ContextView_NoticesChangesByOtherPrograms() {
    Fixture f;
    NullPlatform& np = platform();
    std::string path = f.write("a.txt", "first\n"), seen;
    ContextView* v = f.open(path);
    f.type("mine ");
    f.write("a.txt", "theirs, and longer\n");
    np.script = {reply(seen, "No")};
    ASSERT_TRUE(!v->save(false) && np.script.empty() && seen.find("a.txt was changed by another program. Overwrite it?") != std::string::npos);
    ASSERT_EQ(std::string("theirs, and longer\n"), f.read("a.txt"));
    np.script = {reply(seen, "Yes")};
    ASSERT_TRUE(v->save(false) && f.read("a.txt") == "mine first\n");

    // After a crash: the unsaved edits, or the file as it is now.
    auto again = [&](const char* answer) {
        f.type("more ");
        v->document()->flush();
        f.write("a.txt", "theirs, and longer again\n");
        auto db = std::make_shared<MemoryDatabase>();
        db->pages = f.library->databases.back()->pages;
        db->meta = f.library->databases.back()->meta;
        np.script = {press("No")};
        v->newDocument();
        v->wait();
        f.library->databases = {db};
        np.script = {reply(seen, answer)};
        v->open(path);
        v->wait();
        v->wait();
        return np.script.empty() && seen.find("Keep your edits?") != std::string::npos;
    };
    ASSERT_TRUE(again("Yes"));
    ASSERT_TRUE(all(v) == "mine more first\n" && v->document()->dirty());
    np.script = {press("Yes")};
    ASSERT_TRUE(v->save(false));
    ASSERT_TRUE(again("No"));
    ASSERT_TRUE(all(v) == "theirs, and longer again\n" && !v->document()->dirty());
    return true;
}

bool ContextView_SaysWhenTheStoreFails() {
    Fixture f;
    NullPlatform& np = platform();
    std::string text = lines(3000), path = f.write("a.txt", text), seen;
    ContextView* v = f.open(path);
    MemoryDatabase& db = *f.library->databases.back();
    v->undo();
    ASSERT_EQ(size_t(0), v->statusText().find("Nothing to undo"));
    v->redo();
    ASSERT_EQ(size_t(0), v->statusText().find("Nothing to redo"));
    // Half a second after the last key the edits go to the store. When that fails the text is still there.
    f.type("A");
    db.failAfterWrites = 0;
    settle(700);
    ASSERT_TRUE(v->statusText().find("store is down") == 0 && v->document()->text(0).substr(0, 2) == "AC");
    // So does the rest; each says why, and nothing is lost.
    np.script = {reply(seen, "OK")};
    ASSERT_TRUE(!v->save(false) && np.script.empty() && seen.find("Save Failed|store is down") == 0 && f.read("a.txt") == text && v->document()->dirty());
    f.key('H', true);
    f.type("number");
    f.key(KeyReturn);
    np.script = {reply(seen, "OK")};
    button(v, "Replace All")->onClick();
    v->wait();
    ASSERT_TRUE(np.script.empty() && seen.find("Replace All|store is down") == 0);
    f.key('A', true);  // the field
    f.type("2999");    // on a page that is not in memory
    f.key(KeyReturn);
    bool said = false;
    for (Widget* c : v->children()) if (auto* l = dynamic_cast<Label*>(c)) said = said || l->text() == "store is down";
    ASSERT_TRUE(said);
    db.failAfterWrites = -1;
    ASSERT_TRUE(v->save(false) && f.read("a.txt") == "A" + text);
    return true;
}

// TissDB stops while a document is open: whatever needs a page that is not in memory says so and changes nothing.
bool ContextView_KeepsRunningWhenTheStoreStops() {
    Fixture f;
    std::string text = lines(3000);
    ContextView* v = f.open(f.write("a.txt", text));
    PageEditor* e = v->editor();
    PageDocument* d = v->document();
    MemoryDatabase& db = *f.library->databases.back();
    Rect g = e->globalRect();
    auto says = [&](const std::function<void()>& action) {
        v->document();
        db.failAfterWrites = 0;
        f.key(KeyEscape);
        action();
        bool said = v->statusText().find("store is down") == 0;
        db.failAfterWrites = -1;
        return said;
    };
    platform().clipboard = "before";
    f.key('A', true);
    ASSERT_TRUE(says([&] { f.key('C', true); }) && platform().clipboard == "before");
    ASSERT_TRUE(says([&] { f.key('X', true); }) && platform().clipboard == "before" && all(v) == text);
    ASSERT_TRUE(says([&] { f.key(KeyDelete); }) && all(v) == text);
    ASSERT_TRUE(says([&] { f.type("x"); }) && all(v) == text);
    // The caret is far from what is on the screen.
    struct Restore { ~Restore() { setOverwriteMode(false); } } restore;
    auto away = [&] {
        e->select(d->pageStart(2) + 20, d->pageStart(2) + 20);
        for (int i = 0; i < 1500; ++i) f.app.window()->onWheel(-1, g.x + 200, g.y + 200, Mods());
        return d->current() > 30;
    };
    struct Case { int key; bool ctrl; };
    for (Case c : {Case{KeyLeft, false}, Case{KeyRight, false}, Case{KeyLeft, true}, Case{KeyRight, true}, Case{KeyUp, false}, Case{KeyEnd, false},
                   Case{KeyBackspace, false}, Case{KeyDelete, true}, Case{KeyReturn, false}}) {
        ASSERT_TRUE(away());
        ASSERT_TRUE(says([&] { f.key(c.key, c.ctrl); }));
        ASSERT_TRUE(all(v) == text);
    }
    setOverwriteMode(true);
    ASSERT_TRUE(away() && says([&] { f.type("x"); }) && all(v) == text);
    setOverwriteMode(false);
    // The find bar with a selection that is far away, and its Replace.
    e->select(d->pageStart(2) + 20, d->pageStart(2) + 26);
    for (int i = 0; i < 1500; ++i) f.app.window()->onWheel(-1, g.x + 200, g.y + 200, Mods());
    db.failAfterWrites = 0;
    f.key('H', true);
    for (Widget* c : v->children()) if (auto* l = dynamic_cast<LineEdit*>(c)) { l->setText("garden"); l->onChange(); break; }
    button(v, "Replace")->onClick();
    f.app.window()->paintNow();
    db.failAfterWrites = -1;
    ASSERT_TRUE(all(v) == text && !d->dirty());
    return true;
}

bool ContextView_FindsOneByOne() {
    Fixture f;
    std::string text = "one two One twofold\nTWO one\n";
    ContextView* v = f.open(f.write("a.txt", text));
    PageEditor* e = v->editor();
    auto status = [&] { std::string s; for (Widget* c : v->children()) if (auto* l = dynamic_cast<Label*>(c)) if (l->role == "secondary") s = l->text(); return s; };
    e->select(4, 7);
    f.key('F', true);  // with the selected word
    ASSERT_TRUE(dynamic_cast<LineEdit*>(f.app.window()->focusWidget()) && dynamic_cast<LineEdit*>(f.app.window()->focusWidget())->text() == "two");
    settle(300);
    ASSERT_EQ(std::string("On 1 of 1 pages"), status());
    f.app.window()->paintNow();  // with the matches marked
    auto at = [&] { return std::make_pair(e->selectionStart(), e->selectionEnd()); };
    using Range = std::pair<uint64_t, uint64_t>;
    f.key(KeyReturn);
    ASSERT_TRUE(at() == Range(12, 15));
    f.key(KeyReturn);
    ASSERT_TRUE(at() == Range(20, 23));
    click(button(v, "Match case"));
    click(button(v, "Next"));
    ASSERT_TRUE(at() == Range(4, 7) && v->statusText().find("Continued from the start.") == 0);
    click(button(v, "Previous"));
    ASSERT_TRUE(at() == Range(12, 15) && v->statusText().find("Continued from the end.") == 0);
    click(button(v, "Whole words"));
    click(button(v, "Previous"));
    ASSERT_TRUE(at() == Range(4, 7));
    f.key('H', true);
    // Replace: only what matches, then on to the next.
    LineEdit* with = nullptr;
    for (Widget* c : v->children()) if (auto* l = dynamic_cast<LineEdit*>(c)) with = l;
    with->setFocus();
    f.type("2");
    e->select(0, 3);
    with->setFocus();
    f.key(KeyReturn);
    ASSERT_TRUE(all(v) == text && at() == Range(4, 7));
    f.key(KeyReturn);
    ASSERT_EQ("one 2 One twofold\nTWO one\n", all(v));
    click(button(v, "Match case"));
    click(button(v, "Next"));
    click(button(v, "Replace"));
    ASSERT_EQ("one 2 One twofold\n2 one\n", all(v));
    ASSERT_EQ(std::string("Text not found."), status());
    f.key('Z', true);
    ASSERT_EQ("one 2 One twofold\nTWO one\n", all(v));
    // Nothing to look for, or nothing to find.
    click(button(v, "Whole words"));
    for (Widget* c : v->children()) if (auto* l = dynamic_cast<LineEdit*>(c)) if (l != with) { l->setFocus(); l->setText("absent"); l->onChange(); }
    settle(300);
    ASSERT_EQ(std::string("Text not found."), status());
    for (Widget* c : v->children()) if (auto* l = dynamic_cast<LineEdit*>(c)) if (l != with) { l->setText(""); l->onChange(); }
    settle(300);
    v->findNext(true);
    click(button(v, "Replace"));
    click(button(v, "Replace All"));
    ASSERT_TRUE(!v->busy() && all(v) == "one 2 One twofold\nTWO one\n");
    click(button(v, "\xC3\x97"));
    ASSERT_TRUE(e->hasFocus() && !button(v, "Replace")->visible());
    click(button(v, "Find and Replace"));
    ASSERT_TRUE(button(v, "Replace")->visible());
    click(button(v, "Find and Replace"));
    ASSERT_TRUE(!button(v, "Replace")->visible());
    return true;
}

bool ContextView_PagesByNumberAndInfo() {
    Fixture f;
    NullPlatform& np = platform();
    ContextView* v = f.open(f.write("a.txt", lines(3000)));
    PageDocument* d = v->document();
    np.script = {press("OK", field(0, "12"))};
    v->goToPageDialog();
    ASSERT_TRUE(np.script.empty() && d->current() == 11 && v->editor()->caret() == d->pageStart(11));
    np.script = {press("OK", field(0, "99999"))};
    v->goToPageDialog();
    ASSERT_EQ(d->pageCount() - 1, d->current());
    for (const char* no : {"0", "x"}) {
        np.script = {press("OK", field(0, no))};
        v->goToPageDialog();
        ASSERT_EQ(d->pageCount() - 1, d->current());
    }
    np.script = {press("Cancel", field(0, "3"))};
    v->goToPageDialog();
    ASSERT_EQ(d->pageCount() - 1, d->current());
    std::string info = v->info();
    for (const std::string& part : {v->path(), "Pages: " + std::to_string(d->pageCount()), std::string("Pages in memory: 2"), std::string("Stored in: memory"), std::string(" KB")})
        ASSERT_TRUE(info.find(part) != std::string::npos);
    std::string seen;
    np.script = {reply(seen, "OK")};
    ASSERT_TRUE(f.app.runMenuItem("Tools", "Document Info") && np.script.empty());
    ASSERT_TRUE(seen.find("Pages in memory: 2") != std::string::npos);
    return true;
}

bool ContextView_KeysMoveAndDelete() {
    Fixture f;
    ContextView* v = f.open(f.write("a.txt", "the garden, line\nJos\xC3\xA9 has\n" + lines(3000)));
    PageEditor* e = v->editor();
    PageDocument* d = v->document();
    auto caretAfter = [&](int k, bool ctrl = false, bool shift = false) { f.key(k, ctrl, shift); return e->caret(); };
    ASSERT_EQ(uint64_t(4), caretAfter(KeyRight, true));
    ASSERT_EQ(uint64_t(12), caretAfter(KeyRight, true));
    ASSERT_EQ(uint64_t(4), caretAfter(KeyLeft, true));
    ASSERT_EQ(uint64_t(12), caretAfter(KeyRight, true, true));
    ASSERT_EQ(std::string("garden, "), e->selectedText());
    ASSERT_EQ(uint64_t(4), caretAfter(KeyLeft));  // to the start of the selection
    caretAfter(KeyRight, true, true);
    ASSERT_EQ(uint64_t(12), caretAfter(KeyRight));
    // Deleting: characters, words, the selection.
    std::string before = all(v);
    f.key(KeyDelete);
    ASSERT_EQ("the garden, ine\n", all(v).substr(0, 16));
    f.key(KeyBackspace, true);
    ASSERT_EQ("the ine\n", all(v).substr(0, 8));
    f.key(KeyHome);
    f.key(KeyDelete, true);
    ASSERT_EQ("ine\nJos\xC3\xA9", all(v).substr(0, 9));
    e->select(9, 9);
    f.key(KeyBackspace);  // a whole character
    ASSERT_EQ("ine\nJos ", all(v).substr(0, 8));
    f.key(KeyTab);
    ASSERT_EQ("ine\nJos\t ", all(v).substr(0, 9));
    while (d->canUndo()) f.key('Z', true);
    ASSERT_EQ(before, all(v));
    e->select(0, 0);
    f.key(KeyBackspace);
    e->select(d->size(), d->size());
    f.key(KeyDelete);
    f.key(KeyRight);
    ASSERT_EQ(before, all(v));
    f.key('C', true);  // nothing selected: the clipboard stays
    // Pages: a screen at a time, and from the top of one to the next.
    e->goToPage(10);
    ASSERT_EQ(d->pageStart(11), caretAfter(KeyPageDown, true));
    ASSERT_EQ(d->pageStart(10), caretAfter(KeyPageUp, true));
    uint64_t down = caretAfter(KeyPageDown);
    ASSERT_TRUE(down > d->pageStart(10) + 500);
    ASSERT_EQ(d->pageStart(10), caretAfter(KeyPageUp));
    ASSERT_EQ(down, caretAfter(KeyPageDown, false, true));
    ASSERT_EQ(down - d->pageStart(10), uint64_t(e->selectedText().size()));
    f.key('C', true);
    ASSERT_EQ(e->selectedText(), platform().clipboard);
    e->goToPage(0);
    ASSERT_EQ(uint64_t(0), caretAfter(KeyPageUp, true));
    e->goToPage(d->pageCount() - 1);
    ASSERT_EQ(d->pageStart(d->pageCount() - 1), caretAfter(KeyPageDown, true));
    // The database is down: what cannot be reached is not edited.
    f.library->databases.back()->failAfterWrites = 0;
    f.key(KeyHome, true);
    ASSERT_TRUE(v->statusText().find("store is down") == 0);
    f.library->databases.back()->failAfterWrites = -1;
    return true;
}

bool ContextView_MouseSelectsAndOpensTheMenu() {
    Fixture f;
    ContextView* v = f.open(f.write("a.txt", "the garden line\ngardn word\n" + lines(3000)));
    PageEditor* e = v->editor();
    Window* w = f.app.window();
    Rect g = e->globalRect();
    // Where a position is on the screen: clicked until the caret gets there.
    int left = g.x + (g.w - kScrollbarWidth) / 2 - 360, x = 0, y = 0;
    for (int py = g.y + 10; py < g.y + 90 && !y; ++py) { click(w, left, py); if (e->caret() == 16) y = py; }
    ASSERT_TRUE(y > 0);
    y += 4;
    for (int px = left; px < left + 300 && !x; ++px) { click(w, px, y); if (e->caret() == 18) x = px; }
    ASSERT_TRUE(x > 0);
    auto down = [&](MouseButton b, int clicks, bool shift = false) {
        Mods m;
        m.shift = shift;
        w->onMouseDown(b, x, y, m, clicks);
        w->onMouseUp(b, x, y, m);
    };
    down(MouseButton::Left, 2);
    ASSERT_EQ(std::string("gardn"), e->selectedText());
    down(MouseButton::Left, 3);
    ASSERT_EQ(std::string("gardn word"), e->selectedText());
    e->select(4, 4);
    down(MouseButton::Left, 1, true);
    ASSERT_EQ(std::string("garden line\nga"), e->selectedText());
    // Right click inside the selection keeps it, elsewhere it moves the caret. The menu works with the keyboard.
    down(MouseButton::Right, 1);
    ASSERT_TRUE(w->popup() != nullptr && e->selectedText() == "garden line\nga");
    w->paintNow();
    f.key(KeyEscape);
    ASSERT_TRUE(w->popup() == nullptr);
    e->select(0, 3);
    down(MouseButton::Right, 1);
    ASSERT_TRUE(e->caret() == 18 && e->selectedText().empty() && w->popup());
    f.key(KeyEnd);
    f.key(KeyReturn);  // the last item: Select All
    settle(20);
    ASSERT_EQ(v->document()->size(), e->selectionEnd() - e->selectionStart());
    auto items = e->menuAt(18);
    bool spelling = items.front().label != "Cut";
    if (spelling) for (auto& it : items) if (it.label == "Add to Dictionary") it.action();
    ASSERT_EQ(std::string("Cut"), e->menuAt(18).front().label);
    for (auto& it : e->menuAt(18)) if (it.label == "Copy") it.action();
    ASSERT_EQ(v->document()->size(), platform().clipboard.size());
    // Dragging beyond the lower edge scrolls and selects on.
    w->onMouseDown(MouseButton::Left, x, y, Mods(), 1);
    for (int i = 0; i < 40; ++i) w->onMouseMove(x, g.bottom() + 60, Mods(), true);
    w->paintNow();
    ASSERT_TRUE(e->selectionStart() == 18 && v->document()->pageAt(e->caret()) >= 1);
    for (int i = 0; i < 80; ++i) w->onMouseMove(x, g.y - 60, Mods(), true);
    w->onMouseUp(MouseButton::Left, x, g.y - 60, Mods());
    ASSERT_TRUE(e->selectionStart() < 16 && e->selectionEnd() == 18);
    return true;
}

bool ContextView_GraphKeysAndHover() {
    Fixture f;
    ContextView* v = f.open(f.write("a.txt", lines(3000)));
    PageDocument* d = v->document();
    GraphPanel* g = v->panel();
    Rect r = g->globalRect();
    Window* w = f.app.window();
    f.key('F', true);
    f.type("number 29");  // on few pages
    settle(300);
    w->paintNow();        // which are marked
    v->editor()->goToPage(5);
    g->setFocus();
    f.key(KeyDown);
    ASSERT_EQ(size_t(6), d->current());
    f.key(KeyUp);
    ASSERT_EQ(size_t(5), d->current());
    f.key(KeyPageDown);
    ASSERT_EQ(size_t(15), d->current());
    f.key(KeyEnd);
    ASSERT_EQ(d->pageCount() - 1, d->current());
    f.key(KeyDown);
    ASSERT_EQ(d->pageCount() - 1, d->current());
    f.key(KeyHome);
    ASSERT_TRUE(d->current() == 0 && g->hasFocus());
    auto p = g->previews().at(2).rect;
    w->onMouseMove(r.x + p.x + 5, r.y + p.y + 5, Mods(), false);
    w->paintNow();
    w->onMouseLeave();
    w->paintNow();
    f.key(KeyReturn);
    ASSERT_TRUE(v->editor()->hasFocus() && !d->dirty());
    g->setFocus();
    f.type("T");  // typing goes on in the page
    ASSERT_TRUE(v->editor()->hasFocus() && all(v).substr(0, 2) == "TC");
    ASSERT_TRUE(v->save(false));
    return true;
}

bool ContextView_LanguageChangeKeepsCaretAndFonts() {
    Fixture f;
    NullPlatform& np = platform();
    std::string path = (f.dir / "a.habad").string();
    CharStyle s;
    s.font = "A Font Nobody Has";
    s.size = 13;
    {
        auto lib = std::make_shared<MemoryDatabase>();
        PageDocument d(std::make_unique<MemoryStore>(lib));
        d.createEmpty();
        ASSERT_TRUE(d.replace(0, 0, RichText("styled", s)));
        d.save(path);
    }
    ContextView* v = f.open(path);
    ASSERT_TRUE(combos(v)[0]->items().back() == s.font && combos(v)[0]->current() == static_cast<int>(combos(v)[0]->items().size()) - 1);
    f.app.window()->paintNow();
    v->editor()->select(3, 3);
    int de = 0;
    for (size_t k = 0; k < languages().size(); ++k) if (std::string(languages()[k].code) == "de") de = static_cast<int>(k);
    np.script = {press("OK", [&](Window* w) { combos(w->root()).at(1)->setCurrent(de); })};
    ASSERT_TRUE(f.app.runMenuItem("File", "Settings...") && np.script.empty());
    settle(50);
    ASSERT_TRUE(currentLanguage() == "de" && button(f.app.context(), "Kopieren"));
    v = f.app.context();
    setLanguage("en");
    ASSERT_TRUE(v && v->document() && all(v) == "styled" && v->editor()->caret() == 3 && v->path() == path);
    ASSERT_EQ(s.font, v->document()->style(2, false).font);
    return true;
}

bool ContextView_FromTheMenus() {
    Fixture f;
    NullPlatform& np = platform();
    std::string a = f.write("a.txt", "the garden\n"), seen;
    auto menu = [&](const char* m, const char* item, std::vector<std::function<void()>> replies = {}) {
        np.script.assign(replies.begin(), replies.end());
        bool ran = f.app.runMenuItem(m, item);
        if (f.app.context()) f.app.context()->wait();
        bool used = np.script.empty();
        np.script.clear();
        return ran && used;
    };
    // What only the context editor can do says so elsewhere.
    for (const char* item : {"Replace...", "Go to Page...", "Next Misspelling"}) {
        ASSERT_TRUE(menu("Edit", item, {reply(seen, "OK")}));
        ASSERT_TRUE(seen.find("works in the context editor (View menu).") != std::string::npos);
    }
    ASSERT_TRUE(menu("File", "Open in Context Editor...", {press("Cancel")}) && !f.app.context());
    ASSERT_TRUE(menu("File", "Open in Context Editor...", {press("Open", field(1, a))}));
    ASSERT_TRUE(f.app.context() && f.app.context()->path() == a);
    ContextView* v = f.app.context();
    ASSERT_TRUE(menu("Edit", "Find..."));
    f.type("garden");
    ASSERT_TRUE(menu("Edit", "Find Next") && v->editor()->selectedText() == "garden");
    ASSERT_TRUE(menu("Edit", "Replace...") && button(v, "Replace All")->visible());
    ASSERT_TRUE(menu("Edit", "Next Misspelling"));
    ASSERT_TRUE(menu("Edit", "Go to Page...", {press("OK", field(0, "1"))}) && v->editor()->caret() == 0);
    f.type("x");
    ASSERT_TRUE(menu("Edit", "Undo") && all(v) == "the garden\n" && menu("Edit", "Redo") && all(v) == "xthe garden\n");
    ASSERT_TRUE(menu("File", "Save") && f.read("a.txt") == "xthe garden\n");
    // New: the document on screen decides what is proposed.
    auto kind = [](char digit) { return [digit] { Window::all().back()->onKey(digit, Mods()); Window::all().back()->onKey(KeyReturn, Mods()); }; };
    ASSERT_TRUE(menu("File", "New...", {[] { Window::all().back()->onKey(KeyReturn, Mods()); }}));
    ASSERT_TRUE(f.app.context() && v->path().empty());
    ASSERT_TRUE(menu("File", "New...", {kind('1')}) && !f.app.context() && f.app.currentFile().empty());
    ASSERT_TRUE(f.app.presentation()->rawText().find("<content_layer>") != std::string::npos);
    ASSERT_TRUE(menu("File", "New...", {kind('6')}) && f.app.context());
    // A folder where nothing can be written: the presentation is not saved, and the editor says why.
    f.app.runMenuItem("View", "Presentation Editor");
    fs::create_directories(f.dir / "locked");
    fs::permissions(f.dir / "locked", fs::perms::owner_read | fs::perms::owner_exec);
    for (const char* name : {"locked/p.habad", "locked/p.haba"}) {
        if (::geteuid() == 0) break;  // may write everywhere
        ASSERT_TRUE(menu("File", "Save As...", {press("Save", field(1, (f.dir / name).string())), reply(seen, "OK")}));
        ASSERT_TRUE(seen.find("Save Failed|") == 0 && f.app.currentFile().empty());
    }
    fs::permissions(f.dir / "locked", fs::perms::owner_all);
    ASSERT_TRUE(menu("External Models", "Configure Profiles...", {reply(seen, "OK")}) && seen.find("oauth_profiles.json") != std::string::npos);
    ASSERT_TRUE(menu("Tools", "Document Info", {reply(seen, "OK")}) && seen.find("Untitled.haba") != std::string::npos);
    // Git is not installed. (It is asked about the file of the presentation editor.)
    fs::create_directories(f.dir / ".git");
    ASSERT_TRUE(f.app.openPath(f.write("p.haba", "<content_layer>\nHello\n</content_layer>\n")) && !f.app.context());
    const char* path = std::getenv("PATH");
    std::string keep = path ? path : "";
    ::setenv("PATH", f.dir.c_str(), 1);
    bool status = menu("Tools", "Git Status", {reply(seen, "OK")}) && seen.find("Git command not found.") != std::string::npos;
    ::setenv("PATH", keep.c_str(), 1);
    ASSERT_TRUE(status);
    // Leaving with unsaved text: asks, and stays.
    f.app.runMenuItem("View", "Context Editor (Large Documents)");
    f.app.context()->editor()->setFocus();
    f.type("unsaved");
    ASSERT_TRUE(f.app.context()->document()->dirty());
    ASSERT_TRUE(menu("File", "Exit", {reply(seen, "Cancel")}) && f.app.window()->isOpen() && seen.find("Unsaved Changes|") == 0);
    return true;
}

// gui_editor --install-tissdb with a repository that cannot be reached.
bool ContextView_InstallFromTheCommandLineFails() {
    Fixture f;
    const char* names[] = {"QUANTA_HABA_TISSDB", "QUANTA_TISSU_DIR", "QUANTA_HABA_TISSDB_REPO", "PATH"};
    std::vector<std::optional<std::string>> keep;
    for (const char* n : names) { const char* v = std::getenv(n); keep.push_back(v ? std::optional<std::string>(v) : std::nullopt); }
    ::unsetenv("QUANTA_HABA_TISSDB");
    ::setenv("QUANTA_TISSU_DIR", (f.dir / "no checkout").c_str(), 1);
    ::setenv("QUANTA_HABA_TISSDB_REPO", "file:///nowhere", 1);
    ::setenv("PATH", f.dir.c_str(), 1);  // without git and make
    char prog[] = "gui_editor", arg[] = "--install-tissdb";
    char* argv[] = {prog, arg};
    int code = runEditor(2, argv);
    for (size_t i = 0; i < keep.size(); ++i) { if (keep[i]) ::setenv(names[i], keep[i]->c_str(), 1); else ::unsetenv(names[i]); }
    ASSERT_EQ(1, code);
    ASSERT_TRUE(!fs::exists(f.dir / "config" / "tissdb" / "bin"));
    return true;
}

struct Register {
    Register() {
        add_test_case("ContextView_OpensEditsAndSaves", ContextView_OpensEditsAndSaves);
        add_test_case("ContextView_CaretMovesAcrossPages", ContextView_CaretMovesAcrossPages);
        add_test_case("ContextView_WheelScrollsThroughPages", ContextView_WheelScrollsThroughPages);
        add_test_case("ContextView_GraphShowsNearPagesLarger", ContextView_GraphShowsNearPagesLarger);
        add_test_case("ContextView_SelectingAPreviewLoadsThatPageAndItsNeighbours", ContextView_SelectingAPreviewLoadsThatPageAndItsNeighbours);
        add_test_case("ContextView_PreviewsLoadPagesFromTissDb", ContextView_PreviewsLoadPagesFromTissDb);
        add_test_case("ContextView_FindAndReplace", ContextView_FindAndReplace);
        add_test_case("ContextView_SpellsOnlyNearPages", ContextView_SpellsOnlyNearPages);
        add_test_case("ContextView_LineEndingsAndLongLines", ContextView_LineEndingsAndLongLines);
        add_test_case("ContextView_RecoversAndKeepsTheDocumentOverLanguageChanges", ContextView_RecoversAndKeepsTheDocumentOverLanguageChanges);
        add_test_case("ContextView_ShowsWhyNothingOpened", ContextView_ShowsWhyNothingOpened);
        add_test_case("ContextView_AsksBeforeInstallingTissDb", ContextView_AsksBeforeInstallingTissDb);
        add_test_case("ContextView_InstallsTissDbFromAFolderAtStartUp", ContextView_InstallsTissDbFromAFolderAtStartUp);
        add_test_case("ContextView_BinaryDocuments", ContextView_BinaryDocuments);
        add_test_case("ContextView_FontsAndStyles", ContextView_FontsAndStyles);
        add_test_case("ContextView_LargeFontsLayOut", ContextView_LargeFontsLayOut);
        add_test_case("ContextView_OverwriteMode", ContextView_OverwriteMode);
        add_test_case("ContextView_SaysInAPopupThatAFileIsOpenElsewhere", ContextView_SaysInAPopupThatAFileIsOpenElsewhere);
        add_test_case("ContextView_PageScrollbar", ContextView_PageScrollbar);
        add_test_case("ContextView_AsksAboutUnsavedChanges", ContextView_AsksAboutUnsavedChanges);
        add_test_case("ContextView_NoticesChangesByOtherPrograms", ContextView_NoticesChangesByOtherPrograms);
        add_test_case("ContextView_SaysWhenTheStoreFails", ContextView_SaysWhenTheStoreFails);
        add_test_case("ContextView_KeepsRunningWhenTheStoreStops", ContextView_KeepsRunningWhenTheStoreStops);
        add_test_case("ContextView_FindsOneByOne", ContextView_FindsOneByOne);
        add_test_case("ContextView_PagesByNumberAndInfo", ContextView_PagesByNumberAndInfo);
        add_test_case("ContextView_KeysMoveAndDelete", ContextView_KeysMoveAndDelete);
        add_test_case("ContextView_MouseSelectsAndOpensTheMenu", ContextView_MouseSelectsAndOpensTheMenu);
        add_test_case("ContextView_GraphKeysAndHover", ContextView_GraphKeysAndHover);
        add_test_case("ContextView_LanguageChangeKeepsCaretAndFonts", ContextView_LanguageChangeKeepsCaretAndFonts);
        add_test_case("ContextView_FromTheMenus", ContextView_FromTheMenus);
        add_test_case("ContextView_InstallFromTheCommandLineFails", ContextView_InstallFromTheCommandLineFails);
        add_test_case("ContextView_DictionaryFavorites", ContextView_DictionaryFavorites);
    }
} reg;

}  // namespace
