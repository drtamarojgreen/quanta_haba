#include <algorithm>
#include <string>
#include "ConfigManager.h"
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: config_manager_profile_crud_verification
 * @Is profile_crud_operational == true
 * @Results config_manager_profile_crud_operational == true
 * Runs in the card's scratch directory (ConfigManager stores haba/oauth_profiles.json there).
 */
void config_manager_profile_crud_card(Card& card) {
    ConfigManager cm;
    OAuthConfig config;
    config.provider_name = "CRUD_TEST";
    // Values that need JSON escaping (quotes, backslash, braces, control characters, non-ASCII).
    config.client_id = "client-\"quoted\" {brace} C:\\path\ttab";
    config.client_secret = "s\u00e9cr\u00e9t \xE6\x97\xA5";
    config.scopes = {"read", "write \"all\""};
    bool saved = cm.saveConfiguration("CRUD_Profile", config);
    ConfigManager reloaded;  // from disk
    OAuthConfig loaded = reloaded.getConfiguration("CRUD_Profile");
    bool ok = saved && loaded.provider_name == "CRUD_TEST" && loaded.client_id == config.client_id &&
              loaded.client_secret == config.client_secret && loaded.scopes == config.scopes;
    auto names = reloaded.getProfileNames();
    bool listed = std::find(names.begin(), names.end(), "CRUD_Profile") != names.end();
    reloaded.deleteConfiguration("CRUD_Profile");
    ConfigManager after;
    auto left = after.getProfileNames();
    bool deleted = std::find(left.begin(), left.end(), "CRUD_Profile") == left.end();
    card.checkout("cpp_config_crud", ok && listed && deleted ? "Verified" : "Failed");
    card.result("config_manager_profile_crud_operational", ok && listed && deleted);
}

int main() {
    Card card("config_manager.facts", "config_manager");
    card.begin("config_manager_profile_crud_verification");
    config_manager_profile_crud_card(card);
    return card.exitCode();
}
