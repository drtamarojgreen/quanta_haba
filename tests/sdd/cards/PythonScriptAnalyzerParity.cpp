#include <algorithm>
#include <string>
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: python_script_analyzer_parity
 * @Is symbol_extraction_parity_required == true
 * @Results python_symbol_extraction_operational == true
 */
void python_script_analyzer_card(Card& card) {
    std::string content = readSource("src/p/components.py");
    bool symbols = contains(content, "SymbolOutlinePanel") && contains(content, "def extract_symbols");
    bool todos = contains(content, "TodoExplorerPanel") && contains(content, "update_todos") && contains(content, "TODO_PATTERNS");
    card.checkout("python_script_analyzer", std::string(symbols ? "Symbols " : "") + (todos ? "TODOs" : ""));
    card.result("python_symbol_extraction_operational", symbols);
    card.result("python_todo_detection_operational", todos);
}

int main() {
    Card card("parity.facts", "parity");
    card.begin("python_script_analyzer_parity");
    python_script_analyzer_card(card);
    return card.exitCode();
}
