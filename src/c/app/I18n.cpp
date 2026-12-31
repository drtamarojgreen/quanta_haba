#include "I18n.h"
#include "Json.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#endif

namespace haba {

namespace {
std::mutex g_mutex;
std::map<std::string, std::string> g_catalog;
std::string g_language = "en";
std::string g_localeDir;
bool g_localeDirSet = false;

std::string readFile(const std::string& path) {
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::string envOr(const char* name) {
    const char* v = std::getenv(name);
    return v ? v : "";
}
}  // namespace

const std::vector<LanguageInfo>& languages() {
    static const std::vector<LanguageInfo> list = {
        {"en", "English"}, {"es", "Espa\xC3\xB1ol"}, {"fr", "Fran\xC3\xA7" "ais"}, {"de", "Deutsch"},
        {"ja", "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E"},
    };
    return list;
}

bool isLanguage(const std::string& code) {
    for (const auto& l : languages()) if (code == l.code) return true;
    return false;
}

const char* defaultLanguage() { return "en"; }

std::vector<std::string> localeSearchPath(const std::string& exeDir) {
    namespace fs = std::filesystem;
    std::vector<std::string> out;
    std::string env = envOr("HABA_LOCALE_DIR");
    if (!env.empty()) out.push_back(env);
    if (!exeDir.empty()) {
        fs::path e = fs::u8path(exeDir);
        for (const fs::path& rel : {fs::path("locales"), fs::path("..") / "locales", fs::path("..") / "share" / "quanta-haba" / "locales",
                                    fs::path("..") / "Resources" / "locales",  // macOS bundle
                                    fs::path("..") / ".." / "p" / "locales",
                                    fs::path("..") / ".." / ".." / "src" / "p" / "locales"})
            out.push_back((e / rel).lexically_normal().u8string());
    }
    out.push_back("locales");
    out.push_back((fs::path("src") / "p" / "locales").u8string());
    return out;
}

void setLocaleDirectory(const std::string& dir) {
    std::lock_guard<std::mutex> lk(g_mutex);
    g_localeDir = dir;
    g_localeDirSet = true;
}

std::string localeDirectory() {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_localeDirSet) {
        for (const auto& d : localeSearchPath("")) {
            std::error_code ec;
            if (std::filesystem::exists(std::filesystem::u8path(d) / "es.json", ec)) { g_localeDir = d; break; }
        }
        g_localeDirSet = true;
    }
    return g_localeDir;
}

std::string setLanguage(const std::string& requested) {
    std::string code = isLanguage(requested) ? requested : defaultLanguage();
    std::map<std::string, std::string> catalog;
    if (code != defaultLanguage()) {
        std::string dir = localeDirectory();
        json::Value root;
        std::string text = dir.empty() ? std::string() : readFile((std::filesystem::u8path(dir) / (code + ".json")).u8string());
        if (!text.empty() && json::parse(text, root) && root.type == json::Value::Object) {
            for (const auto& m : root.members)
                if (m.second.type == json::Value::String && !m.second.str.empty() && !m.first.empty() && m.first[0] != '@')
                    catalog[m.first] = m.second.str;
        }
        // A language without a readable catalog behaves like English but keeps its code.
    }
    std::lock_guard<std::mutex> lk(g_mutex);
    g_catalog.swap(catalog);
    g_language = code;
    return code;
}

std::string currentLanguage() {
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_language;
}

std::string tr(const std::string& english) {
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_catalog.find(english);
    return it == g_catalog.end() ? english : it->second;
}

std::string detectSystemLanguage() {
    std::vector<std::string> candidates;
    for (const char* v : {"LANGUAGE", "LC_ALL", "LC_MESSAGES", "LANG"}) candidates.push_back(envOr(v));
#ifdef _WIN32
    wchar_t name[LOCALE_NAME_MAX_LENGTH] = {0};
    if (GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH) > 0) {
        std::string n;
        for (wchar_t* c = name; *c; ++c) n += static_cast<char>(*c < 128 ? *c : '?');
        candidates.push_back(n);  // e.g. "ja-JP"
    }
#endif
    for (const auto& value : candidates) {
        std::stringstream parts(value);
        std::string part;
        while (std::getline(parts, part, ':')) {
            std::string code;
            for (char c : part) {
                if (c == '.' || c == '_' || c == '-' || c == '@') break;
                code += static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
            }
            if (isLanguage(code)) return code;
        }
    }
    return defaultLanguage();
}

std::string format(const std::string& tmpl, std::initializer_list<std::pair<const char*, std::string>> args) {
    std::string out;
    out.reserve(tmpl.size() + 16);
    for (size_t i = 0; i < tmpl.size(); ++i) {
        if (tmpl[i] == '{') {
            size_t close = tmpl.find('}', i);
            if (close != std::string::npos) {
                std::string key = tmpl.substr(i + 1, close - i - 1);
                bool replaced = false;
                for (const auto& a : args)
                    if (key == a.first) { out += a.second; replaced = true; break; }
                if (replaced) { i = close; continue; }
            }
        }
        out += tmpl[i];
    }
    return out;
}

}  // namespace haba
