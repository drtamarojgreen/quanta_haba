// Steps for help.feature (src/c/app/Help: topics, translations, search, fallback).
#include "common.h"
#include "Help.h"
#include "I18n.h"
#include <fstream>

using bdd::Args;
using bdd::Context;

namespace {
using Topics = std::vector<haba::HelpTopic>;

void setRepositoryHelp() { haba::setHelpDirectory(steps::repoPath("src/p/help").string()); }

std::string titles(const Topics& topics, const std::vector<size_t>& rows) {
    std::string out;
    for (size_t i : rows) out += (out.empty() ? "" : ", ") + topics[i].title;
    return out;
}

const haba::HelpTopic& topic(const Topics& topics, const std::string& id) {
    int i = haba::findHelpTopic(topics, id);
    if (i < 0) bdd::fail("no help topic \"" + id + "\"");
    return topics[static_cast<size_t>(i)];
}
}  // namespace

BDD_STEP("the help topics of the repository", [](Context& ctx, const Args&) {
    setRepositoryHelp();
    ctx.onCleanup(setRepositoryHelp);
});

BDD_STEP("the help has the same topics as the English help", [](Context&, const Args&) {
    Topics english = haba::helpTopics("en"), current = haba::helpTopics();
    bdd::expectEq(current.size(), english.size(), "number of topics");
    for (size_t i = 0; i < english.size() && i < current.size(); ++i) {
        bdd::expectEq(current[i].id, english[i].id, "topic order");
        BDD_EXPECT(!current[i].title.empty() && !current[i].body.empty());
    }
});

BDD_STEP("the help topic {string} is titled {string}", [](Context&, const Args& a) {
    bdd::expectEq(topic(haba::helpTopics(), a.s(0)).title, a.s(1), "title");
});

BDD_STEP("the help names the menu item {string} as the menu does", [](Context&, const Args& a) {
    std::string label = haba::tr(a.s(0));
    if (label.size() > 3 && label.compare(label.size() - 3, 3, "...") == 0) label.replace(label.size() - 3, 3, "\xE2\x80\xA6");
    const std::string& body = topic(haba::helpTopics(), "getting_started").body;
    if (body.find(label) == std::string::npos) bdd::fail("the getting started topic does not mention \"" + label + "\"");
});

BDD_STEP("the help topic {string} mentions:", [](Context& ctx, const Args& a) {
    const std::string& body = topic(haba::helpTopics(), a.s(0)).body;
    for (const auto& row : ctx.rows())
        if (body.find(row.at("text")) == std::string::npos) bdd::fail("\"" + a.s(0) + "\" does not mention " + row.at("text"));
});

BDD_STEP("I search the help for {string}", [](Context& ctx, const Args& a) {
    Topics topics = haba::helpTopics();
    ctx.set<std::string>("helpFound", titles(topics, haba::searchHelp(topics, a.s(0))));
});

BDD_STEP("the help topics found are {string}", [](Context& ctx, const Args& a) {
    bdd::expectEq(ctx.get<std::string>("helpFound"), a.s(0), "help topics");
});

BDD_STEP("no help topics are found", [](Context& ctx, const Args&) {
    bdd::expectEq(ctx.get<std::string>("helpFound"), std::string(), "help topics");
});

BDD_STEP("a help folder with {string}:", [](Context& ctx, const Args& a) {
    auto dir = steps::scratchDir(ctx, "help");
    std::ofstream(dir / a.s(0)) << ctx.docString();
    ctx.set<std::string>("helpDir", dir.string());
    haba::setHelpDirectory(dir.string());
});

BDD_STEP("the help folder also has {string}:", [](Context& ctx, const Args& a) {
    std::ofstream(std::filesystem::path(ctx.get<std::string>("helpDir")) / a.s(0)) << ctx.docString();
});

BDD_STEP("the help is loaded in {word}", [](Context& ctx, const Args& a) {
    Topics topics = haba::helpTopics(a.s(0));
    ctx.set<std::string>("helpFound", titles(topics, haba::searchHelp(topics, "")));
});
