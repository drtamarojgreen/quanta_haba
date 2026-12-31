#include <chrono>
#include <string>
#include "HabaParser.h"
#include "html_generator.h"
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: parser_robustness_verification
 * @Is large_document_supported == true
 * @Results large_document_supported, unclosed_layer_ignored, build_parse_round_trip_operational,
 *          html_export_escapes_content
 */
void parser_robustness_card(Card& card) {
    HabaParser parser;
    std::string content, containers, styles;
    for (int i = 0; i < 40000; ++i) {
        content += "Line " + std::to_string(i) + "\n";
        containers += "p\n";
        styles += "color: '#123456'\n";
    }
    std::string raw = "<content_layer>\n" + content + "</content_layer>\n<presentation_layer>\n<containers>\n" + containers +
                      "</containers>\n<styles>\n" + styles + "</styles>\n</presentation_layer>\n";
    card.measure("large_document_bytes", static_cast<long long>(raw.size()));
    auto t0 = std::chrono::steady_clock::now();
    HabaData big = parser.parse(raw);  // used to overflow the stack (recursive std::regex)
    card.measure("large_document_parse_ms",
                 std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
    card.result("large_document_supported", big.presentation_items.size() == 40000);

    HabaData open = parser.parse("<content_layer>no closing tag");
    card.result("unclosed_layer_ignored", open.content.empty());

    HabaData d;
    d.content = "Hello\nWorld";
    d.presentation_items = {{"h1", "color: '#ff0000'"}, {"p", "font-size: '12px'"}};
    d.script = "function go() {}";
    d.to_do = "1. Ship";
    HabaData back = parser.parse(parser.build(d));
    card.result("build_parse_round_trip_operational", back.content == d.content && back.presentation_items == d.presentation_items &&
                                                         back.script == d.script && back.to_do == d.to_do);

    HabaData x;
    x.content = "<script>alert(1)</script>";
    x.presentation_items = {{"p", ""}};
    std::string html = generateHtml(x);
    card.result("html_export_escapes_content", !contains(html, "<script>alert(1)</script>"));
}

int main() {
    Card card("parser_robustness.facts", "parser_robustness");
    card.begin("parser_robustness_verification");
    parser_robustness_card(card);
    return card.exitCode();
}
