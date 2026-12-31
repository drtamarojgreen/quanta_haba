// Tests for the editor's own widget toolkit (src/c/ui) and the native editor views
// (src/c/editor/native), run headlessly on the NullPlatform backend (no display needed).
#include "simple_test_framework.h"
#include "Help.h"
#include "I18n.h"
#include "NullPlatform.h"
#include "Session.h"
#include "Themes.h"
#include "Views.h"
#include "ConfigManager.h"
#include "EditorApp.h"
#include "fake_http.h"
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <unistd.h>
#include <chrono>
#include <thread>

using namespace haba;
using namespace haba::ui;
namespace fs = std::filesystem;

namespace {

NullPlatform& platform() {
    static NullPlatform* p = [] {
        auto* np = new NullPlatform();
        np->quitWhenIdle = true;  // a modal loop without scripted input ends instead of hanging
        Platform::install(std::unique_ptr<Platform>(np));
        setLocaleDirectory(std::string(HABA_SOURCE_ROOT) + "/src/p/locales");
        setLanguage("en");
        setCurrentTheme("greenhouse");
        return np;
    }();
    Application::instance().resume();
    return *p;
}

NullWindow* native(Window& w) { return static_cast<NullWindow*>(w.native()); }

void click(Window& w, int x, int y, int clicks = 1) {
    w.onMouseDown(MouseButton::Left, x, y, Mods(), clicks);
    w.onMouseUp(MouseButton::Left, x, y, Mods());
}

void type(Window& w, const std::string& text) {
    for (char c : text) {
        int k = c >= 'a' && c <= 'z' ? c - 32 : c;
        w.onKey(k, Mods());
        w.onText(std::string(1, c));
    }
}

Mods ctrl() { Mods m; m.ctrl = true; return m; }

struct FakeHost : Host {
    Window* w = nullptr;
    std::vector<std::string> logs;
    int stateChanges = 0;
    Window* mainWindow() override { return w; }
    void log(const std::string& m) override { logs.push_back(m); }
    void documentStateChanged() override { ++stateChanges; }
};

// ------------------------------------------------------------------ painter
bool Ui_PainterClipsAndFills() {
    platform();
    std::vector<uint32_t> fb(20 * 10, 0);
    Painter p(fb.data(), 20, 10);
    p.pushClip(Rect(5, 0, 5, 10));
    p.fill(Rect(0, 0, 20, 10), 0x112233);
    p.popClip();
    ASSERT_EQ(0u, fb[0]);
    ASSERT_EQ(0x112233u, fb[5]);
    ASSERT_EQ(0x112233u, fb[9 * 20 + 9]);
    ASSERT_EQ(0u, fb[10]);
    p.translate(2, 2);
    p.fill(Rect(0, 0, 1, 1), 0xabcdef);
    ASSERT_EQ(0xabcdefu, fb[2 * 20 + 2]);
    return true;
}

bool Ui_Utf8Helpers() {
    std::string s = "a\xC3\xA9\xE6\x97\xA5";  // a é 日
    ASSERT_EQ(static_cast<size_t>(1), nextChar(s, 0));
    ASSERT_EQ(static_cast<size_t>(3), nextChar(s, 1));
    ASSERT_EQ(static_cast<size_t>(6), nextChar(s, 3));
    ASSERT_EQ(static_cast<size_t>(3), prevChar(s, 6));
    size_t i = 3;
    ASSERT_EQ(0x65E5u, decodeUtf8(s, i));
    std::string out;
    appendUtf8(out, 0x65E5);
    ASSERT_TRUE(out == "\xE6\x97\xA5");
    ASSERT_TRUE(Painter::measure("\xE6\x97\xA5") > Painter::measure("a"));  // wide glyphs
    auto lines = Painter::wrap("one two three four", Painter::measure("one two"));
    ASSERT_TRUE(lines.size() >= 2);
    return true;
}

// ------------------------------------------------------------------ widgets & routing
bool Ui_ButtonClickAndPresent() {
    platform();
    Window w("test", 200, 100);
    int clicks = 0;
    auto* b = new Button(w.root(), "Go");
    b->setGeometry(10, 10, 80, 30);
    b->onClick = [&] { ++clicks; };
    w.show();
    w.paintNow();
    ASSERT_TRUE(native(w)->presents >= 1);
    ASSERT_EQ(themeColor("bg"), native(w)->pixel(150, 80));  // root paints the theme background
    click(w, 20, 20);
    ASSERT_EQ(1, clicks);
    click(w, 150, 80);  // outside
    ASSERT_EQ(1, clicks);
    b->setEnabled(false);
    click(w, 20, 20);
    ASSERT_EQ(1, clicks);
    return true;
}

bool Ui_LineEditTypingAndClipboard() {
    NullPlatform& np = platform();
    Window w("test", 300, 100);
    auto* e = new LineEdit(w.root());
    e->setGeometry(10, 10, 200, 26);
    int commits = 0;
    e->onCommit = [&] { ++commits; };
    int shortcutHits = 0;
    w.addShortcut('F', false, false, [&] { ++shortcutHits; });
    click(w, 20, 20);
    ASSERT_TRUE(e->hasFocus());
    type(w, "hello f");
    ASSERT_TRUE(e->text() == "hello f");
    ASSERT_EQ(0, shortcutHits);  // plain-key shortcuts never fire while typing
    w.onKey(KeyBackspace, Mods());
    w.onKey(KeyBackspace, Mods());
    ASSERT_TRUE(e->text() == "hello");
    w.onKey('A', ctrl());
    w.onKey('C', ctrl());
    ASSERT_TRUE(np.clipboard == "hello");
    w.onKey(KeyEnd, Mods());
    w.onKey('V', ctrl());
    ASSERT_TRUE(e->text() == "hellohello");
    w.onKey(KeyReturn, Mods());
    ASSERT_EQ(1, commits);
    // Without focus in a text field the shortcut works.
    w.setFocusWidget(nullptr);
    w.onKey('F', Mods());
    ASSERT_EQ(1, shortcutHits);
    return true;
}

bool Ui_TextEditEditingUndoFind() {
    platform();
    Window w("test", 400, 300);
    auto* t = new TextEdit(w.root());
    t->setGeometry(0, 0, 400, 300);
    t->setFocus();
    type(w, "  abc");
    w.onKey(KeyReturn, Mods());
    type(w, "def");
    ASSERT_TRUE(t->text() == "  abc\n  def");  // indentation kept
    ASSERT_TRUE(t->undo());
    ASSERT_TRUE(t->text() != "  abc\n  def");
    ASSERT_TRUE(t->redo());
    ASSERT_TRUE(t->text() == "  abc\n  def");
    ASSERT_TRUE(t->find("def"));
    ASSERT_TRUE(!t->find("zzz"));
    t->insertText("X");  // replaces the found selection
    ASSERT_TRUE(t->text() == "  abc\n  X");
    t->setText("a\nb\nc");
    ASSERT_TRUE(t->text() == "a\nb\nc");
    return true;
}

bool Ui_MenuBarPopupRunsAction() {
    platform();
    Window w("test", 400, 300);
    auto* bar = new MenuBar(w.root());
    bar->setGeometry(0, 0, 400, 24);
    int hits = 0;
    MenuItem it;
    it.label = "Do it";
    it.action = [&] { ++hits; };
    bar->setMenus({{"File", {it}}});
    click(w, 10, 10);  // opens the menu
    ASSERT_TRUE(w.popup() != nullptr);
    Rect g = w.popup()->geometry();
    click(w, g.x + 20, g.y + 10);
    ASSERT_EQ(1, hits);
    ASSERT_TRUE(w.popup() == nullptr);
    click(w, 10, 10);
    w.onKey(KeyEscape, Mods());
    ASSERT_TRUE(w.popup() == nullptr);
    return true;
}

bool Ui_MenuBarKeyboardAndTabNavigation() {
    platform();
    Window w("test", 500, 300);
    auto* bar = new MenuBar(w.root());
    bar->setGeometry(0, 0, 500, 24);
    auto* edit = new LineEdit(w.root());
    edit->setGeometry(10, 60, 200, 26);
    std::vector<std::string> ran;
    auto item = [&](const std::string& name, bool enabled = true) {
        MenuItem it;
        it.label = name;
        it.action = [&ran, name] { ran.push_back(name); };
        it.enabled = enabled;
        return it;
    };
    MenuItem sep;
    sep.separator = true;
    bar->setMenus({{"File", {item("New"), sep, item("Disabled", false), item("Exit")}},
                   {"Edit", {item("Undo"), item("Redo")}},
                   {"View", {item("Zoom")}}});
    Mods shift;
    shift.shift = true;
    Mods alt;
    alt.alt = true;

    edit->setFocus();
    // F10 opens the first menu from anywhere; Tab / Shift+Tab / arrows move between menus (wrapping).
    w.onKey(KeyF10, Mods());
    ASSERT_TRUE(w.popup() != nullptr);
    ASSERT_TRUE(bar->hasFocus());
    ASSERT_EQ(0, bar->openIndex);
    w.onKey(KeyTab, Mods());
    ASSERT_EQ(1, bar->openIndex);
    ASSERT_TRUE(w.popup() != nullptr);
    w.onKey(KeyTab, shift);
    ASSERT_EQ(0, bar->openIndex);
    w.onKey(KeyLeft, Mods());
    ASSERT_EQ(2, bar->openIndex);
    w.onKey(KeyRight, Mods());
    ASSERT_EQ(0, bar->openIndex);
    // ↓ skips the separator and the disabled item; Enter runs the item and restores the focus.
    w.onKey(KeyDown, Mods());
    w.onKey(KeyReturn, Mods());
    ASSERT_EQ(static_cast<size_t>(1), ran.size());
    ASSERT_TRUE(ran.back() == "Exit");
    ASSERT_TRUE(w.popup() == nullptr);
    ASSERT_TRUE(edit->hasFocus());
    ASSERT_EQ(-1, bar->openIndex);

    // Alt+<first letter>; Esc returns to the bar, Esc again back to the text field.
    w.onKey('E', alt);
    ASSERT_EQ(1, bar->openIndex);
    w.onKey(KeyEscape, Mods());
    ASSERT_TRUE(w.popup() == nullptr);
    ASSERT_TRUE(bar->hasFocus());
    w.onKey(KeyEscape, Mods());
    ASSERT_TRUE(edit->hasFocus());

    // Tab traversal reaches the bar; → picks a title, Enter opens it with the first item highlighted.
    w.setFocusWidget(nullptr);
    w.onKey(KeyTab, Mods());
    ASSERT_TRUE(bar->hasFocus());
    w.onKey(KeyRight, Mods());
    ASSERT_EQ(1, bar->hotIndex());
    w.onKey(KeyReturn, Mods());
    ASSERT_EQ(1, bar->openIndex);
    w.onKey(' ', Mods());
    ASSERT_TRUE(ran.back() == "Undo");
    // Tab leaves the bar for the next control.
    w.setFocusWidget(bar);
    w.onKey(KeyTab, Mods());
    ASSERT_TRUE(edit->hasFocus());

    // Using the menu with the mouse does not steal the keyboard focus.
    click(w, 10, 10);
    ASSERT_TRUE(w.popup() != nullptr);
    ASSERT_TRUE(edit->hasFocus());
    w.onKey(KeyEscape, Mods());
    ASSERT_TRUE(edit->hasFocus());
    return true;
}

bool Ui_ListBoxMultiSelectAndContextMenu() {
    platform();
    Window w("test", 300, 300);
    auto* lb = new ListBox(w.root());
    lb->setGeometry(0, 0, 300, 300);
    lb->multiSelect = true;
    lb->setItems({"a", "b", "c", "d"});
    std::vector<int> last;
    int menuRow = -2;
    lb->onSelectionChanged = [&](const std::vector<int>& rows, int) { last = rows; };
    lb->onContextMenu = [&](int row, int, int) { menuRow = row; };
    int rh = lb->rowHeight();
    auto rowY = [&](int r) { return 2 + r * rh + rh / 2; };
    Mods ctrl, shift;
    ctrl.ctrl = true;
    shift.shift = true;
    click(w, 20, rowY(0));
    ASSERT_EQ(size_t(1), last.size());
    w.onMouseDown(MouseButton::Left, 20, rowY(2), ctrl, 1);
    w.onMouseUp(MouseButton::Left, 20, rowY(2), ctrl);
    ASSERT_EQ(size_t(2), last.size());  // rows 0 and 2
    w.onMouseDown(MouseButton::Left, 20, rowY(3), shift, 1);
    w.onMouseUp(MouseButton::Left, 20, rowY(3), shift);
    ASSERT_TRUE(last == std::vector<int>({2, 3}));  // range from the anchor
    // Right click on a selected row keeps the selection; on another row it selects just that row.
    w.onMouseDown(MouseButton::Right, 20, rowY(3), Mods(), 1);
    w.onMouseUp(MouseButton::Right, 20, rowY(3), Mods());
    ASSERT_EQ(3, menuRow);
    ASSERT_TRUE(lb->selectedRows() == std::vector<int>({2, 3}));
    w.onMouseDown(MouseButton::Right, 20, rowY(1), Mods(), 1);
    w.onMouseUp(MouseButton::Right, 20, rowY(1), Mods());
    ASSERT_EQ(1, menuRow);
    ASSERT_TRUE(lb->selectedRows() == std::vector<int>({1}));
    return true;
}

bool Ui_Editor3DRightClickMenuAndSelectAll() {
    platform();
    Window w("3d", 1200, 800);
    FakeHost host;
    host.w = &w;
    std::unique_ptr<Session> s(Session::createNew(HG_DOC_3D));
    auto* v = new Editor3DView(w.root(), std::move(s), host);
    v->setGeometry(0, 0, 1200, 800);
    w.show();
    w.paintNow();
    Canvas* vp = nullptr;
    for (Widget* ch : v->children())
        if (auto* cv = dynamic_cast<Canvas*>(ch)) if (cv->focusable) vp = cv;
    ASSERT_TRUE(vp != nullptr);
    Rect g = vp->globalRect();
    int cx = g.x + g.w / 2, cy = g.y + g.h / 2;
    // Right click on the sphere: it becomes selected and the item menu opens.
    w.onMouseDown(MouseButton::Right, cx, cy, Mods(), 1);
    w.onMouseUp(MouseButton::Right, cx, cy, Mods());
    ASSERT_TRUE(w.popup() != nullptr);
    ASSERT_TRUE(v->controller().selected != 0);
    w.paintNow();
    w.onKey(KeyEscape, Mods());
    ASSERT_TRUE(w.popup() == nullptr);
    // Right click on empty space: the scene menu (Add Object ...).
    w.onMouseDown(MouseButton::Right, g.x + 5, g.y + 5, Mods(), 1);
    w.onMouseUp(MouseButton::Right, g.x + 5, g.y + 5, Mods());
    ASSERT_TRUE(w.popup() != nullptr);
    w.onKey(KeyEscape, Mods());
    // Hovering shows the grid location (top-right readout) without re-rendering the scene.
    w.onMouseMove(cx, g.y + g.h - 20, Mods(), false);
    ASSERT_EQ(std::string("X "), v->controller().locationText().substr(0, 2));
    // Ctrl+A in the viewport selects every object.
    v->controller().addPrimitive(HG_PRIM_CUBE);
    w.setFocusWidget(vp);
    w.onKey('A', ctrl());
    ASSERT_EQ(size_t(2), v->controller().selection().size());
    w.paintNow();
    return true;
}

bool Ui_ModalDialogsWithScriptedInput() {
    NullPlatform& np = platform();
    Window owner("owner", 400, 300);
    owner.show();
    // message(): Enter chooses the default (first) button; the owner is blocked meanwhile.
    bool ownerBlocked = false, dialogOnTop = false;
    np.script.push_back([&] {
        Window* top = Window::all().back();
        dialogOnTop = top != &owner;
        ownerBlocked = owner.blocked();
        top->onKey(KeyReturn, Mods());
    });
    ASSERT_TRUE(message(&owner, "Title", "Body", Buttons::YesNo) == Answer::Yes);
    ASSERT_TRUE(dialogOnTop && ownerBlocked);
    ASSERT_TRUE(!owner.blocked());
    // Escape cancels.
    np.script.push_back([] { Window::all().back()->onKey(KeyEscape, Mods()); });
    ASSERT_TRUE(message(&owner, "Title", "Body", Buttons::YesNoCancel) == Answer::Cancel);
    // promptText(): type and press Enter.
    np.script.push_back([] {
        Window* top = Window::all().back();
        top->onKey('A', ctrl());
        top->onText("renamed");
        top->onKey(KeyReturn, Mods());
    });
    auto r = promptText(&owner, "Rename", "Object name:", "old");
    ASSERT_TRUE(r && *r == "renamed");
    // New Document: key '4' picks 2D Animation, Enter creates it.
    np.script.push_back([] {
        Window* top = Window::all().back();
        top->onKey('4', Mods());
        top->onKey(KeyReturn, Mods());
    });
    auto kind = askNewDocumentKind(&owner, "presentation");
    ASSERT_TRUE(kind && *kind == "anim2d");
    return true;
}

// ------------------------------------------------------------------ editor views
bool Ui_Editor3DViewWorkflow() {
    platform();
    Window w("3d", 1200, 800);
    FakeHost host;
    host.w = &w;
    std::unique_ptr<Session> s(Session::createNew(HG_DOC_ANIM3D));
    ASSERT_TRUE(s != nullptr);
    auto* v = new Editor3DView(w.root(), std::move(s), host);
    v->setGeometry(0, 0, 1200, 800);
    w.show();
    w.paintNow();  // renders the viewport through the engine
    Viewport3D& c = v->controller();
    ASSERT_TRUE(!c.nodeIds().empty());
    int before = static_cast<int>(c.nodeIds().size());
    c.select(c.nodeIds().front());
    // Viewport keys: Ctrl+D duplicates, Tab switches to sculpt mode.
    Rect vr;
    for (Widget* ch : v->children())
        if (dynamic_cast<Canvas*>(ch)) vr = ch->globalRect();
    ASSERT_TRUE(vr.w > 100 && vr.h > 100);
    click(w, vr.x + vr.w / 2, vr.y + vr.h / 2);
    w.onKey('D', ctrl());
    ASSERT_EQ(before + 1, static_cast<int>(c.nodeIds().size()));
    w.onKey(KeyTab, Mods());
    ASSERT_TRUE(c.mode == Viewport3D::Mode::Sculpt);
    w.onKey(KeyTab, Mods());
    ASSERT_TRUE(c.mode == Viewport3D::Mode::Object);
    v->undo();
    ASSERT_EQ(before, static_cast<int>(c.nodeIds().size()));
    w.paintNow();
    ASSERT_TRUE(host.stateChanges > 0);
    return true;
}

bool Ui_Editor2DViewDrawRectangle() {
    platform();
    Window w("2d", 1200, 800);
    FakeHost host;
    host.w = &w;
    std::unique_ptr<Session> s(Session::createNew(HG_DOC_2D));
    ASSERT_TRUE(s != nullptr);
    auto* v = new Editor2DView(w.root(), std::move(s), host);
    v->setGeometry(0, 0, 1200, 800);
    w.show();
    w.paintNow();
    Canvas2DEditor& c = v->controller();
    c.setTool(Canvas2DEditor::Tool::Rectangle);
    Rect vr;
    for (Widget* ch : v->children())
        if (dynamic_cast<Canvas*>(ch)) vr = ch->globalRect();
    int x0 = vr.x + vr.w / 2 - 60, y0 = vr.y + vr.h / 2 - 40;
    w.onMouseDown(MouseButton::Left, x0, y0, Mods(), 1);
    w.onMouseMove(x0 + 60, y0 + 40, Mods(), true);
    w.onMouseMove(x0 + 120, y0 + 80, Mods(), true);
    w.onMouseUp(MouseButton::Left, x0 + 120, y0 + 80, Mods());
    ASSERT_TRUE(c.selected != 0);
    ASSERT_TRUE(v->session().dirty);
    w.paintNow();
    w.onKey(KeyDelete, Mods());
    ASSERT_EQ(0, c.selected);
    return true;
}

bool Ui_PresentationViewPreviewAndScript() {
    platform();
    Window w("p", 1200, 800);
    FakeHost host;
    host.w = &w;
    auto* p = new PresentationView(w.root(), host);
    p->setGeometry(0, 0, 1200, 800);
    p->setRawText(
        "<content_layer>\nHello\n</content_layer>\n<presentation_layer>\n    <containers>\n        h1\n    </containers>\n"
        "    <styles>\n        color: '#357438'; font-size: '26px'\n    </styles>\n</presentation_layer>\n"
        "<script_layer>\nfunction go() {}\n// TODO: wire up\n</script_layer>\n");
    ASSERT_TRUE(p->scriptText().find("function go") != std::string::npos);
    p->log("hello console");
    ASSERT_TRUE(p->consoleText().find("hello console") != std::string::npos);
    ASSERT_TRUE(p->find("Hello"));
    w.show();
    w.paintNow();
    return true;
}

bool Ui_SettingsDialogAppliesTheme() {
    NullPlatform& np = platform();
    Window owner("owner", 400, 300);
    std::string gotTheme, gotLang;
    np.script.push_back([] {
        Window* top = Window::all().back();
        top->onKey(KeyDown, Mods());  // theme: dark -> high contrast
        top->onKey(KeyTab, Mods());   // to the language list
        top->onKey(KeyDown, Mods());  // fr -> next language
        top->onKey(KeyReturn, Mods());  // OK (the default button)
    });
    showSettingsDialog(&owner, "dark", "fr", [&](const std::string& t, const std::string& l) { gotTheme = t; gotLang = l; });
    ASSERT_TRUE(gotTheme == "high_contrast");
    ASSERT_TRUE(!gotLang.empty() && gotLang != "fr");
    return true;
}

bool Ui_PainterWrapBreaksLongAndCjkText() {
    platform();
    FontSpec f = uiFont();
    std::string ja = "\xE3\x83\x95\xE3\x83\xAC\xE3\x83\xBC\xE3\x83\xA0";  // フレーム
    std::string para;
    for (int i = 0; i < 20; ++i) para += ja;
    int width = Painter::measure(ja, f) * 3;
    auto lines = Painter::wrap("x " + para, width, f);
    ASSERT_TRUE(lines.size() >= 7);
    std::string joined;
    for (const auto& l : lines) {
        ASSERT_TRUE(Painter::measure(l, f) <= width);
        joined += l;
    }
    ASSERT_EQ("x " + para, joined);  // nothing lost; only breaks between whole characters
    ASSERT_EQ(std::string("x"), lines[0].substr(0, 1));  // CJK fills the line after "x"
    auto words = Painter::wrap("alpha beta gamma", Painter::measure("alpha beta", f), f);
    ASSERT_EQ(size_t(2), words.size());
    ASSERT_EQ(std::string("alpha beta"), words[0]);
    return true;
}

bool Ui_HelpWindowTopicsSearchAndReuse() {
    NullPlatform& np = platform();
    setHelpDirectory(std::string(HABA_SOURCE_ROOT) + "/src/p/help");
    Window owner("owner", 800, 600);
    owner.show();
    size_t before = Window::all().size();
    showHelp(&owner, helpShortcutsTopic());
    HelpState s = helpState();
    ASSERT_TRUE(s.open);
    ASSERT_EQ(std::string("shortcuts"), s.topic);
    ASSERT_EQ(helpTopics().size(), s.titles.size());
    ASSERT_TRUE(s.text.rfind("Keyboard shortcuts", 0) == 0);  // title first, "## " markers removed
    ASSERT_TRUE(s.text.find("## ") == std::string::npos);
    ASSERT_TRUE(s.text.find("F1") != std::string::npos);

    setHelpQuery("sculpt brush");
    s = helpState();
    ASSERT_TRUE(!s.titles.empty() && s.titles.size() < helpTopics().size());
    ASSERT_EQ(std::string("shortcuts"), s.topic);  // still listed, so kept
    setHelpQuery("no-such-words-anywhere");
    s = helpState();
    ASSERT_TRUE(s.titles.empty());
    ASSERT_EQ(std::string("No matching topics"), s.text);

    showHelp(&owner, helpGraphicsTopic());  // reuses the window and clears the search
    s = helpState();
    ASSERT_EQ(before + 1, Window::all().size());
    ASSERT_EQ(std::string("modeling"), s.topic);
    ASSERT_EQ(helpTopics().size(), s.titles.size());
    showHelp(&owner);  // F1 again: keeps the topic
    ASSERT_EQ(std::string("modeling"), helpState().topic);

    setLanguage("de");  // reopened after a language change: translated topics
    showHelp(&owner);
    s = helpState();
    ASSERT_EQ(helpTopics("de")[findHelpTopic(helpTopics("de"), "modeling")].title, s.text.substr(0, s.text.find('\n')));
    setLanguage("en");

    Window* help = Window::all().back();
    help->onKey(KeyEscape, Mods());  // Escape closes it
    ASSERT_TRUE(!helpState().open);
    np.script.push_back([] {});       // one event, so the idle headless loop does not quit first
    Application::instance().step(0);  // frees the closed window
    ASSERT_EQ(before, Window::all().size());
    return true;
}

// ------------------------------------------------------------------ driving dialogs
template <class W>
void collectWidgets(Widget* w, std::vector<W*>& out) {
    if (auto* t = dynamic_cast<W*>(w)) out.push_back(t);
    for (Widget* c : w->children()) collectWidgets(c, out);
}
template <class W>
std::vector<W*> widgetsOf(Window* w) {
    std::vector<W*> out;
    collectWidgets(w->root(), out);
    return out;
}
Window* topWindow() { return Window::all().back(); }
std::string labelTexts(Window* w) {
    std::string out;
    for (Label* l : widgetsOf<Label>(w)) out += l->text() + "\n";
    return out;
}
// Clicks the button with this (translated) text; false if there is none.
bool pressButton(Window* w, const std::string& text) {
    for (Button* b : widgetsOf<Button>(w))
        if (b->text() == text && b->onClick) {
            auto fn = b->onClick;
            fn();
            return true;
        }
    return false;
}
// A scripted reply to the next modal dialog: records its labels, then presses `button`.
std::function<void()> answer(std::vector<std::string>& seen, const std::string& englishButton) {
    return [&seen, englishButton] {
        Window* t = topWindow();
        seen.push_back(t->title() + ": " + labelTexts(t));
        pressButton(t, tr(englishButton));
    };
}
// Types into the n-th single-line field of the next dialog, then presses `button`.
std::function<void()> fill(size_t field, const std::string& text, const std::string& englishButton) {
    return [field, text, englishButton] {
        Window* t = topWindow();
        auto edits = widgetsOf<LineEdit>(t);
        if (field < edits.size()) edits[field]->setText(text);
        pressButton(t, tr(englishButton));
    };
}

// Runs `action` with scripted replies for the dialogs it opens; every reply must be consumed.
bool withDialogs(std::vector<std::function<void()>> replies, const std::function<void()>& action) {
    NullPlatform& np = platform();
    np.script.clear();
    for (auto& r : replies) np.script.push_back(std::move(r));
    action();
    bool consumed = np.script.empty();
    np.script.clear();
    Application::instance().resume();
    return consumed;
}

void runPosted() {  // runs callbacks posted with Application::post (deferred settings, window cleanup)
    NullPlatform& np = platform();
    np.script.push_back([] {});
    Application::instance().step(0);
    Application::instance().resume();
}

struct ScratchDir {  // a temporary working and configuration directory
    fs::path dir, cwd = fs::current_path();
    explicit ScratchDir(const std::string& name) : dir(fs::temp_directory_path() / ("haba_ui_" + name)) {
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir / "cfg");
        fs::current_path(dir);  // ConfigManager keeps profiles in ./haba
        setenv("QUANTA_HABA_CONFIG_DIR", (dir / "cfg").c_str(), 1);
    }
    ~ScratchDir() {
        fs::current_path(cwd);
        unsetenv("QUANTA_HABA_CONFIG_DIR");
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};

std::string readAll(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// ------------------------------------------------------------------ the main window (EditorApp)
bool Ui_EditorAppMenusDocumentsAndFiles() {
    platform();
    ScratchDir scratch("editor_app");
    std::vector<std::string> seen;
    {
        EditorApp app;
        app.create();
        app.window()->show();
        auto titles = app.menuTitles();
        ASSERT_EQ(size_t(8), titles.size());
        ASSERT_EQ(std::string("File"), titles[0]);
        ASSERT_EQ(std::string("Help"), titles.back());
        auto help = app.menuItems("Help");
        ASSERT_TRUE(std::find(help.begin(), help.end(), "Help Contents...") != help.end());
        ASSERT_TRUE(!app.runMenuItem("File", "No Such Item"));
        ASSERT_TRUE(!app.runMenuItem("No Such Menu", "Save"));
        ASSERT_TRUE(!app.runMenuItem("External Models", "No profiles configured"));  // disabled placeholder
        ASSERT_TRUE(app.window()->title().find("Untitled.haba") != std::string::npos);

        // Graphics commands on a presentation explain what they need.
        ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.runMenuItem("File", "Import OBJ..."); }));
        ASSERT_TRUE(seen.back().find("works on 2D/3D documents") != std::string::npos);
        ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.runMenuItem("File", "Render Image..."); }));
        ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.runMenuItem("Export", "Export OBJ..."); }));

        // File > New... > 3D Model (key 3, then Enter on the dialog).
        ASSERT_TRUE(withDialogs({[] { topWindow()->onKey('3', Mods()); topWindow()->onKey(KeyReturn, Mods()); }},
                                [&] { app.runMenuItem("File", "New..."); }));
        ASSERT_TRUE(app.graphicsActive());
        ASSERT_TRUE(app.session() && app.session()->is3D());
        ASSERT_TRUE(app.window()->title().find("[3D]") != std::string::npos);

        // Save As... through the file dialog, then Save (Ctrl+S) without one.
        fs::path scene = scratch.dir / "scene.habab";
        ASSERT_TRUE(withDialogs({fill(1, scene.string(), "Save")}, [&] { app.runMenuItem("File", "Save As..."); }));
        ASSERT_TRUE(fs::exists(scene));
        ASSERT_EQ(scene.string(), app.session()->path);
        app.session()->dirty = true;
        Mods ctrlOnly;
        ctrlOnly.ctrl = true;
        app.window()->onKey('S', ctrlOnly);
        ASSERT_TRUE(!app.session()->dirty);

        // Not animated: Render Animation asks first; "No" renders nothing.
        ASSERT_TRUE(withDialogs({answer(seen, "No")}, [&] { app.runMenuItem("File", "Render Animation..."); }));
        ASSERT_TRUE(seen.back().find("not animated") != std::string::npos);
        ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.runMenuItem("Tools", "Document Info"); }));
        ASSERT_TRUE(seen.back().find("engine:") != std::string::npos);
        app.runMenuItem("Edit", "Undo");
        app.runMenuItem("Edit", "Redo");

        // Workspaces.
        ASSERT_TRUE(app.runMenuItem("View", "Presentation Editor"));
        ASSERT_TRUE(!app.graphicsActive());
        ASSERT_TRUE(app.runMenuItem("View", "Graphics Editor (2D / 3D)"));
        ASSERT_TRUE(app.graphicsActive());

        // Presentation: open, find, macros, undo/redo, save, export, info.
        fs::path doc = scratch.dir / "talk.haba";
        std::ofstream(doc) << "<content_layer>\nHello world\nTODO: intro\n</content_layer>\n<presentation_layer>\n<containers>\nh1\n"
                              "</containers>\n<styles>\ncolor: 'red'\n</styles>\n</presentation_layer>\n<script_layer>\nconsole.log(1);\n"
                              "</script_layer>\n";
        ASSERT_TRUE(withDialogs({fill(1, doc.string(), "Open")}, [&] { app.runMenuItem("File", "Open..."); }));
        ASSERT_TRUE(!app.graphicsActive());
        ASSERT_EQ(doc.string(), app.currentFile());
        ASSERT_TRUE(app.presentation()->rawText().find("Hello world") != std::string::npos);
        ASSERT_TRUE(withDialogs({fill(0, "Hello", "OK")}, [&] { app.runMenuItem("Edit", "Find..."); }));
        ASSERT_TRUE(withDialogs({fill(0, "absent text", "OK"), answer(seen, "OK")}, [&] { app.runMenuItem("Edit", "Find..."); }));
        ASSERT_TRUE(seen.back().find("Text not found.") != std::string::npos);
        ASSERT_TRUE(withDialogs({[] { pressButton(topWindow(), tr("Cancel")); }}, [&] { app.runMenuItem("Edit", "Find..."); }));
        app.runMenuItem("Edit", "Record Macro");
        ASSERT_TRUE(app.presentation()->recording);
        app.presentation()->macro = "!";
        app.runMenuItem("Edit", "Record Macro");
        ASSERT_TRUE(!app.presentation()->recording);
        app.runMenuItem("Edit", "Play Macro");
        ASSERT_TRUE(app.presentation()->rawText().find('!') != std::string::npos);
        app.runMenuItem("Edit", "Undo");
        app.runMenuItem("Edit", "Redo");
        ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.runMenuItem("Tools", "Document Info"); }));
        ASSERT_TRUE(seen.back().find("Styled containers: 1") != std::string::npos);

        fs::path copy = scratch.dir / "copy";
        ASSERT_TRUE(withDialogs({fill(1, copy.string(), "Save")}, [&] { app.runMenuItem("File", "Save As..."); }));
        // The extension is added; the macro replaced the "Hello" that Find had selected.
        ASSERT_TRUE(readAll(scratch.dir / "copy.haba").find("! world") != std::string::npos);
        ASSERT_EQ((scratch.dir / "copy.haba").string(), app.currentFile());
        // Saving over an existing file asks first.
        ASSERT_TRUE(withDialogs({fill(1, (scratch.dir / "copy.haba").string(), "Save"), answer(seen, "Yes")},
                                [&] { app.runMenuItem("File", "Save As..."); }));
        ASSERT_TRUE(seen.back().find("already exists") != std::string::npos);
        app.window()->onKey('S', ctrlOnly);  // Save: no dialog now
        fs::path html = scratch.dir / "talk.html";
        ASSERT_TRUE(withDialogs({fill(1, html.string(), "Save"), answer(seen, "OK")}, [&] { app.runMenuItem("Export", "Export to HTML"); }));
        ASSERT_TRUE(readAll(html).find("world") != std::string::npos);
        ASSERT_TRUE(seen.back().find("exported successfully") != std::string::npos);
        ASSERT_TRUE(withDialogs({[] { pressButton(topWindow(), tr("Cancel")); }}, [&] { app.runMenuItem("Export", "Export to HTML"); }));

        // Opening problems are reported.
        ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.openPath((scratch.dir / "missing.haba").string()); }));
        ASSERT_TRUE(seen.back().find("Could not load file") != std::string::npos);
        std::ofstream(scratch.dir / "broken.habab") << "not a habab file";
        ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.openPath((scratch.dir / "broken.habab").string()); }));
        ASSERT_TRUE(seen.back().find("Could not open broken.habab") != std::string::npos);
        ASSERT_TRUE(app.openPath(scene.string()));  // the 3D scene again
        ASSERT_TRUE(app.graphicsActive());

        // Help, About and the profile note.
        app.runMenuItem("Help", "Keyboard Shortcuts");
        ASSERT_EQ(std::string("shortcuts"), helpState().topic);
        app.runMenuItem("Help", "Graphics Guide");
        ASSERT_EQ(std::string("modeling"), helpState().topic);
        app.window()->onKey(KeyF1, Mods());
        ASSERT_TRUE(helpState().open);
        ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.runMenuItem("Help", "About"); }));
        ASSERT_TRUE(seen.back().find("threads") != std::string::npos);
        ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.runMenuItem("External Models", "Configure Profiles..."); }));
        ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.runMenuItem("LLM Assistant", "Run Model Demo"); }));
        ASSERT_TRUE(seen.back().find("select an active profile") != std::string::npos);

        // Exit with a saved document closes without asking.
        ASSERT_TRUE(app.runMenuItem("File", "Exit"));
        ASSERT_TRUE(Application::instance().quitting());
        Application::instance().resume();
        app.shutdown();
    }
    runPosted();
    return true;
}

