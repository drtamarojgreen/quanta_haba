// I18n.h - translations for the C++ editor, sharing src/p/locales/*.json with the Python editor.
//
// UI code wraps English source text in tr("..."); N_("...") marks text translated later.
// Missing entries fall back to English. Placeholders use {name} and are filled with format().
#pragma once
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#define N_(text) (text)

namespace haba {

struct LanguageInfo {
    const char* code;
    const char* nativeName;  // UTF-8
};

const std::vector<LanguageInfo>& languages();
bool isLanguage(const std::string& code);
const char* defaultLanguage();

// Directory containing <code>.json catalogs. Auto-detected on first use; may be overridden.
void setLocaleDirectory(const std::string& dir);
std::string localeDirectory();
// Candidate directories searched relative to an executable directory.
std::vector<std::string> localeSearchPath(const std::string& exeDir);

// Activates a language; unknown codes (or missing catalogs) fall back to English. Returns the active code.
std::string setLanguage(const std::string& code);
std::string currentLanguage();
std::string tr(const std::string& english);
std::string detectSystemLanguage();

// Replaces {key} placeholders: format(tr("Saved {name}"), {{"name", path}}).
std::string format(const std::string& tmpl, std::initializer_list<std::pair<const char*, std::string>> args);

}  // namespace haba
