// Steps for config_profiles.feature (src/c/core/ConfigManager, file haba/oauth_profiles.json).
#include "common.h"
#include "ConfigManager.h"
#include <algorithm>

using bdd::Args;
using bdd::Context;
namespace fs = std::filesystem;

BDD_STEP("an empty profile store", [](Context& ctx, const Args&) {
    // ConfigManager uses a path relative to the working directory: run the scenario in a scratch directory.
    fs::path dir = steps::scratchDir(ctx, "profiles");
    fs::create_directories(dir / "haba");
    fs::path previous = fs::current_path();
    fs::current_path(dir);
    ctx.onCleanup([previous] {
        std::error_code ec;
        fs::current_path(previous, ec);
    });
});

BDD_STEP("^the profile \"(.*)\" is saved with client id \"(.*)\"$", [](Context&, const Args& a) {
    ConfigManager cm;
    OAuthConfig c;
    c.provider_name = "BDD";
    c.client_id = a.s(1);
    BDD_EXPECT(cm.saveConfiguration(a.s(0), c));
});

BDD_STEP("^reading the store again gives client id \"(.*)\" for \"(.*)\"$", [](Context&, const Args& a) {
    ConfigManager fresh;  // reads the file written above
    bdd::expectEq(fresh.getConfiguration(a.s(1)).client_id, a.s(0), "client id");
    bdd::expectEq(fresh.getConfiguration(a.s(1)).provider_name, std::string("BDD"), "provider name");
});

BDD_STEP("the profile {string} is deleted", [](Context&, const Args& a) {
    ConfigManager cm;
    BDD_EXPECT(cm.deleteConfiguration(a.s(0)));
});

BDD_STEP("the store lists only {string}", [](Context&, const Args& a) {
    ConfigManager cm;
    auto names = cm.getProfileNames();
    bdd::expectEq(names.size(), size_t(1), "number of profiles");
    bdd::expectEq(names[0], a.s(0), "profile");
});