bool Ui_EditorAppSettingsRetranslateKeepsDocuments() {
    platform();
    ScratchDir scratch("editor_settings");
    EditorApp app;
    app.create();
    app.window()->show();
    ASSERT_TRUE(withDialogs({[] { topWindow()->onKey('4', Mods()); topWindow()->onKey(KeyReturn, Mods()); }},
                            [&] { app.runMenuItem("View", "Graphics Editor (2D / 3D)"); }));  // no document yet: asks
    ASSERT_TRUE(app.session() && app.session()->animated());
    app.session()->dirty = true;
    app.presentation()->setRawText("<content_layer>\nkept text\n</content_layer>\n");

    // Settings: dark theme, French; applied after the dialog closes.
    int fr = 0;
    for (size_t i = 0; i < languages().size(); ++i) if (std::string(languages()[i].code) == "fr") fr = static_cast<int>(i);
    auto choose = [fr](int theme) {
        return [fr, theme] {
            Window* t = topWindow();
            auto combos = widgetsOf<ComboBox>(t);
            combos[0]->setCurrent(theme);
            combos[1]->setCurrent(fr);
            pressButton(t, tr("OK"));
        };
    };
    int dark = 0;
    for (size_t i = 0; i < themes().size(); ++i) if (std::string(themes()[i].key) == "dark") dark = static_cast<int>(i);
    ASSERT_TRUE(withDialogs({choose(dark)}, [&] { app.runMenuItem("File", "Settings..."); }));
    runPosted();
    ASSERT_EQ(std::string("fr"), currentLanguage());
    ASSERT_EQ(std::string("dark"), std::string(currentTheme()));
    ASSERT_EQ(tr("File"), app.menuTitles()[0]);
    ASSERT_TRUE(tr("File") != "File");
    ASSERT_TRUE(app.presentation()->rawText().find("kept text") != std::string::npos);  // documents survive
    ASSERT_TRUE(app.session() && app.session()->dirty && app.graphicsActive());
    ASSERT_TRUE(readAll(scratch.dir / "cfg" / "settings.json").find("\"fr\"") != std::string::npos);

    // Theme only (same language): the views are restyled, not rebuilt.
    int classic = 0;
    for (size_t i = 0; i < themes().size(); ++i) if (std::string(themes()[i].key) == "classic") classic = static_cast<int>(i);
    ASSERT_TRUE(withDialogs({choose(classic)}, [&] { app.runMenuItem("Tools", "Settings..."); }));
    runPosted();
    ASSERT_EQ(std::string("classic"), std::string(currentTheme()));

    // Back to English via Ctrl+, (the shortcut).
    int en = 0;
    ASSERT_TRUE(withDialogs({[en] {
                                Window* t = topWindow();
                                auto combos = widgetsOf<ComboBox>(t);
                                combos[1]->setCurrent(en);
                                pressButton(t, tr("OK"));
                            }},
                            [&] { Mods m; m.ctrl = true; app.window()->onKey(',', m); }));
    runPosted();
    ASSERT_EQ(std::string("en"), currentLanguage());

    // Exit with unsaved changes asks; Cancel keeps the editor open.
    std::vector<std::string> seen;
    ASSERT_TRUE(withDialogs({answer(seen, "Cancel")}, [&] { app.runMenuItem("File", "Exit"); }));
    ASSERT_TRUE(!Application::instance().quitting());
    app.session()->dirty = false;
    app.shutdown();
    setCurrentTheme("greenhouse");
    runPosted();
    return true;
}

