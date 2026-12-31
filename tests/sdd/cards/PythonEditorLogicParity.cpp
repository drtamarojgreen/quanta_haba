#include <algorithm>
#include <string>
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: python_editor_logic_parity
 * @Is editor_logic_parity_required == true
 * @Results python_main_guard_check_operational == true
 * @Results python_toggle_comment_present == (fact)   documented gap, see editor_logic_parity.facts
 */
void python_editor_logic_card(Card& card) {
    std::string editor = readSource("src/p/editor.py");
    std::string search = readSource("src/p/search.py");
    bool toggle = contains(editor, "def toggle_comment");
    bool guard = contains(search, "def check_main_guard");
    card.checkout("python_editor_toggle_comment", toggle ? "Found" : "Missing (Gap Detected)");
    card.checkout("python_editor_main_guard", guard ? "Verified" : "Missing");
    card.result("python_toggle_comment_present", toggle);
    card.result("python_main_guard_check_operational", guard);
}

int main() {
    Card card("editor_logic_parity.facts", "editor_logic_parity");
    card.begin("python_editor_logic_parity");
    python_editor_logic_card(card);
    return card.exitCode();
}
