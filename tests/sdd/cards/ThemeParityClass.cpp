#include <map>
#include <regex>
#include <sstream>
#include <string>
#include "Themes.h"
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

/**
 * @Card: theme_parity_verification
 * @Is theme_keys_match == true
 * @Results theme_keys_match, theme_colours_match, default_theme_matches
 * Parses the THEMES dictionary in src/p/themes.py and compares every colour role with the
 * C++ palette table, so an edit to one side without regenerating the other is caught.
 */
void theme_parity_card(Card& card) {
    std::string py = readSource("src/p/themes.py");
    std::map<std::string, std::map<std::string, unsigned>> pyThemes;
    std::istringstream lines(py.substr(py.find("THEMES = {")));
    std::string line, current;
    std::regex themeRe(R"re(^    "([a-z_]+)": \{)re"), roleRe(R"re("([a-z_]+)": "#([0-9a-fA-F]{6})")re");
    while (std::getline(lines, line)) {
        if (line == "}") break;
        std::smatch m;
        if (std::regex_search(line, m, themeRe)) { current = m[1]; continue; }
        for (auto it = std::sregex_iterator(line.begin(), line.end(), roleRe); it != std::sregex_iterator(); ++it)
            pyThemes[current][(*it)[1]] = static_cast<unsigned>(std::stoul((*it)[2], nullptr, 16));
    }
    card.measure("python_theme_count", static_cast<long long>(pyThemes.size()));
    card.measure("cpp_theme_count", static_cast<long long>(haba::themes().size()));
    bool keys = pyThemes.size() == haba::themes().size(), colours = true;
    long long compared = 0;
    for (const auto& t : haba::themes()) {
        auto it = pyThemes.find(t.key);
        if (it == pyThemes.end()) { keys = false; continue; }
        if (it->second.size() != t.colors.size()) colours = false;
        for (const auto& c : t.colors) {
            ++compared;
            auto r = it->second.find(c.first);
            if (r == it->second.end() || r->second != c.second) {
                colours = false;
                card.checkout("theme_colour_mismatch", std::string(t.key) + "." + c.first);
            }
        }
    }
    card.measure("theme_colours_compared", compared);
    card.result("theme_keys_match", keys);
    card.result("theme_colours_match", colours && compared > 0);
    card.result("default_theme_matches", contains(py, std::string("DEFAULT_THEME = \"") + haba::defaultTheme() + "\""));
}

int main() {
    Card card("theme_parity.facts", "theme_parity");
    card.begin("theme_parity_verification");
    theme_parity_card(card);
    return card.exitCode();
}
