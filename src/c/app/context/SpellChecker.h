// SpellChecker.h - spell checking of a text: which words are checked, the user's own words, and a cache
// in front of the system's checker (SpellEngine.h). Without a checker or dictionary it is off.
#pragma once
#include "SpellEngine.h"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace haba {

struct WordSpan {
    uint32_t start = 0, end = 0;  // bytes
};

// The words of a text worth checking: no numbers, identifiers, file names, addresses or CJK text.
std::vector<WordSpan> spellableWords(const std::string& text);

class SpellChecker {
public:
    // Own words are kept in `personalPath` (one per line).
    explicit SpellChecker(std::string personalPath);
    ~SpellChecker();
    SpellChecker(const SpellChecker&) = delete;
    SpellChecker& operator=(const SpellChecker&) = delete;

    // Dictionaries found on this computer, e.g. "en_US"; sorted.
    static std::vector<std::string> dictionaries();
    // The best dictionary for an interface language ("en", "de", ...), or "".
    static std::string dictionaryFor(const std::string& language, const std::vector<std::string>& available);

    bool load(const std::string& dictionary);  // "" turns checking off
    bool active() const { return engine_ != nullptr; }
    const std::string& dictionary() const { return name_; }
    const std::string& problem() const { return problem_; }  // why load() failed (translated)

    bool correct(const std::string& word);
    std::vector<WordSpan> check(const std::string& text);
    std::vector<std::string> suggest(const std::string& word, size_t max = 7);
    void addToDictionary(const std::string& word);
    void ignore(const std::string& word);  // until the editor closes
    uint64_t revision() const { return revision_; }  // changes when results may have changed

private:
    void forget();
    std::unique_ptr<SpellEngine> engine_;
    std::string name_, problem_, personalPath_;
    std::unordered_map<std::string, bool> cache_;
    std::vector<std::string> extra_;  // personal and ignored words
    uint64_t revision_ = 1;
};

}  // namespace haba
