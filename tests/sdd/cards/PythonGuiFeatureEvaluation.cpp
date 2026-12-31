#include <algorithm>
#include <string>
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: python_gui_feature_evaluation
 * @Is gui_feature_parity_required == true
 * @Results python_gui_features_operational == true
 */
void python_gui_card(Card& card) {
    std::string content = readSource("src/p/editor.py");
    bool demo = contains(content, "QuantaDemoWindow"), config = contains(content, "ConfigDialog");
    card.checkout("python_gui_features_raw", std::string(demo ? "ModelDemo " : "") + (config ? "ConfigDialog" : ""));
    card.result("python_gui_features_operational", demo && config);
}

int main() {
    Card card("gui_parity.facts", "gui_parity");
    card.begin("python_gui_feature_evaluation");
    python_gui_card(card);
    return card.exitCode();
}
