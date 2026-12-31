#include <cstdlib>
#include <set>
#include <sstream>
#include <string>
#include "Help.h"
#include "I18n.h"
#include "Json.h"
#include "Settings.h"
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

namespace {
std::set<std::string> placeholders(const std::string& s) {
    std::set<std::string> out;
    for (size_t i = s.find('{'); i != std::string::npos; i = s.find('{', i + 1)) {
        size_t j = s.find('}', i);
        if (j == std::string::npos) break;
        out.insert(s.substr(i, j - i + 1));
    }
    return out;
}
}  // namespace

/**
 * @Card: i18n_catalog_verification
 * @Is catalog_languages == es fr de ja
 * @Results catalogs_share_message_ids, catalog_placeholders_preserved, catalogs_have_no_empty_translations,
 *          cpp_runtime_translation_operational, settings_round_trip_operational,
 *          help_topics_translated, help_menu_in_every_editor, help_shipped_by_installers
 */
void i18n_card(Card& card) {
    std::istringstream langs(card.fact("catalog_languages", "es fr de ja"));
    std::string code;
    std::set<std::string> reference;
    bool same = true, placeholdersOk = true, nonEmpty = true, first = true;
    while (langs >> code) {
        haba::json::Value v;
        std::string err;
        if (!haba::json::parse(readSource("src/p/locales/" + code + ".json"), v, &err)) {
            card.checkout("catalog_parse_error_" + code, err);
            same = false;
            continue;
        }
        std::set<std::string> ids;
        for (const auto& m : v.members) {
            if (!m.first.empty() && m.first[0] == '@') continue;
            ids.insert(m.first);
            if (m.second.str.empty()) nonEmpty = false;
            if (placeholders(m.first) != placeholders(m.second.str)) {
                placeholdersOk = false;
                card.checkout("placeholder_mismatch_" + code, m.first);
            }
        }
        card.measure("catalog_entries_" + code, static_cast<long long>(ids.size()));
        if (first) { reference = ids; first = false; }
        else if (ids != reference) same = false;
    }
    card.result("catalogs_share_message_ids", same && !reference.empty());
    card.result("catalog_placeholders_preserved", placeholdersOk);
    card.result("catalogs_have_no_empty_translations", nonEmpty);

    haba::setLocaleDirectory(repoPath("src/p/locales").string());
    haba::setLanguage("de");
    bool de = haba::tr("Select All") == "Alles auswählen";
    haba::setLanguage("ja");
    bool ja = haba::format(haba::tr("{count} objects selected"), {{"count", "3"}}).find("3") != std::string::npos &&
              haba::tr("Select All") != "Select All";
    haba::setLanguage("en");
    card.result("cpp_runtime_translation_operational", de && ja && haba::tr("Select All") == "Select All");

    fs::path dir = fs::temp_directory_path() / "sorrel_sdd_settings";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    fs::path file = dir / "settings.json";
    { std::ofstream(file) << "{\"theme\": \"greenhouse\", \"language\": \"en\", \"python_only\": 42}"; }
    haba::Settings s(file.string());
    s.load();
    s.setTheme("dark");
    s.setLanguage("fr");
    bool saved = s.save();
    haba::Settings back(file.string());
    back.load();
    std::ifstream in(file);
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    card.result("settings_round_trip_operational", saved && back.theme() == "dark" && back.language() == "fr" &&
                                                      contains(content, "python_only"));  // other tools' keys survive
    fs::remove_all(dir, ec);

    // Help ▸ Help Contents…: src/p/help/<code>.json, the same topics in every language.
    haba::setHelpDirectory(repoPath("src/p/help").string());
    std::vector<haba::HelpTopic> english = haba::helpTopics("en");
    bool helpSame = english.size() >= 8;
    std::istringstream helpLangs(card.fact("catalog_languages", "es fr de ja"));
    while (helpLangs >> code) {
        haba::json::Value v;
        bool parsed = haba::json::parse(readSource("src/p/help/" + code + ".json"), v) && v.get("topics");
        const haba::json::Value* topics = parsed ? v.get("topics") : nullptr;
        if (!topics || topics->items.size() != english.size()) { helpSame = false; continue; }
        for (size_t i = 0; i < english.size(); ++i) {
            const haba::json::Value* id = topics->items[i].get("id");
            const haba::json::Value* title = topics->items[i].get("title");
            if (!id || id->str != english[i].id || !title || title->str.empty()) helpSame = false;
        }
        const haba::json::Value* firstTitle = topics->items.empty() ? nullptr : topics->items[0].get("title");
        if (!firstTitle || firstTitle->str == english[0].title) helpSame = false;  // translated, not a copy ("Animation" may match)
    }
    card.measure("help_topics", static_cast<long long>(english.size()));
    card.result("help_topics_translated", helpSame);
    std::string native = readSource("src/c/editor/native/MainWindow.cpp"), win32 = readSource("src/c/editor/gui_editor.cpp"),
                python = readSources({"src/p/menu.py", "src/p/editor.py"});
    card.result("help_menu_in_every_editor",
                contains(native, "N_(\"Help Contents...\")") && contains(native, "KeyF1") &&
                    contains(win32, "\"Help Contents...\"") && contains(win32, "VK_F1") &&
                    contains(python, "tr(\"Help Contents...\")") && contains(python, "<F1>"));
    card.result("help_shipped_by_installers", contains(readSource("src/c/CMakeLists.txt"), "../p/help") &&
                                                   contains(readSource("scripts/install.sh"), "src/p/help") &&
                                                   contains(readSource("scripts/install.ps1"), "src/p/help"));
}

int main() {
    Card card("i18n.facts", "i18n");
    card.begin("i18n_catalog_verification");
    i18n_card(card);
    return card.exitCode();
}
