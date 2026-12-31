#include "Help.h"
#include "I18n.h"
#include "Json.h"
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

namespace haba {

namespace {
std::mutex g_helpMutex;
std::string g_helpDir;
bool g_helpDirSet = false;

std::string readText(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::vector<HelpTopic> loadFile(const std::string& dir, const std::string& language) {
    std::vector<HelpTopic> out;
    if (dir.empty()) return out;
    json::Value root;
    std::string text = readText(std::filesystem::u8path(dir) / (language + ".json"));
    if (text.empty() || !json::parse(text, root) || root.type != json::Value::Object) return out;
    const json::Value* topics = root.get("topics");
    if (!topics || topics->type != json::Value::Array) return out;
    for (const auto& t : topics->items) {
        const json::Value* id = t.get("id");
        const json::Value* title = t.get("title");
        const json::Value* body = t.get("body");
        if (!id || id->type != json::Value::String || id->str.empty()) continue;
        HelpTopic topic;
        topic.id = id->str;
        topic.title = title && title->type == json::Value::String ? title->str : id->str;
        topic.body = body && body->type == json::Value::String ? body->str : std::string();
        out.push_back(std::move(topic));
    }
    return out;
}

std::string lowerAscii(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}
}  // namespace

void setHelpDirectory(const std::string& dir) {
    std::lock_guard<std::mutex> lock(g_helpMutex);
    g_helpDir = dir;
    g_helpDirSet = true;
}

std::string helpDirectory() {
    {
        std::lock_guard<std::mutex> lock(g_helpMutex);
        if (g_helpDirSet) return g_helpDir;
    }
    std::string locales = localeDirectory();
    std::string dir;
    if (!locales.empty()) {
        std::error_code ec;
        auto candidate = std::filesystem::u8path(locales).parent_path() / "help";
        if (std::filesystem::exists(candidate / "en.json", ec)) dir = candidate.u8string();
    }
    std::lock_guard<std::mutex> lock(g_helpMutex);
    if (!g_helpDirSet) { g_helpDir = dir; g_helpDirSet = !dir.empty(); }
    return dir;
}

std::vector<HelpTopic> helpTopics(const std::string& language) {
    std::string dir = helpDirectory();
    std::vector<HelpTopic> english = loadFile(dir, "en");
    if (language.empty() || language == "en") return english;
    std::vector<HelpTopic> translated = loadFile(dir, language);
    if (translated.empty()) return english;
    for (const auto& e : english)  // keep every English topic reachable
        if (findHelpTopic(translated, e.id) < 0) translated.push_back(e);
    return translated;
}

std::vector<HelpTopic> helpTopics() { return helpTopics(currentLanguage()); }

std::vector<size_t> searchHelp(const std::vector<HelpTopic>& topics, const std::string& query) {
    std::vector<std::string> words;
    std::istringstream in(lowerAscii(query));
    for (std::string w; in >> w;) words.push_back(w);
    std::vector<size_t> hits;
    for (size_t i = 0; i < topics.size(); ++i) {
        std::string text = lowerAscii(topics[i].title + "\n" + topics[i].body);
        bool all = true;
        for (const auto& w : words) if (text.find(w) == std::string::npos) { all = false; break; }
        if (all) hits.push_back(i);
    }
    return hits;
}

int findHelpTopic(const std::vector<HelpTopic>& topics, const std::string& id) {
    for (size_t i = 0; i < topics.size(); ++i) if (topics[i].id == id) return static_cast<int>(i);
    return -1;
}

}  // namespace haba
