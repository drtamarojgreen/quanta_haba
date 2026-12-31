// Steps for settings_and_languages.feature (src/c/app: I18n, Settings, Themes).
#include "common.h"
#include "I18n.h"
#include "Settings.h"
#include "Themes.h"
#include <fstream>
#include <iterator>
#include <memory>

using bdd::Args;
using bdd::Context;

BDD_STEP("the interface language is {word}", [](Context& ctx, const Args& a) {
    haba::setLocaleDirectory(steps::repoPath("src/p/locales").string());
    bdd::expectEq(haba::setLanguage(a.s(0)), a.s(0), "active language");
    ctx.onCleanup([] { haba::setLanguage("en"); });
});

BDD_STEP("{string} is shown as {string}", [](Context&, const Args& a) { bdd::expectEq(haba::tr(a.s(0)), a.s(1), "translation"); });

BDD_STEP("{string} with count {int} is shown as {string}", [](Context&, const Args& a) {
    bdd::expectEq(haba::format(haba::tr(a.s(0)), {{"count", std::to_string(a.i(1))}}), a.s(2), "translation");
});

BDD_STEP("a settings file containing:", [](Context& ctx, const Args&) {
    auto file = steps::scratchDir(ctx, "settings") / "settings.json";
    std::ofstream(file) << ctx.docString();
    ctx.set<std::string>("settingsFile", file.string());
});

BDD_STEP("the settings are loaded", [](Context& ctx, const Args&) {
    auto s = std::make_shared<haba::Settings>(ctx.get<std::string>("settingsFile"));
    s->load();
    ctx.set<std::shared_ptr<haba::Settings>>("settings", s);
});

BDD_STEP("the theme is set to {string} and the language to {string} and saved", [](Context& ctx, const Args& a) {
    haba::Settings s(ctx.get<std::string>("settingsFile"));
    s.load();
    s.setTheme(a.s(0));
    s.setLanguage(a.s(1));
    BDD_EXPECT(s.save());
});

BDD_STEP("reading the settings again gives theme {string} and language {string}", [](Context& ctx, const Args& a) {
    haba::Settings s(ctx.get<std::string>("settingsFile"));
    BDD_EXPECT(s.load());
    bdd::expectEq(s.theme(), a.s(0), "theme");
    bdd::expectEq(s.language(), a.s(1), "language");
});

BDD_STEP("the settings file still contains {string}", [](Context& ctx, const Args& a) {
    std::ifstream in(ctx.get<std::string>("settingsFile"));
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (content.find(a.s(0)) == std::string::npos) bdd::fail("settings file lost \"" + a.s(0) + "\": " + content);
});

BDD_STEP("the theme is the default theme", [](Context& ctx, const Args&) {
    bdd::expectEq(ctx.get<std::shared_ptr<haba::Settings>>("settings")->theme(), std::string(haba::defaultTheme()), "theme");
});

BDD_STEP("the language is a supported language", [](Context& ctx, const Args&) {
    BDD_EXPECT(haba::isLanguage(ctx.get<std::shared_ptr<haba::Settings>>("settings")->language()));
});

BDD_STEP("every theme defines the roles of the default theme", [](Context&, const Args&) {
    const haba::Theme& def = haba::theme(haba::defaultTheme());
    for (const auto& t : haba::themes()) {
        bdd::expectEq(t.colors.size(), def.colors.size(), std::string("roles in ") + t.key);
        for (size_t i = 0; i < def.colors.size(); ++i)
            bdd::expectEq(std::string(t.colors[i].first), std::string(def.colors[i].first), std::string("role order in ") + t.key);
    }
});
