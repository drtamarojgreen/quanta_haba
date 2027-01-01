#include "Settings.h"
#include "I18n.h"
#include "Json.h"
#include "Themes.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace haba {

namespace fs = std::filesystem;

std::string joinWords(const std::vector<std::string>& words) {
    std::string out;
    for (const auto& w : words) out += (out.empty() ? "" : " ") + w;
    return out;
}

std::vector<std::string> splitWords(const std::string& text) {
    std::istringstream in(text);
    std::vector<std::string> out;
    for (std::string w; in >> w;) out.push_back(w);
    return out;
}

std::string configDirectory() {
    if (const char* d = std::getenv("QUANTA_HABA_CONFIG_DIR"))
        if (*d) return d;
    const char* home = nullptr;
#ifdef _WIN32
    home = std::getenv("USERPROFILE");  // matches Python's os.path.expanduser("~") on Windows
#endif
    if (!home || !*home) home = std::getenv("HOME");
    if (!home || !*home) home = ".";
    return (fs::u8path(home) / ".quanta_haba").u8string();
}

Settings::Settings(const std::string& path)
    : path_(path.empty() ? (fs::u8path(configDirectory()) / "settings.json").u8string() : path),
      theme_(defaultTheme()),
      language_(detectSystemLanguage()) {
    load();
}

std::string Settings::theme() const { return isTheme(theme_) ? theme_ : defaultTheme(); }
std::string Settings::language() const { return isLanguage(language_) ? language_ : defaultLanguage(); }
void Settings::setTheme(const std::string& key) { theme_ = isTheme(key) ? key : defaultTheme(); }
void Settings::setLanguage(const std::string& code) { language_ = isLanguage(code) ? code : defaultLanguage(); }

std::string Settings::value(const std::string& key) const {
    for (const auto& kv : otherRaw_) {
        json::Value v;
        if (kv.first == key && json::parse(kv.second, v) && v.type == json::Value::String) return v.str;
    }
    return "";
}

void Settings::setValue(const std::string& key, const std::string& text) {
    for (auto& kv : otherRaw_) if (kv.first == key) { kv.second = json::quote(text); return; }
    otherRaw_.emplace_back(key, json::quote(text));
}

bool Settings::load() {
    std::ifstream f(fs::u8path(path_), std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    json::Value root;
    if (!json::parse(ss.str(), root) || root.type != json::Value::Object) return false;
    otherRaw_.clear();
    for (const auto& m : root.members) {
        if (m.first == "theme" && m.second.type == json::Value::String) theme_ = m.second.str;
        else if (m.first == "language" && m.second.type == json::Value::String) language_ = m.second.str;
        else if (m.first != "theme" && m.first != "language") otherRaw_.emplace_back(m.first, m.second.raw);
    }
    return true;
}

bool Settings::save() const {
    std::error_code ec;
    fs::path p = fs::u8path(path_);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    std::ostringstream o;
    o << "{\n  \"theme\": " << json::quote(theme()) << ",\n  \"language\": " << json::quote(language());
    for (const auto& kv : otherRaw_) o << ",\n  " << json::quote(kv.first) << ": " << kv.second;
    o << "\n}\n";
    fs::path tmp = p;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << o.str();
        if (!f) return false;
    }
    fs::rename(tmp, p, ec);
    if (ec) {
        fs::remove(p, ec);
        fs::rename(tmp, p, ec);
    }
    return !ec;
}

}  // namespace haba
