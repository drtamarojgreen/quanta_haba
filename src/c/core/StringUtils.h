#ifndef STRING_UTILS_H
#define STRING_UTILS_H

#include <string>

namespace StringUtils {
    std::string escapeJson(const std::string& input);
    std::string unescapeJson(const std::string& input);

    // Index of the quote that ends the JSON string whose text starts at `start` (npos if there is none).
    size_t jsonStringEnd(const std::string& json, size_t start);
    bool ensureDirectoryExists(const std::string& path);
}

#endif