bool Ui_EditorAppGitCommands() {
    platform();
    ScratchDir scratch("editor_git");
    setenv("GIT_AUTHOR_NAME", "Haba Test", 1);
    setenv("GIT_AUTHOR_EMAIL", "test@example.invalid", 1);
    setenv("GIT_COMMITTER_NAME", "Haba Test", 1);
    setenv("GIT_COMMITTER_EMAIL", "test@example.invalid", 1);
    setenv("GIT_CONFIG_NOSYSTEM", "1", 1);
    std::vector<std::string> seen;
    EditorApp app;
    app.create();
    app.window()->show();
    // No file yet, then a file outside any repository.
    ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.runMenuItem("Tools", "Git Status"); }));
    ASSERT_TRUE(seen.back().find("No file opened") != std::string::npos);
    fs::path outside = scratch.dir / "outside.haba";
    std::ofstream(outside) << "<content_layer>\nx\n</content_layer>\n";
    ASSERT_TRUE(app.openPath(outside.string()));
    bool insideSomeRepo = false;
    for (fs::path d = scratch.dir; !d.empty() && d != d.parent_path(); d = d.parent_path()) insideSomeRepo |= fs::exists(d / ".git");
    if (!insideSomeRepo) {
        ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.runMenuItem("Tools", "Git Log"); }));
        ASSERT_TRUE(seen.back().find("not in a git repository") != std::string::npos);
    }

    fs::path repo = scratch.dir / "repo";
    fs::create_directories(repo);
    std::string init = "git init -q '" + repo.string() + "'";
    if (std::system(init.c_str()) != 0) return true;  // no git: nothing more to test
    fs::path doc = repo / "doc.haba";
    std::ofstream(doc) << "<content_layer>\nversioned\n</content_layer>\n";
    ASSERT_TRUE(app.openPath(doc.string()));
    std::string shown;
    auto readText = [&shown] {
        Window* t = topWindow();
        for (TextEdit* e : widgetsOf<TextEdit>(t)) shown = e->text();
        pressButton(t, tr("Close"));
    };
    ASSERT_TRUE(withDialogs({readText}, [&] { app.runMenuItem("Tools", "Git Status"); }));
    ASSERT_TRUE(shown.find("?? doc.haba") != std::string::npos);
    ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.runMenuItem("Tools", "Git Stage Current File"); }));
    ASSERT_TRUE(seen.back().find("staged successfully") != std::string::npos);
    ASSERT_TRUE(withDialogs({fill(0, "", "OK"), answer(seen, "OK")}, [&] { app.runMenuItem("Tools", "Git Commit..."); }));
    ASSERT_TRUE(seen.back().find("cannot be empty") != std::string::npos);
    ASSERT_TRUE(withDialogs({fill(0, "Add doc", "OK"), answer(seen, "OK")}, [&] { app.runMenuItem("Tools", "Git Commit..."); }));
    ASSERT_TRUE(seen.back().find("committed successfully") != std::string::npos);
    ASSERT_TRUE(withDialogs({readText}, [&] { app.runMenuItem("Tools", "Git Log"); }));
    ASSERT_TRUE(shown.find("Add doc") != std::string::npos);
    ASSERT_TRUE(withDialogs({readText}, [&] { app.runMenuItem("Tools", "Git Status"); }));
    ASSERT_TRUE(shown.find("Working tree clean.") != std::string::npos);
    // Nothing to commit: git's own message is shown.
    ASSERT_TRUE(withDialogs({fill(0, "Again", "OK"), answer(seen, "OK")}, [&] { app.runMenuItem("Tools", "Git Commit..."); }));
    ASSERT_TRUE(seen.back().find("nothing") != std::string::npos);
    app.shutdown();
    runPosted();
    return true;
}

