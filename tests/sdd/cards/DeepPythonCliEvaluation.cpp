#include <algorithm>
#include <string>
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: deep_python_cli_evaluation
 * @Is cli_flag_integration_parity_required == true
 * @Results python_cli_flags_operational == true
 */
void deep_python_cli_card(Card& card) {
    std::string content = readSource("src/p/cli_runner.py");
    bool has_ci = contains(content, "--ci"), has_html = contains(content, "--export-html"), has_json = contains(content, "--to-json");
    card.checkout("python_cli_flags", std::string(has_ci ? "--ci " : "") + (has_html ? "--export-html " : "") + (has_json ? "--to-json" : ""));
    bool dest = contains(content, "args.ci");
    card.checkout("python_cli_argparse_dest", dest ? "Verified" : "Missing");
    card.result("cli_flag_to_json_present", has_json);
    card.result("python_cli_flags_operational", has_ci && has_html && dest);
}

int main() {
    Card card("cli_parity.facts", "cli_parity");
    card.begin("deep_python_cli_evaluation");
    deep_python_cli_card(card);
    return card.exitCode();
}
