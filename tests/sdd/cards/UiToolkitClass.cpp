#include <memory>
#include <string>
#include "NullPlatform.h"
#include "Widgets.h"
#include "Themes.h"
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;
using namespace haba::ui;

/**
 * @Card: ui_toolkit_verification
 * @Is toolkit_headless_operational == true
 * @Results toolkit_headless_operational, menu_keyboard_navigation_operational, menu_tab_cycles_menus,
 *          list_multi_selection_operational, text_editing_undo_operational
 */
void ui_toolkit_card(Card& card) {
    auto* np = new NullPlatform();
    np->quitWhenIdle = true;
    Platform::install(std::unique_ptr<Platform>(np));
    haba::setCurrentTheme("greenhouse");

    Window w("sdd", 400, 300);
    auto* bar = new MenuBar(w.root());
    bar->setGeometry(0, 0, 400, 24);
    std::string ran;
    auto item = [&](const std::string& n) { MenuItem it; it.label = n; it.action = [&ran, n] { ran = n; }; return it; };
    bar->setMenus({{"File", {item("New"), item("Open")}}, {"Edit", {item("Undo")}}, {"View", {item("Zoom")}}});
    auto* text = new TextEdit(w.root());
    text->setGeometry(0, 30, 400, 200);
    w.show();
    w.paintNow();
    card.result("toolkit_headless_operational", !np->windows.empty() && np->windows[0]->presents > 0);

    text->setFocus();
    w.onKey(KeyF10, haba::Mods());
    bool opened = w.popup() != nullptr && bar->openIndex == 0;
    w.onKey(KeyTab, haba::Mods());
    bool tabbed = bar->openIndex == 1;
    w.onKey(KeyTab, haba::Mods());
    w.onKey(KeyTab, haba::Mods());
    bool wrapped = bar->openIndex == 0;  // View -> File
    w.onKey(KeyDown, haba::Mods());
    w.onKey(KeyReturn, haba::Mods());
    card.result("menu_keyboard_navigation_operational", opened && ran == "Open" && text->hasFocus() && !w.popup());
    card.result("menu_tab_cycles_menus", tabbed && wrapped);

    auto* list = new ListBox(w.root());
    list->setGeometry(0, 240, 400, 60);
    list->multiSelect = true;
    list->setItems({"a", "b", "c"});
    list->setSelectedRows({0, 2}, 2);
    card.result("list_multi_selection_operational", list->selectedRows() == std::vector<int>({0, 2}));

    text->setFocus();
    w.onText("hello");
    text->undo();
    bool undone = text->text().empty();
    text->redo();
    card.result("text_editing_undo_operational", undone && text->text() == "hello");
}

int main() {
    Card card("ui_toolkit.facts", "ui_toolkit");
    card.begin("ui_toolkit_verification");
    ui_toolkit_card(card);
    return card.exitCode();
}