bool Ui_EditorAppLlmAssistantWithFakeProvider() {
    platform();
    ScratchDir scratch("editor_llm");
    fakehttp::FakeServer idp([](const fakehttp::Request& r) {
        if (r.path == "/token") return fakehttp::ok("{\"access_token\":\"tok\",\"expires_in\":3600}");
        if (r.path == "/v1/completions") return fakehttp::ok("done by model");
        return std::string("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n");
    });
    int cb = fakehttp::freePort();
    {
        OAuthConfig c;
        c.provider_name = "fake";
        c.client_id = "id";
        c.authorization_url = idp.url("/authorize");
        c.token_url = idp.url("/token");
        c.api_base_url = idp.url("/v1");
        c.redirect_uri = "http://localhost:" + std::to_string(cb) + "/callback";
        c.scopes = {"read"};
        c.use_pkce = true;
        ConfigManager cm;
        ASSERT_TRUE(cm.saveConfiguration("Fake Provider", c));
    }
    auto savedOpener = OAuthClient::urlOpener;
    bool denied = false;
    OAuthClient::urlOpener = [&](const std::string& url) {
        fakehttp::sendCallback(cb, denied ? "error=access_denied" : "code=c1&state=" + fakehttp::param(url, "state"));
    };
    std::vector<std::string> seen;
    EditorApp app;
    app.create();
    app.window()->show();
    ASSERT_TRUE(app.runMenuItem("External Models", "Fake Provider"));
    ASSERT_EQ(std::string("Fake Provider"), app.activeProfile());
    app.presentation()->setRawText("<content_layer>\nTODO: write the intro\nplain line\n</content_layer>\n");
    ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.runMenuItem("LLM Assistant", "Run Model Demo"); }));
    ASSERT_TRUE(seen.back().find("Model demo finished") != std::string::npos);
    std::string text = app.presentation()->rawText();
    ASSERT_TRUE(text.find("DONE: write the intro // done by model") != std::string::npos);
    ASSERT_TRUE(app.presentation()->consoleText().find("Processed task: write the intro") != std::string::npos);
    // Nothing left to do.
    ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.runMenuItem("LLM Assistant", "Run Model Demo"); }));
    ASSERT_TRUE(seen.back().find("No 'TODO:' items") != std::string::npos);
    // A refused sign-in.
    denied = true;
    ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.runMenuItem("LLM Assistant", "Run Model Demo"); }));
    ASSERT_TRUE(seen.back().find("Authentication failed") != std::string::npos);
    OAuthClient::urlOpener = savedOpener;
    app.shutdown();
    runPosted();
    return true;
}

