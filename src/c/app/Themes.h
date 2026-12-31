// Themes.h - colour palettes shared with the Python editor (generated from src/p/themes.py).
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace haba {

struct Theme {
    const char* key;
    const char* name;  // English display name (translate with tr())
    std::vector<std::pair<const char*, uint32_t>> colors;  // role -> 0xRRGGBB
};

const std::vector<Theme>& themes();
const char* defaultTheme();
bool isTheme(const std::string& key);
const Theme& theme(const std::string& key);  // unknown keys give the default theme

// Active theme (process-wide).
void setCurrentTheme(const std::string& key);
std::string currentTheme();
uint32_t color(const std::string& role);                        // active theme
uint32_t color(const std::string& themeKey, const std::string& role);

}  // namespace haba
