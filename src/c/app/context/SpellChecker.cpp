#include "SpellChecker.h"
#include <algorithm>
#include <filesystem>
#include <fstream>

namespace haba {

namespace fs = std::filesystem;

namespace {

uint32_t decode(const std::string& s, size_t& i) {
    unsigned char c = static_cast<unsigned char>(s[i++]);
    int more = c < 0xC0 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
    uint32_t cp = more == 0 ? c : c & (0x3Fu >> more);
    for (; more > 0 && i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80; --more, ++i)
        cp = (cp << 6) | (static_cast<unsigned char>(s[i]) & 0x3Fu);
    return cp;
}

bool isLetter(uint32_t c) {
    if (c < 0x80) return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    if (c < 0xC0) return c == 0xAA || c == 0xB5 || c == 0xBA;
    if (c == 0xD7 || c == 0xF7) return false;
    return c < 0x2000 || (c >= 0x2C00 && c < 0x2E00) || (c >= 0xA640 && c < 0xD7B0) || (c >= 0xFB00 && c < 0xFF00);
}
bool isCjk(uint32_t c) { return (c >= 0x2E80 && c < 0xA4D0) || (c >= 0xF900 && c < 0xFB00) || (c >= 0xFF00 && c < 0xFFF0) || c >= 0x20000; }
bool isApostrophe(uint32_t c) { return c == '\'' || c == 0x2019; }
bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v' || c == '\0'; }

std::string plainApostrophes(std::string w) {
    for (size_t i; (i = w.find("\xE2\x80\x99")) != std::string::npos;) w.replace(i, 3, "'");
    return w;
}

}  // namespace

std::vector<WordSpan> spellableWords(const std::string& s) {
    std::vector<WordSpan> out;
    for (size_t pos = 0; pos < s.size();) {
        if (isSpace(s[pos])) { ++pos; continue; }
        size_t end = pos;
        bool skip = false;
        for (; end < s.size() && !isSpace(s[end]); ++end) {
            char c = s[end];
            if (c == '_' || c == '@' || c == '\\') skip = true;
            if (c == ':' && s.compare(end, 3, "://") == 0) skip = true;
            // a.b and a/b/c are file names; "and/or" is not
            if (end > pos && end + 1 < s.size()) {
                bool between = isLetter(static_cast<unsigned char>(s[end - 1])) && isLetter(static_cast<unsigned char>(s[end + 1]));
                if (c == '.' && between) skip = true;
            }
            if (c == '/' && end == pos) skip = true;
        }
        if (skip) { pos = end; continue; }
        for (size_t i = pos; i < end;) {
            size_t start = i, letters = 0;
            bool bad = start > pos && s[start - 1] >= '0' && s[start - 1] <= '9', cjk = false;
            size_t wordEnd = start;
            while (i < end) {
                size_t at = i;
                uint32_t c = decode(s, i);
                if (isCjk(c)) cjk = true;
                else if (isApostrophe(c) && letters > 0) continue;  // kept only when a letter follows
                else if (!isLetter(c) && c != 0xAD) {
                    if (c >= '0' && c <= '9' && wordEnd == at) bad = true;
                    break;
                }
                ++letters;
                wordEnd = i;
            }
            if (letters > 1 && !bad && !cjk) out.push_back({static_cast<uint32_t>(start), static_cast<uint32_t>(wordEnd)});
        }
        pos = end;
    }
    return out;
}

SpellChecker::SpellChecker(std::string personalPath) : personalPath_(std::move(personalPath)) {
    std::ifstream f(fs::u8path(personalPath_));
    for (std::string w; std::getline(f, w);) if (!w.empty()) extra_.push_back(w);
    forget();
}

SpellChecker::~SpellChecker() = default;

void SpellChecker::forget() {
    cache_.clear();
    for (const auto& w : extra_) cache_[w] = true;
    ++revision_;
}

std::vector<std::string> SpellChecker::dictionaries() { return spellDictionaries(); }

std::string SpellChecker::dictionaryFor(const std::string& language, const std::vector<std::string>& available) {
    auto has = [&](const std::string& n) { return std::find(available.begin(), available.end(), n) != available.end(); };
    std::string locale = systemLocale();  // the system's variant of the language, e.g. en_GB
    if (locale.rfind(language + "_", 0) == 0 && has(locale)) return locale;
    std::string region = language;
    for (char& c : region) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    for (const std::string& n : {language == "en" ? std::string("en_US") : language + "_" + region, language})
        if (has(n)) return n;
    for (const auto& n : available) if (n.rfind(language + "_", 0) == 0) return n;
    return "";
}

bool SpellChecker::load(const std::string& dictionary) {
    engine_.reset();
    name_.clear();
    problem_.clear();
    forget();
    if (dictionary.empty()) return true;
    engine_ = openSpellEngine(dictionary, problem_);
    if (engine_) name_ = dictionary;
    return engine_ != nullptr;
}

bool SpellChecker::correct(const std::string& original) {
    if (!engine_) return true;
    std::string word = plainApostrophes(original);
    auto it = cache_.find(word);
    if (it != cache_.end()) return it->second;
    if (cache_.size() > 20000) { uint64_t r = revision_; forget(); revision_ = r; }
    bool ok = engine_->correct(word);
    cache_[word] = ok;
    return ok;
}

std::vector<WordSpan> SpellChecker::check(const std::string& text) {
    std::vector<WordSpan> out;
    if (!engine_) return out;
    for (const WordSpan& w : spellableWords(text))
        if (!correct(text.substr(w.start, w.end - w.start))) out.push_back(w);
    return out;
}

std::vector<std::string> SpellChecker::suggest(const std::string& word, size_t max) {
    return engine_ ? engine_->suggest(plainApostrophes(word), max) : std::vector<std::string>();
}

void SpellChecker::addToDictionary(const std::string& word) {
    std::string w = plainApostrophes(word);
    ignore(w);
    std::error_code ec;
    fs::create_directories(fs::u8path(personalPath_).parent_path(), ec);
    std::ofstream(fs::u8path(personalPath_), std::ios::app) << w << "\n";
}

void SpellChecker::ignore(const std::string& word) {
    extra_.push_back(plainApostrophes(word));
    forget();
}

}  // namespace haba
