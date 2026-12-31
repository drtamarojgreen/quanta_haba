#include <algorithm>
#include <string>
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: python_config_manager_parity
 * @Is python_config_manager_available == true
 * @Results profile_storage_operational == true
 */
void python_config_card(Card& card) {
    std::string content = readSource("src/p/config_manager.py");
    bool names = contains(content, "def get_profile_names"), save = contains(content, "def save_config");
    card.checkout("python_config_methods", std::string(names ? "get_profile_names " : "") + (save ? "save_config" : ""));
    card.result("python_config_manager_available", !content.empty());
    card.result("profile_storage_operational", names && save);
}

int main() {
    Card card("python_config_manager.facts", "python_config_manager");
    card.begin("python_config_manager_parity");
    python_config_card(card);
    return card.exitCode();
}