bool Ui_EditorProgramArgumentsAndSmokeRun() {
    platform();
    ScratchDir scratch("editor_main");
    std::ofstream(scratch.dir / "start.haba") << "<content_layer>\nstart\n</content_layer>\n";
    std::string file = (scratch.dir / "start.haba").string();
    char prog[] = "gui_editor", help[] = "--help", version[] = "--version";
    char* a1[] = {prog, help};
    ASSERT_EQ(0, runEditor(2, a1));
    char* a2[] = {prog, version};
    ASSERT_EQ(0, runEditor(2, a2));
    setenv("HABA_UI_SMOKE_EXIT", "2", 1);
    std::vector<char> arg(file.begin(), file.end());
    arg.push_back('\0');
    char* a3[] = {prog, arg.data()};
    ASSERT_EQ(0, runEditor(2, a3));
    std::string missing = (scratch.dir / "missing.haba").string();
    std::vector<char> marg(missing.begin(), missing.end());
    marg.push_back('\0');
    char* a4[] = {prog, marg.data()};
    platform().script.push_back([] { pressButton(topWindow(), tr("OK")); });  // "File Not Found"
    ASSERT_EQ(0, runEditor(2, a4));
    unsetenv("HABA_UI_SMOKE_EXIT");
    platform().script.clear();
    Application::instance().resume();
    setLocaleDirectory(std::string(HABA_SOURCE_ROOT) + "/src/p/locales");
    setLanguage("en");
    setCurrentTheme("greenhouse");
    runPosted();
    return true;
}

