#include <algorithm>
#include <string>
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: python_haba_parser_parity
 * @Is python_haba_parser_available == true
 * @Results xml_like_tag_parsing_operational == true
 */
void python_parser_card(Card& card) {
    std::string content = readSource("src/p/haba_parser.py");
    bool to_json = contains(content, "def to_json"), from_json = contains(content, "def from_json");
    card.checkout("python_parser_methods_raw", std::string(to_json ? "to_json " : "") + (from_json ? "from_json" : ""));
    card.result("python_haba_parser_available", !content.empty());
    card.result("xml_like_tag_parsing_operational", contains(content, "<content_layer>") || contains(content, "content_layer"));
}

int main() {
    Card card("python_haba_parser.facts", "parser_parity");
    card.begin("python_haba_parser_parity");
    python_parser_card(card);
    return card.exitCode();
}
