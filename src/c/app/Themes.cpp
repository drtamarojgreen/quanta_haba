#include "Themes.h"
#include <atomic>
#include <cstring>

namespace haba {

const std::vector<Theme>& themes() {
    static const std::vector<Theme> list = {
#include "ThemeTable.inc"
    };
    return list;
}

const char* defaultTheme() { return "greenhouse"; }

bool isTheme(const std::string& key) {
    for (const auto& t : themes()) if (key == t.key) return true;
    return false;
}

const Theme& theme(const std::string& key) {
    for (const auto& t : themes()) if (key == t.key) return t;
    return themes().front();
}

namespace {
std::atomic<size_t> g_current{0};
}

void setCurrentTheme(const std::string& key) {
    const auto& list = themes();
    for (size_t i = 0; i < list.size(); ++i)
        if (key == list[i].key) { g_current = i; return; }
    g_current = 0;
}

std::string currentTheme() { return themes()[g_current.load()].key; }

uint32_t color(const std::string& themeKey, const std::string& role) {
    for (const auto& c : theme(themeKey).colors)
        if (role == c.first) return c.second;
    return 0xff00ff;  // loud fallback for typos
}

uint32_t color(const std::string& role) { return color(currentTheme(), role); }

}  // namespace haba
