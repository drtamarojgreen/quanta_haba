// Help.h - help topics shown by Help ▸ Help Contents… in the C++ editors.
//
// Topics live in src/p/help/<language>.json (shared with the Python editor), next to the locale
// catalogs: the help directory is "<parent of localeDirectory()>/help" unless overridden.
// Each file is {"topics": [{"id", "title", "body"}]}; body lines starting with "## " are
// subheadings. Missing languages and missing topics fall back to English.
#pragma once
#include <string>
#include <vector>

namespace haba {

struct HelpTopic {
    std::string id;
    std::string title;
    std::string body;
};

void setHelpDirectory(const std::string& dir);
std::string helpDirectory();

// Topics for a language in file order (English topics fill any the translation lacks).
std::vector<HelpTopic> helpTopics(const std::string& language);
// Topics for the current UI language.
std::vector<HelpTopic> helpTopics();

// Indices of the topics whose title or body contains every word of the query
// (case-insensitive for ASCII). An empty query matches every topic.
std::vector<size_t> searchHelp(const std::vector<HelpTopic>& topics, const std::string& query);
// Index of a topic id, or -1.
int findHelpTopic(const std::vector<HelpTopic>& topics, const std::string& id);

// Topic ids opened by the menu items.
inline const char* helpShortcutsTopic() { return "shortcuts"; }
inline const char* helpGraphicsTopic() { return "modeling"; }

}  // namespace haba
