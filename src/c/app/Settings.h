// Settings.h - user preferences shared with the Python editor (~/.quanta_haba/settings.json).
#pragma once
#include <string>
#include <utility>
#include <vector>

namespace haba {

// Lists kept as one setting, separated by spaces.
std::string joinWords(const std::vector<std::string>& words);
std::vector<std::string> splitWords(const std::string& text);

std::string configDirectory();  // QUANTA_HABA_CONFIG_DIR or <home>/.quanta_haba

class Settings {
public:
    explicit Settings(const std::string& path = std::string());
    const std::string& path() const { return path_; }

    std::string theme() const;     // always a valid theme key
    std::string language() const;  // always a valid language code
    void setTheme(const std::string& key);
    void setLanguage(const std::string& code);

    // Other preferences (text), "" when not set.
    std::string value(const std::string& key) const;
    void setValue(const std::string& key, const std::string& text);

    bool load();
    bool save() const;  // atomic; preserves keys written by other tools

private:
    std::string path_;
    std::string theme_;
    std::string language_;
    std::vector<std::pair<std::string, std::string>> otherRaw_;  // unknown keys, raw JSON values
};

}  // namespace haba
