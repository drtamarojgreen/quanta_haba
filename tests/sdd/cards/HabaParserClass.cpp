#include <algorithm>
#include <string>
#include "HabaParser.h"
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: haba_parser_multiline_verification
 * @Is multi_line_content_supported == true
 * @Results haba_parser_multiline_operational == true
 */
void haba_parser_multiline_card(Card& card) {
    HabaParser parser;
    HabaData data = parser.parse("<content_layer>\nL1\nL2\n</content_layer>");
    bool ok = contains(data.content, "L1") && contains(data.content, "L2");
    card.checkout("cpp_haba_parser_multiline", ok ? "Both lines detected" : "Lines missing");
    card.result("haba_parser_multiline_operational", ok);
}

/**
 * @Card: haba_parser_json_parity_verification
 * @Is json_serialization_parity_required == true
 * @Results haba_parser_json_parity_operational == true   toJson -> fromJson round trip
 */
void haba_parser_json_parity_card(Card& card) {
    HabaParser parser;
    HabaData data;
    data.content = "JSON \"quoted\" text";
    data.script = "let a = 1;";
    data.presentation_items = {{"h1", "color: '#357438'"}};
    std::string json = parser.toJson(data);
    HabaData back = parser.fromJson(json);
    bool keys = contains(json, "content_layer") && contains(json, "presentation_layer") && contains(json, "script_layer");
    bool same = back.content == data.content && back.script == data.script && back.presentation_items == data.presentation_items;
    card.checkout("cpp_haba_parser_json_keys", keys ? "content_layer, presentation_layer, script_layer" : "missing keys");
    card.result("haba_parser_json_parity_operational", keys && same);
}

int main() {
    Card card("parser_parity.facts", "parser_parity");
    card.begin("haba_parser_multiline_verification");
    haba_parser_multiline_card(card);
    card.begin("haba_parser_json_parity_verification");
    haba_parser_json_parity_card(card);
    return card.exitCode();
}
