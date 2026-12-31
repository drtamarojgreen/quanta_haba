#include <string>
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: installer_contract_verification
 * @Is installer_defaults_to_cpp_editor == true
 * @Results installer_defaults_to_cpp_editor, python_editor_is_opt_in, installer_uses_wine,
 *          installer_uses_third_party_gui_toolkit, installer_supports_uninstall, installer_supports_dry_run
 */
void installer_card(Card& card) {
    std::string sh = readSource("scripts/install.sh");
    std::string ps = readSource("scripts/install.ps1");
    std::string cmake = readSource("src/c/CMakeLists.txt");
    card.result("installer_defaults_to_cpp_editor", contains(sh, "TARGETS=\"gui_editor") && contains(sh, "haba-editor launcher (C++ editor)") &&
                                                       contains(ps, "gui_editor.exe"));
    card.result("python_editor_is_opt_in", contains(sh, "WITH_PYTHON=0") && contains(sh, "--with-python") &&
                                              contains(ps, "[switch]$WithPython") && !contains(ps, "$NoPython"));
    card.result("installer_uses_wine", contains(sh, "wine ") || contains(sh, "WINEPREFIX"));
    card.result("installer_uses_third_party_gui_toolkit",
                contains(cmake, "find_package(Qt") || contains(cmake, "gtk") || contains(sh, "qt6") || contains(sh, "libgtk"));
    card.result("installer_supports_uninstall", contains(sh, "--uninstall") && contains(ps, "[switch]$Uninstall"));
    card.result("installer_supports_dry_run", contains(sh, "--dry-run") && contains(ps, "[switch]$DryRun"));
}

int main() {
    Card card("installer.facts", "installer");
    card.begin("installer_contract_verification");
    installer_card(card);
    return card.exitCode();
}
