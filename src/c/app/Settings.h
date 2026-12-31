// Settings.h - user preferences shared with the Python editor (~/.quanta_haba/settings.json).
#pragma once
#include <string>
#include <utility>
#include <vector>

namespace haba {

std::string configDirectory();  // QUANTA_HABA_CONFIG_DIR or <home>/.quanta_haba

class Settings {
public:
    explicit Settings(const std::string& path = std::string());
    const std::string& path() const { return path_; }

    std::string theme() const;     // always a valid theme key
    std::string language() const;  // always a valid language code
    void setTheme(const std::string& key);
    void setLanguage(const std::string& code);

    bool load();
    bool save() const;  // atomic; preserves keys written by other tools

private:
    std::string path_;
    std::string theme_;
    std::string language_;
    std::vector<std::pair<std::string, std::string>> otherRaw_;  // unknown keys, raw JSON values
};

}  // namespace haba
