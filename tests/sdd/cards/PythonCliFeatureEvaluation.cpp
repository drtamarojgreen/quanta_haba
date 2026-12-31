#include <algorithm>
#include <string>
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: python_cli_feature_evaluation
 * @Is cli_feature_parity_required == true
 * @Results python_cli_features_operational == true
 */
void python_cli_card(Card& card) {
    std::string content = readSource("src/p/cli_runner.py");
    bool has_ci = contains(content, "--ci"), has_html = contains(content, "--export-html");
    card.checkout("python_cli_flags_raw", std::string(has_ci ? "--ci " : "") + (has_html ? "--export-html" : ""));
    card.result("python_cli_features_operational", has_ci && has_html);
}

int main() {
    Card card("cli_parity.facts", "cli_parity");
    card.begin("python_cli_feature_evaluation");
    python_cli_card(card);
    return card.exitCode();
}
