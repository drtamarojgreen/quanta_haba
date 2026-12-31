#include <algorithm>
#include <string>
#include "EditorLogic.h"
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: editor_logic_toggle_comment_verification
 * @Is editor_logic_parity_required == true
 * @Results toggle_comment_operational == true
 * @Results include_guard_generation_operational == true
 */
void editor_logic_card(Card& card) {
    EditorState state;
    state.lines = {"code"};
    state.cursor_line = 0;
    toggle_comment(state);
    bool commented = state.lines[0] == "//code";
    toggle_comment(state);
    bool restored = state.lines[0] == "code";
    card.checkout("cpp_editor_toggle_comment", commented && restored ? "Verified" : "Failed");
    card.result("toggle_comment_operational", commented && restored);

    EditorState header;
    header.file_path = "src/my_file.h";
    header.lines = {"int x;"};
    add_include_guard(header);
    std::string guard = generate_guard_symbol("src/my_file.h");
    bool guarded = header.lines.size() >= 3 && contains(header.lines.front(), guard) && contains(header.lines.back(), "#endif");
    card.checkout("cpp_editor_include_guard", guard);
    card.result("include_guard_generation_operational", guarded);
}

int main() {
    Card card("editor_logic_parity.facts", "editor_logic_parity");
    card.begin("editor_logic_toggle_comment_verification");
    editor_logic_card(card);
    return card.exitCode();
}