// Replies to a render dialog: fills its fields, presses Render, waits for the background job to
// finish (its status label starts with `doneText`), then presses Close.
std::function<void()> renderAndClose(std::vector<std::string> fields, std::string doneText, std::string* status) {
    auto state = std::make_shared<int>(0);
    auto dialog = std::make_shared<Window*>(nullptr);  // the finished render opens a viewer on top
    auto step = std::make_shared<std::function<void()>>();
    *step = [state, dialog, step, fields, doneText, status] {
        if (*state == 0) *dialog = topWindow();
        Window* t = *dialog;
        if (*state == 0) {
            auto edits = widgetsOf<LineEdit>(t);
            for (size_t i = 0; i < fields.size() && i < edits.size(); ++i)
                if (!fields[i].empty()) edits[i]->setText(fields[i]);
            pressButton(t, tr("Render"));
            *state = 1;
        }
        bool done = false;
        for (Label* l : widgetsOf<Label>(t))
            if (l->text().rfind(doneText, 0) == 0 || l->text() == tr("Failed") || l->text() == tr("Cancelled")) {
                done = true;
                if (status) *status = l->text();
            }
        if (!done) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            platform().script.push_front(*step);  // keep the modal loop pumping until the job ends
            return;
        }
        pressButton(t, tr("Close"));
    };
    return [step] { (*step)(); };
}

bool Ui_EditorAppRenderExportAndTimeline() {
    platform();
    ScratchDir scratch("editor_render");
    std::vector<std::string> seen;
    EditorApp app;
    app.create();
    app.window()->show();
    ASSERT_TRUE(withDialogs({[] { topWindow()->onKey('5', Mods()); topWindow()->onKey(KeyReturn, Mods()); }},
                            [&] { app.runMenuItem("File", "New..."); }));  // 3D animation
    ASSERT_TRUE(app.session() && app.session()->animated() && app.session()->is3D());
    HgDoc* doc = app.session()->doc();

    // OBJ export and import through the file dialogs.
    fs::path obj = scratch.dir / "scene.obj";
    ASSERT_TRUE(withDialogs({fill(1, obj.string(), "Save")}, [&] { app.runMenuItem("File", "Export OBJ..."); }));
    ASSERT_TRUE(fs::exists(obj));
    int nodes = hg3_node_count(doc);
    ASSERT_TRUE(withDialogs({fill(1, obj.string(), "Open")}, [&] { app.runMenuItem("File", "Import OBJ..."); }));
    ASSERT_EQ(nodes + 1, hg3_node_count(doc));
    // A file that does not exist: the dialog warns and stays open.
    ASSERT_TRUE(withDialogs({fill(1, (scratch.dir / "none.obj").string(), "Open"), answer(seen, "OK"),
                             [] { pressButton(topWindow(), tr("Cancel")); }},
                            [&] { app.runMenuItem("File", "Import OBJ..."); }));
    ASSERT_TRUE(seen.back().find("does not exist") != std::string::npos);

    // Timeline: range, frame stepping, keys, playback.
    TimelineView* tl = widgetsOf<TimelineView>(app.window()).front();
    auto edits = widgetsOf<LineEdit>(app.window());
    auto timelineEdits = std::vector<LineEdit*>();
    for (LineEdit* e : edits) for (Widget* w = e; w; w = w->parent()) if (w == tl) { timelineEdits.push_back(e); break; }
    ASSERT_EQ(size_t(4), timelineEdits.size());  // frame, start, end, fps
    timelineEdits[1]->setText("0");
    timelineEdits[2]->setText("2");
    timelineEdits[2]->onCommit();
    float t[3];
    hg_time_get(doc, t);
    ASSERT_TRUE(t[1] == 0 && t[2] == 2);
    auto tlButton = [&](const std::string& text) {
        for (Button* b : widgetsOf<Button>(app.window()))
            if (b->text() == text) for (Widget* w = b; w; w = w->parent()) if (w == tl) { auto fn = b->onClick; fn(); return true; }
        return false;
    };
    ASSERT_TRUE(tlButton(">|"));
    ASSERT_EQ(2, tl->frame());
    ASSERT_TRUE(tlButton("<"));
    ASSERT_EQ(1, tl->frame());
    ASSERT_TRUE(tlButton(tr("\xE2\x97\x86 Key")));
    ASSERT_TRUE(tlButton("|<"));
    ASSERT_TRUE(tlButton("\xE2\x97\x86>"));  // next key
    ASSERT_EQ(1, tl->frame());
    ASSERT_TRUE(tlButton("<\xE2\x97\x86"));  // no earlier key: stays
    ASSERT_TRUE(tlButton(tr("\xE2\x9C\x95 Key")));
    ASSERT_TRUE(tlButton(">"));
    timelineEdits[0]->setText("0");
    timelineEdits[0]->onCommit();
    ASSERT_EQ(0, tl->frame());
    ASSERT_TRUE(tl->interpolation() >= 0);
    Button* play = nullptr;  // its label changes to a pause symbol while playing
    for (Button* b : widgetsOf<Button>(app.window())) if (b->text() == "\xE2\x96\xB6") play = b;
    ASSERT_TRUE(play != nullptr);
    play->onClick();
    ASSERT_TRUE(tl->playing());
    ASSERT_TRUE(play->text() != "\xE2\x96\xB6");
    play->onClick();
    ASSERT_TRUE(!tl->playing());

    // Render Image: a tiny ray-traced frame, shown in the image viewer, saved as PNG.
    std::string status;
    ASSERT_TRUE(withDialogs({renderAndClose({"32", "24", "1", "0", "0"}, tr("Done"), &status)},
                            [&] { app.runMenuItem("File", "Render Image..."); }));
    ASSERT_EQ(tr("Done"), status);
    Window* viewer = nullptr;
    for (Window* w : Window::all()) if (w->title().find(tr("Render")) == 0 && w->isOpen()) viewer = w;
    ASSERT_TRUE(viewer != nullptr);
    fs::path png = scratch.dir / "frame.png";
    ASSERT_TRUE(withDialogs({fill(1, png.string(), "Save"), answer(seen, "OK")}, [&] { pressButton(viewer, tr("Save PNG...")); }));
    ASSERT_TRUE(fs::exists(png));
    ASSERT_TRUE(seen.back().find("Image saved to") != std::string::npos);
    pressButton(viewer, tr("Close"));
    runPosted();

    // Render Animation: three frames into a folder.
    fs::path frames = scratch.dir / "frames";
    ASSERT_TRUE(withDialogs({renderAndClose({frames.string(), "shot", "16", "12", "1"}, "Wrote", &status)},
                            [&] { app.runMenuItem("File", "Render Animation..."); }));
    ASSERT_TRUE(status.find("Wrote 3 frame(s)") == 0);
    ASSERT_EQ(3, static_cast<int>(std::distance(fs::directory_iterator(frames), fs::directory_iterator())));

    // Unsaved changes on exit: Yes saves (asking for a name first), then the editor quits.
    app.session()->dirty = true;
    fs::path saved = scratch.dir / "movie.habab";
    bool quit = false;
    ASSERT_TRUE(withDialogs({answer(seen, "Yes"), fill(1, saved.string(), "Save")}, [&] {
        app.runMenuItem("File", "Exit");
        quit = Application::instance().quitting();  // withDialogs resumes the loop afterwards
    }));
    ASSERT_TRUE(seen.back().find("Save changes to") != std::string::npos);
    ASSERT_TRUE(fs::exists(saved));
    ASSERT_TRUE(quit);

    // 2D documents have no OBJ import.
    ASSERT_TRUE(withDialogs({[] { topWindow()->onKey('2', Mods()); topWindow()->onKey(KeyReturn, Mods()); }},
                            [&] { app.runMenuItem("File", "New..."); }));
    ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.runMenuItem("File", "Import OBJ..."); }));
    ASSERT_TRUE(seen.back().find("available in 3D documents") != std::string::npos);
    ASSERT_TRUE(withDialogs({answer(seen, "OK")}, [&] { app.runMenuItem("File", "Export OBJ..."); }));
    ASSERT_TRUE(withDialogs({renderAndClose({"0.25"}, tr("Done"), &status)}, [&] { app.runMenuItem("File", "Render Image..."); }));
    ASSERT_EQ(tr("Done"), status);
    app.session()->dirty = false;
    app.shutdown();
    runPosted();
    return true;
}

