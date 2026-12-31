// Steps for menus_keyboard.feature: the editor's own widget toolkit on the headless backend.
#include "common.h"
#include "NullPlatform.h"
#include "Themes.h"
#include "Widgets.h"
#include <memory>
#include <sstream>

using bdd::Args;
using bdd::Context;
using namespace haba::ui;

namespace {
void ensurePlatform() {
    static bool installed = [] {
        auto* np = new NullPlatform();
        np->quitWhenIdle = true;  // never block in a modal loop
        Platform::install(std::unique_ptr<Platform>(np));
        haba::setCurrentTheme("greenhouse");
        return true;
    }();
    (void)installed;
}

struct UiWorld {
    std::unique_ptr<Window> window;
    MenuBar* bar = nullptr;
    LineEdit* field = nullptr;
    std::vector<std::string> titles;
    std::string ran;
};

UiWorld& ui(Context& ctx) { return *ctx.get<std::shared_ptr<UiWorld>>("ui"); }

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
}  // namespace

BDD_STEP("a window with the menus:", [](Context& ctx, const Args&) {
    ensurePlatform();
    auto w = std::make_shared<UiWorld>();
    w->window.reset(new Window("bdd", 500, 300));
    w->bar = new MenuBar(w->window->root());
    w->bar->setGeometry(0, 0, 500, 24);
    w->field = new LineEdit(w->window->root());
    w->field->setGeometry(10, 60, 200, 26);
    std::vector<Menu> menus;
    UiWorld* raw = w.get();
    for (auto& row : ctx.rows()) {
        Menu m;
        m.title = row["menu"];
        std::stringstream items(row["items"]);
        for (std::string name; std::getline(items, name, ',');) {
            MenuItem it;
            it.label = trim(name);
            std::string label = it.label;
            it.action = [raw, label] { raw->ran = label; };
            m.items.push_back(it);
        }
        w->titles.push_back(m.title);
        menus.push_back(m);
    }
    w->bar->setMenus(menus);
    w->window->show();
    ctx.set<std::shared_ptr<UiWorld>>("ui", w);
});

BDD_STEP("the keyboard focus is in the text field", [](Context& ctx, const Args&) { ui(ctx).field->setFocus(); });

BDD_STEP("I press {word}", [](Context& ctx, const Args& a) {
    UiWorld& w = ui(ctx);
    std::string key = a.s(0);
    haba::Mods m;
    if (key.rfind("Shift+", 0) == 0) { m.shift = true; key = key.substr(6); }
    if (key.rfind("Alt+", 0) == 0) { m.alt = true; key = key.substr(4); }
    int code = key == "F10" ? KeyF10 : key == "Tab" ? KeyTab : key == "Down" ? KeyDown : key == "Up" ? KeyUp
             : key == "Enter" ? KeyReturn : key == "Escape" ? KeyEscape : key.size() == 1 ? key[0] : 0;
    if (!code) bdd::fail("unknown key " + a.s(0));
    w.window->onKey(code, m);
    w.window->paintNow();
});

BDD_STEP("the {string} menu is open", [](Context& ctx, const Args& a) {
    UiWorld& w = ui(ctx);
    BDD_EXPECT(w.window->popup() != nullptr);
    BDD_EXPECT(w.bar->openIndex >= 0 && w.bar->openIndex < static_cast<int>(w.titles.size()));
    bdd::expectEq(w.titles[w.bar->openIndex], a.s(0), "open menu");
});

BDD_STEP("no menu is open", [](Context& ctx, const Args&) { BDD_EXPECT(ui(ctx).window->popup() == nullptr); });
BDD_STEP("the menu bar has the keyboard focus", [](Context& ctx, const Args&) { BDD_EXPECT(ui(ctx).bar->hasFocus()); });
BDD_STEP("the text field has the keyboard focus", [](Context& ctx, const Args&) { BDD_EXPECT(ui(ctx).field->hasFocus()); });
BDD_STEP("the menu item {string} has run", [](Context& ctx, const Args& a) { bdd::expectEq(ui(ctx).ran, a.s(0), "menu item that ran"); });
