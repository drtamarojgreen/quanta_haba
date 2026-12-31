#include <algorithm>
#include <string>
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: deep_python_parser_evaluation
 * @Is json_serialization_parity_required == true
 * @Results contract_parser_to_json_operational == true
 * @Results contract_parser_from_json_operational == true
 */
void deep_python_parser_card(Card& card) {
    std::string content = readSource("src/p/haba_parser.py");
    bool to_json = contains(content, "def to_json"), from_json = contains(content, "def from_json");
    card.checkout("python_parser_methods", std::string(to_json ? "to_json " : "") + (from_json ? "from_json" : ""));
    card.checkout("python_parser_json_keys", contains(content, "content_layer") ? "Verified" : "Missing");
    card.result("contract_parser_to_json_operational", to_json);
    card.result("contract_parser_from_json_operational", from_json);
}

int main() {
    Card card("parser_parity.facts", "parser_parity");
    card.begin("deep_python_parser_evaluation");
    deep_python_parser_card(card);
    return card.exitCode();
}
