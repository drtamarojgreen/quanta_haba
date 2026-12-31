#include <algorithm>
#include <string>
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: deep_cli_feature_verification
 * @Is cli_flag_integration_parity_required == true
 * @Results cli_state_mapping_operational == true
 * @Results cpp_cli_flag_to_json_present == (fact)   documented gap: only the Python CLI has --to-json
 */
void deep_cli_feature_card(Card& card) {
    std::string content = readSource("src/c/editor/cli_editor.cpp");
    bool has_ci = contains(content, "--ci");
    bool has_html = contains(content, "--export-html");
    card.checkout("cpp_cli_flags", std::string(has_ci ? "--ci " : "") + (has_html ? "--export-html" : ""));
    bool mapped = contains(content, "state.ci_mode = true");
    card.checkout("cpp_cli_state_mapping", mapped ? "Operational" : "Missing");
    card.result("cli_flag_ci_present", has_ci);
    card.result("cli_flag_export_html_present", has_html);
    card.result("cli_state_mapping_operational", mapped);
    card.result("cpp_cli_flag_to_json_present", contains(content, "--to-json"));
}

int main() {
    Card card("cli_parity.facts", "cli_parity");
    card.begin("deep_cli_feature_verification");
    deep_cli_feature_card(card);
    return card.exitCode();
}
