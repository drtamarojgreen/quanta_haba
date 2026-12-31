#include <algorithm>
#include <string>
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: deep_gui_feature_verification
 * @Is gui_interface_structure_parity_required == true
 * @Results gui_tab_*_present == true   in both C++ front ends (Win32 and native toolkit)
 */
void deep_gui_feature_card(Card& card) {
    const char* fronts[2][2] = {{"win32", "src/c/editor/win32"}, {"native", "src/c/editor/native"}};
    for (auto& f : fronts) {
        std::string content = readSourceDir(f[1], {".cpp", ".h"});
        bool preview = contains(content, "WYSIWYG Preview"), symbols = contains(content, "Symbol Outline");
        bool todos = contains(content, "TODO Explorer"), tasks = contains(content, "Actionable Tasks");
        card.checkout(std::string("cpp_gui_tabs_") + f[0], std::string(preview ? "Preview " : "") + (symbols ? "Symbols " : "") +
                                                            (todos ? "TODOs " : "") + (tasks ? "Tasks" : ""));
        std::string p = std::string(f[0]) + "_";
        card.result("gui_tab_preview_present", preview);
        card.result("gui_tab_symbols_present", symbols);
        card.result("gui_tab_todos_present", todos);
        card.result("gui_tab_tasks_present", tasks);
        card.result("gui_button_model_demo_present", contains(content, "Run Model Demo"));
    }
    std::string menus = readSources({"src/c/editor/gui_editor.cpp", "src/c/editor/native/MainWindow.cpp"});
    card.result("gui_button_macro_record_present", contains(menus, "Record Macro"));
}

int main() {
    Card card("gui_parity.facts", "gui_parity");
    card.begin("deep_gui_feature_verification");
    deep_gui_feature_card(card);
    return card.exitCode();
}
