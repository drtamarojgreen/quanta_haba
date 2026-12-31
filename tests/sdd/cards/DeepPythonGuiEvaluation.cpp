#include <algorithm>
#include <string>
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: deep_python_gui_evaluation
 * @Is gui_interface_structure_parity_required == true
 * @Results python_gui_tabs_operational == true
 */
void deep_python_gui_card(Card& card) {
    std::string content = readSources({"src/p/editor.py", "src/p/display.py"});
    bool preview = contains(content, "WYSIWYG Preview"), symbols = contains(content, "Symbol Outline");
    bool todos = contains(content, "TODO Explorer"), tasks = contains(content, "Actionable Tasks");
    card.checkout("python_gui_tabs", std::string(preview ? "Preview " : "") + (symbols ? "Symbols " : "") + (todos ? "TODOs " : "") +
                                         (tasks ? "Tasks" : ""));
    bool notebook = contains(content, "ttk.Notebook");
    card.checkout("python_gui_notebook_usage", notebook ? "Verified" : "Missing");
    card.result("python_gui_tabs_operational", preview && symbols && todos && tasks && notebook);
}

int main() {
    Card card("gui_parity.facts", "gui_parity");
    card.begin("deep_python_gui_evaluation");
    deep_python_gui_card(card);
    return card.exitCode();
}