// ------------------------------------------------------------------ widgets, mouse, timers
bool Ui_WidgetsMouseKeyboardAndTimers() {
    platform();
    Window w("widgets", 640, 480);
    w.show();
    Mods none, shift, ctrlM;
    shift.shift = true;
    ctrlM.ctrl = true;
    auto press = [&](int x, int y, int clicks = 1) { w.onMouseDown(MouseButton::Left, x, y, none, clicks); };
    auto drag = [&](int x, int y) { w.onMouseMove(x, y, none, true); };
    auto release = [&](int x, int y) { w.onMouseUp(MouseButton::Left, x, y, none); };

    // Slider: click, drag, keys.
    auto* slider = new Slider(w.root(), 0, 100);
    move(slider, 10, 10, 200, 20);
    int sliderValue = -1;
    bool finalChange = false;
    slider->onChange = [&](int v, bool fin) { sliderValue = v; finalChange = fin; };
    press(110, 20);
    ASSERT_TRUE(sliderValue > 30 && sliderValue < 70);
    drag(260, 20);
    ASSERT_EQ(100, slider->value());
    release(260, 20);
    ASSERT_TRUE(finalChange);
    slider->setFocus();
    w.onKey(KeyLeft, none);
    ASSERT_TRUE(slider->value() < 100);
    w.onKey(KeyRight, none);
    ASSERT_EQ(100, slider->value());

    // ComboBox: mouse opens the list, arrow keys choose.
    auto* combo = new ComboBox(w.root(), {"one", "two", "three"});
    move(combo, 10, 40, 150, 24);
    combo->setCurrent(0);
    int comboChanged = -1;
    combo->onChange = [&](int i) { comboChanged = i; };
    press(50, 50);
    ASSERT_TRUE(w.popup() != nullptr);
    w.paintNow();
    w.onKey(KeyEscape, none);
    w.closePopup();
    combo->setFocus();
    w.onKey(KeyDown, none);
    ASSERT_EQ(1, comboChanged);
    w.onKey(KeyUp, none);
    ASSERT_EQ(0, combo->current());

    // TabWidget: clicking a tab header switches pages.
    auto* tabs = new TabWidget(w.root());
    tabs->addTab("First");
    tabs->addTab("Second");
    move(tabs, 10, 80, 300, 90);
    int tabChanged = -1;
    tabs->onChange = [&](int i) { tabChanged = i; };
    tabs->setCurrent(1);
    ASSERT_EQ(1, tabChanged);
    w.paintNow();
    press(20, 90);  // the first tab's header
    ASSERT_EQ(0, tabs->current());

    // ListBox: wheel, hover, keys, Enter activates.
    auto* list = new ListBox(w.root());
    std::vector<std::string> items;
    for (int i = 0; i < 60; ++i) items.push_back("item " + std::to_string(i));
    list->setItems(items);
    move(list, 330, 10, 150, 120);
    int activated = -1;
    list->onActivate = [&](int i) { activated = i; };
    w.onWheel(-3, 400, 60, none);
    w.onMouseMove(400, 60, none, false);
    press(400, 20);
    int picked = list->current();
    ASSERT_TRUE(picked > 0);  // scrolled down before the click
    w.onKey(KeyDown, none);
    ASSERT_EQ(picked + 1, list->current());
    w.onKey(KeyReturn, none);
    ASSERT_EQ(picked + 1, activated);
    w.onWheel(10, 400, 60, none);

    // ScrollArea: content taller than the view scrolls with the wheel.
    auto* area = new ScrollArea(w.root());
    move(area, 330, 140, 150, 100);
    auto* inner = new Button(area->content(), "deep");
    area->layoutFn = [inner](int y, int width) { move(inner, 0, y + 500, width, 24); return 600; };
    area->layout();
    w.onWheel(-5, 380, 180, none);
    w.paintNow();
    ASSERT_TRUE(area->content()->geometry().y < 0);  // the content moved up
    press(476, 150);  // the scroll bar
    drag(476, 230);
    release(476, 230);

    // TextEdit: mouse selection, navigation keys, typing, wheel.
    auto* text = new TextEdit(w.root(), true);
    std::string lines;
    for (int i = 0; i < 40; ++i) lines += "line " + std::to_string(i) + "\n";
    text->setText(lines);
    move(text, 10, 260, 300, 200);
    press(20, 265);
    drag(60, 300);
    release(60, 300);
    w.onKey(KeyDown, shift);
    w.onKey(KeyEnd, none);
    w.onKey(KeyHome, shift);
    w.onKey(KeyPageDown, none);
    w.onKey(KeyPageUp, none);
    w.onKey(KeyRight, none);
    w.onKey(KeyLeft, shift);
    w.onKey(KeyBackspace, none);
    w.onKey(KeyDelete, none);
    w.onText("X");
    ASSERT_TRUE(text->text().find('X') != std::string::npos);
    w.onKey('A', ctrlM);
    w.onText("replaced");
    ASSERT_EQ(std::string("replaced"), text->text());
    ASSERT_TRUE(text->undo());
    w.onWheel(-3, 100, 300, none);
    press(20, 265, 2);  // double click
    release(20, 265);

    // LineEdit: drag-select then type over the selection.
    auto* edit = new LineEdit(w.root(), "hello world");
    move(edit, 10, 180, 200, 24);
    press(14, 190);
    drag(200, 190);
    release(200, 190);
    w.onText("bye");
    ASSERT_EQ(std::string("bye"), edit->text());

    // Progress bar, hover states, leaving and resizing the window.
    auto* bar = new ProgressBar(w.root());
    move(bar, 220, 180, 100, 14);
    bar->setRange(10);
    bar->setValue(4);
    auto* button = new Button(w.root(), "Hover");
    move(button, 220, 200, 90, 28);
    w.onMouseMove(240, 210, none, false);
    w.onMouseLeave();
    w.onResize(700, 520);
    ASSERT_EQ(700, w.width());
    w.paintNow();

    // Timers: one-shot and repeating; run() returns when no window is left open.
    int fired = 0, repeats = 0;
    Application& app = Application::instance();
    app.addTimer(0, false, [&] { ++fired; });
    int rep = app.addTimer(0, true, [&] { ++repeats; });
    NullPlatform& np = platform();
    for (int i = 0; i < 3; ++i) {
        np.script.push_back([] {});
        app.step(0);
    }
    app.removeTimer(rep);
    int afterRemove = repeats;
    np.script.push_back([] {});
    app.step(0);
    ASSERT_EQ(1, fired);
    ASSERT_TRUE(repeats >= 2);
    ASSERT_EQ(afterRemove, repeats);
    w.close();
    app.resume();
    ASSERT_EQ(0, app.run());  // nothing open (and nothing scripted): returns at once
    app.resume();
    return true;
}

