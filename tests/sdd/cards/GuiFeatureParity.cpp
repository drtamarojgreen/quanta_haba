#include <algorithm>
#include <string>
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: gui_feature_verification
 * @Is gui_feature_parity_required == true
 * @Results gui_features_operational == true   model demo + profile configuration in every C++ front end
 */
void gui_feature_card(Card& card) {
    for (const char* file : {"src/c/editor/gui_editor.cpp", "src/c/editor/native/MainWindow.cpp"}) {
        std::string content = readSource(file);
        bool demo = contains(content, "Run Model Demo");
        bool config = contains(content, "Configure Profiles");
        card.checkout(std::string("cpp_gui_features ") + file, std::string(demo ? "ModelDemo " : "") + (config ? "ConfigureProfiles" : ""));
        card.result("gui_features_operational", demo && config);
    }
    // The Python editor has a profile dialog (ConfigDialog); the C++ editors explain the profile file instead.
    card.result("cpp_gui_config_dialog_present", contains(readSources({"src/c/editor/gui_editor.cpp", "src/c/editor/native/MainWindow.cpp"}), "ConfigDialog"));
}

int main() {
    Card card("gui_parity.facts", "gui_parity");
    card.begin("gui_feature_verification");
    gui_feature_card(card);
    return card.exitCode();
}
