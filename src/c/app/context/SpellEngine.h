// SpellEngine.h - the spelling checker of the system: Hunspell (SpellHunspell.cpp), or the one built into
// Windows (SpellWindows.cpp).
#pragma once
#include <memory>
#include <string>
#include <vector>

namespace haba {

class SpellEngine {
public:
    virtual ~SpellEngine() = default;
    virtual bool correct(const std::string& word) = 0;  // UTF-8
    virtual std::vector<std::string> suggest(const std::string& word, size_t max) = 0;
};

std::vector<std::string> spellDictionaries();  // names like "en_US", sorted
std::unique_ptr<SpellEngine> openSpellEngine(const std::string& dictionary, std::string& problem);  // problem: translated
std::string systemLocale();                    // like "en_GB", or ""

}  // namespace haba