// ------------------------------------------------------------------ colour picker, folders, files
bool Ui_NativeColourFolderAndFileDialogs() {
    platform();
    ScratchDir scratch("native_dialogs");
    fs::create_directories(scratch.dir / "alpha" / "nested");
    fs::create_directories(scratch.dir / ".hidden");
    std::ofstream(scratch.dir / "alpha" / "doc.haba") << "x";
    std::ofstream(scratch.dir / "alpha" / "image.png") << "x";
    Window owner("owner", 800, 600);
    owner.show();

    // Colour picker: hex entry, Cancel, palette click.
    float rgb[3] = {1, 1, 1};
    bool picked = false;
    ASSERT_TRUE(withDialogs({[] {
                                Window* t = topWindow();
                                LineEdit* hex = widgetsOf<LineEdit>(t).front();
                                hex->setText("#336699");
                                hex->onChange();
                                pressButton(t, tr("OK"));
                            }},
                            [&] { picked = chooseColor(&owner, rgb); }));
    ASSERT_TRUE(std::fabs(rgb[0] - 0.2f) < 0.01f && std::fabs(rgb[1] - 0.4f) < 0.01f && std::fabs(rgb[2] - 0.6f) < 0.01f);
    ASSERT_TRUE(withDialogs({[] { pressButton(topWindow(), tr("Cancel")); }}, [&] { picked = chooseColor(&owner, rgb); }));
    ASSERT_TRUE(std::fabs(rgb[0] - 0.2f) < 0.01f);  // unchanged
    ASSERT_TRUE(withDialogs({[] {
                                Window* t = topWindow();
                                t->onMouseDown(MouseButton::Left, 18, 16, Mods(), 1);  // first swatch: black
                                t->onMouseUp(MouseButton::Left, 18, 16, Mods());
                                auto sliders = widgetsOf<Slider>(t);
                                sliders[2]->onChange(255, true);  // blue to full
                                pressButton(t, tr("OK"));
                            }},
                            [&] { picked = chooseColor(&owner, rgb); }));
    ASSERT_TRUE(rgb[0] < 0.01f && rgb[1] < 0.01f && rgb[2] > 0.99f);

    // Folder browser: the selected sub-folder, or the current folder.
    std::optional<std::string> folder;
    ASSERT_TRUE(withDialogs({[] {
                                Window* t = topWindow();
                                ListBox* l = widgetsOf<ListBox>(t).front();
                                for (size_t i = 0; i < l->items().size(); ++i)
                                    if (l->items()[i].find("alpha/") != std::string::npos) l->setCurrent(static_cast<int>(i));
                                pressButton(t, tr("Select Folder"));
                            }},
                            [&] { folder = browseFolder(&owner, scratch.dir.string()); }));
    ASSERT_TRUE(folder && fs::path(*folder) == scratch.dir / "alpha");
    ASSERT_TRUE(withDialogs({[] { pressButton(topWindow(), tr("Select Folder")); }},
                            [&] { folder = browseFolder(&owner, (scratch.dir / "alpha").string()); }));
    ASSERT_TRUE(folder && fs::path(*folder) == scratch.dir / "alpha");

    // File dialog navigation: Up, Home, a missing folder, hidden files, filters, entering folders.
    std::optional<std::string> opened;
    std::string status, listing;
    ASSERT_TRUE(withDialogs({[&] {
                                Window* t = topWindow();
                                auto edits = widgetsOf<LineEdit>(t);
                                LineEdit* path = edits[0];
                                ListBox* l = widgetsOf<ListBox>(t).front();
                                pressButton(t, "\xE2\x86\x91 " + tr("Up"));
                                pressButton(t, tr("Home"));
                                path->setText((scratch.dir / "no-such-folder").string());
                                path->onCommit();
                                for (Label* lb : widgetsOf<Label>(t)) if (lb->text() == tr("Folder not found")) status = lb->text();
                                path->setText(scratch.dir.string());
                                path->onCommit();
                                for (Button* b : widgetsOf<Button>(t)) if (b->text() == tr("Show hidden files")) { b->setChecked(true); b->onClick(); }
                                for (auto& it : l->items()) listing += it + "|";
                                for (size_t i = 0; i < l->items().size(); ++i)
                                    if (l->items()[i].find("alpha/") != std::string::npos) l->onActivate(static_cast<int>(i));  // enter it
                                ComboBox* filter = widgetsOf<ComboBox>(t).front();
                                filter->setCurrent(0);  // *.haba only
                                filter->onChange(0);
                                std::string shown;
                                for (auto& it : l->items()) shown += it + "|";
                                listing += "#" + shown;
                                for (size_t i = 0; i < l->items().size(); ++i)
                                    if (l->items()[i].find("doc.haba") != std::string::npos) { l->onSelect(static_cast<int>(i)); l->onActivate(static_cast<int>(i)); }
                            }},
                            [&] { opened = openFile(&owner, {{N_("Haba Presentations"), "*.haba"}, {N_("All Files"), "*"}}); }));
    ASSERT_EQ(tr("Folder not found"), status);
    ASSERT_TRUE(listing.find(".hidden/") != std::string::npos);  // shown once "Show hidden files" is on
    std::string filtered = listing.substr(listing.find('#'));
    ASSERT_TRUE(filtered.find("doc.haba") != std::string::npos && filtered.find("image.png") == std::string::npos);
    ASSERT_TRUE(opened && fs::path(*opened) == scratch.dir / "alpha" / "doc.haba");

    // Saving into a folder that does not exist is refused; the dialog stays open until Cancel.
    std::vector<std::string> seen;
    std::optional<std::string> savedTo = std::string("unchanged");
    ASSERT_TRUE(withDialogs({fill(1, (scratch.dir / "missing" / "out.haba").string(), "Save"), answer(seen, "OK"),
                             [] { pressButton(topWindow(), tr("Cancel")); }},
                            [&] { savedTo = saveFile(&owner, {{N_("Haba Presentations"), "*.haba"}}, "haba"); }));
    ASSERT_TRUE(!savedTo);
    ASSERT_TRUE(seen.back().find("missing") != std::string::npos);
    // A name that is a folder enters it instead of choosing it.
    ASSERT_TRUE(withDialogs({[&] {
                                Window* t = topWindow();
                                widgetsOf<LineEdit>(t)[1]->setText((scratch.dir / "alpha").string());
                                pressButton(t, tr("Save"));
                                widgetsOf<LineEdit>(t)[1]->setText("fresh");
                                pressButton(t, tr("Save"));
                            }},
                            [&] { savedTo = saveFile(&owner, {{N_("Haba Presentations"), "*.haba"}}, "haba"); }));
    ASSERT_TRUE(savedTo && fs::path(*savedTo) == scratch.dir / "alpha" / "fresh.haba");

    // Message boxes: three buttons, Escape.
    Answer a = Answer::Ok;
    ASSERT_TRUE(withDialogs({[] { pressButton(topWindow(), tr("Cancel")); }},
                            [&] { a = message(&owner, "Question", "Keep going?", Buttons::YesNoCancel, Icon::Question); }));
    ASSERT_TRUE(a == Answer::Cancel);
    ASSERT_TRUE(withDialogs({[] { pressButton(topWindow(), tr("No")); }},
                            [&] { a = message(&owner, "Warning", "Overwrite?", Buttons::YesNo, Icon::Warning); }));
    ASSERT_TRUE(a == Answer::No);
    ASSERT_TRUE(withDialogs({[] { topWindow()->onKey(KeyEscape, Mods()); }},
                            [&] { a = message(&owner, "Error", std::string(600, 'x'), Buttons::Ok, Icon::Error); }));
    // The prompt accepts on Enter in its field.
    std::optional<std::string> typed;
    ASSERT_TRUE(withDialogs({[] {
                                LineEdit* e = widgetsOf<LineEdit>(topWindow()).front();
                                e->setText("typed");
                                e->onCommit();
                            }},
                            [&] { typed = promptText(&owner, "Name", "Name:", "initial"); }));
    ASSERT_TRUE(typed && *typed == "typed");
    ASSERT_TRUE(parseFloat(" 2.5 ") && *parseFloat(" 2.5 ") == 2.5f);
    ASSERT_TRUE(!parseFloat("abc"));
    ASSERT_EQ(std::string("1.5"), fmtFloat(1.5f));
    ASSERT_TRUE(textWidth("abc") > 0 && textWidth("abc", true) >= textWidth("abc"));
    return true;
}

struct Register {
    Register() {
        add_test_case("Ui_PainterClipsAndFills", Ui_PainterClipsAndFills);
        add_test_case("Ui_Utf8Helpers", Ui_Utf8Helpers);
        add_test_case("Ui_ButtonClickAndPresent", Ui_ButtonClickAndPresent);
        add_test_case("Ui_LineEditTypingAndClipboard", Ui_LineEditTypingAndClipboard);
        add_test_case("Ui_TextEditEditingUndoFind", Ui_TextEditEditingUndoFind);
        add_test_case("Ui_MenuBarPopupRunsAction", Ui_MenuBarPopupRunsAction);
        add_test_case("Ui_MenuBarKeyboardAndTabNavigation", Ui_MenuBarKeyboardAndTabNavigation);
        add_test_case("Ui_ListBoxMultiSelectAndContextMenu", Ui_ListBoxMultiSelectAndContextMenu);
        add_test_case("Ui_Editor3DRightClickMenuAndSelectAll", Ui_Editor3DRightClickMenuAndSelectAll);
        add_test_case("Ui_ModalDialogsWithScriptedInput", Ui_ModalDialogsWithScriptedInput);
        add_test_case("Ui_Editor3DViewWorkflow", Ui_Editor3DViewWorkflow);
        add_test_case("Ui_Editor2DViewDrawRectangle", Ui_Editor2DViewDrawRectangle);
        add_test_case("Ui_PresentationViewPreviewAndScript", Ui_PresentationViewPreviewAndScript);
        add_test_case("Ui_SettingsDialogAppliesTheme", Ui_SettingsDialogAppliesTheme);
        add_test_case("Ui_PainterWrapBreaksLongAndCjkText", Ui_PainterWrapBreaksLongAndCjkText);
        add_test_case("Ui_HelpWindowTopicsSearchAndReuse", Ui_HelpWindowTopicsSearchAndReuse);
        add_test_case("Ui_EditorAppMenusDocumentsAndFiles", Ui_EditorAppMenusDocumentsAndFiles);
        add_test_case("Ui_EditorAppSettingsRetranslateKeepsDocuments", Ui_EditorAppSettingsRetranslateKeepsDocuments);
        add_test_case("Ui_EditorAppGitCommands", Ui_EditorAppGitCommands);
        add_test_case("Ui_EditorAppLlmAssistantWithFakeProvider", Ui_EditorAppLlmAssistantWithFakeProvider);
        add_test_case("Ui_EditorProgramArgumentsAndSmokeRun", Ui_EditorProgramArgumentsAndSmokeRun);
        add_test_case("Ui_EditorAppRenderExportAndTimeline", Ui_EditorAppRenderExportAndTimeline);
        add_test_case("Ui_WidgetsMouseKeyboardAndTimers", Ui_WidgetsMouseKeyboardAndTimers);
        add_test_case("Ui_NativeColourFolderAndFileDialogs", Ui_NativeColourFolderAndFileDialogs);
    }
} registerUiTests;

}  // namespace
