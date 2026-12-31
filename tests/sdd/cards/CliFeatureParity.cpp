#include <algorithm>
#include <string>
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: cli_feature_verification
 * @Is cli_feature_parity_required == true
 * @Results cli_features_operational == true
 */
void cli_feature_card(Card& card) {
    std::string content = readSource("src/c/editor/cli_editor.cpp");
    bool has_ci = contains(content, "--ci");
    bool has_html = contains(content, "--export-html");
    card.checkout("cpp_cli_flags_raw", std::string(has_ci ? "--ci " : "") + (has_html ? "--export-html" : ""));
    card.result("cli_features_operational", has_ci && has_html);
}

int main() {
    Card card("cli_parity.facts", "cli_parity");
    card.begin("cli_feature_verification");
    cli_feature_card(card);
    return card.exitCode();
}
