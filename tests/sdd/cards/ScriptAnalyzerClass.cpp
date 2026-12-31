#include <algorithm>
#include <string>
#include "ScriptAnalyzer.h"
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: script_analyzer_extraction_verification
 * @Is todo_detection_operational == true
 * @Results script_analyzer_extraction_operational == true
 * @Results multi_line_script_support_operational == true
 */
void script_analyzer_extraction_card(Card& card) {
    std::string script = "function test() { /* logic */ }\n// TODO: Implement SDD";
    auto symbols = findSymbols(script);
    auto todos = findTodos(script);
    bool has_symbol = !symbols.empty() && symbols[0].name == "test";
    bool has_todo = !todos.empty() && todos[0].text == "Implement SDD";
    card.result("script_analyzer_extraction_operational", has_symbol && has_todo);

    std::string multi = "function a() {}\n\nclass B {}\n// TODO: first\nlet c = 1;\n// TODO: second";
    auto s2 = findSymbols(multi);
    auto t2 = findTodos(multi);
    card.measure("script_symbols_found", static_cast<long long>(s2.size()));
    card.measure("script_todos_found", static_cast<long long>(t2.size()));
    card.result("multi_line_script_support_operational", t2.size() == 2 && t2[1].line > t2[0].line);
}

int main() {
    Card card("script_analyzer.facts", "script_analyzer");
    card.begin("script_analyzer_extraction_verification");
    script_analyzer_extraction_card(card);
    return card.exitCode();
}
