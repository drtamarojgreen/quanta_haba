#include "ConfigManager.h"
#include "StringUtils.h"
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include <sys/stat.h>

#ifdef _WIN32
#include <shlobj.h>
#endif

// Anonymous namespace for helper functions
namespace {
    // JSON string escaping: values such as client secrets or URLs may contain quotes,
    // backslashes or control characters, which previously produced an unreadable file.
    std::string jsonEscape(const std::string& s) {
        std::string out;
        for (unsigned char c : s) {
            switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (c < 0x20) {
                        const char* hex = "0123456789abcdef";
                        out += "\\u00";
                        out += hex[c >> 4];
                        out += hex[c & 15];
                    } else {
                        out += static_cast<char>(c);
                    }
            }
        }
        return out;
    }

    // Index of the closing quote of a string whose contents start at `start` (npos if none).
    size_t findStringEnd(const std::string& s, size_t start) {
        for (size_t i = start; i < s.size(); ++i) {
            if (s[i] == '\\') { ++i; continue; }
            if (s[i] == '"') return i;
        }
        return std::string::npos;
    }

    void appendUtf8(std::string& out, unsigned cp) {
        if (cp < 0x80) out += static_cast<char>(cp);
        else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
        else {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    std::string jsonUnescape(const std::string& raw) {
        std::string out;
        for (size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] != '\\' || i + 1 >= raw.size()) { out += raw[i]; continue; }
            char e = raw[++i];
            switch (e) {
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'u':
                    if (i + 4 < raw.size()) {
                        appendUtf8(out, static_cast<unsigned>(std::stoul(raw.substr(i + 1, 4), nullptr, 16)));
                        i += 4;
                    }
                    break;
                default: out += e;  // \" \\ \/
            }
        }
        return out;
    }

    // Helper to extract a string value for a given key from a JSON object block.
    std::string extractJsonString(const std::string& block, const std::string& key) {
        std::string search_key = "\"" + key + "\": \"";
        size_t start_pos = block.find(search_key);
        if (start_pos == std::string::npos) return "";
        start_pos += search_key.length();
        size_t end_pos = findStringEnd(block, start_pos);
        if (end_pos == std::string::npos) return "";
        return jsonUnescape(block.substr(start_pos, end_pos - start_pos));
    }

    // Helper to extract a boolean value.
    bool extractJsonBool(const std::string& block, const std::string& key) {
        std::string search_key = "\"" + key + "\": ";
        size_t start_pos = block.find(search_key);
        if (start_pos == std::string::npos) return false;
        start_pos += search_key.length();
        return block.substr(start_pos, 4) == "true";
    }

    // Helper to extract a string array for scopes.
    std::vector<std::string> extractJsonScopes(const std::string& block) {
        std::vector<std::string> scopes;
        std::string search_key = "\"scopes\": [";
        size_t start_pos = block.find(search_key);
        if (start_pos == std::string::npos) return scopes;
        start_pos += search_key.length();
        size_t end_pos = block.find("]", start_pos);
        if (end_pos == std::string::npos) return scopes;

        std::string scope_block = block.substr(start_pos, end_pos - start_pos);
        size_t current_pos = 0;
        while(current_pos < scope_block.length()) {
            size_t scope_start = scope_block.find('"', current_pos);
            if (scope_start == std::string::npos) break;
            scope_start++;
            size_t scope_end = findStringEnd(scope_block, scope_start);
            if (scope_end == std::string::npos) break;
            scopes.push_back(jsonUnescape(scope_block.substr(scope_start, scope_end - scope_start)));
            current_pos = scope_end + 1;
        }
        return scopes;
    }
}

ConfigManager::ConfigManager() {
    loadConfigurations();
}

std::string ConfigManager::getConfigFilePath() {
    // Porting to local haba/ directory as requested
    return "haba/oauth_profiles.json";
}

bool ConfigManager::loadConfigurations() {
    std::string filePath = getConfigFilePath();
    std::ifstream configFile(filePath);
    if (!configFile.is_open()) {
        return false;
    }

    std::string content((std::istreambuf_iterator<char>(configFile)), std::istreambuf_iterator<char>());
    configurations.clear();

    size_t current_pos = 0;
    while(true) {
        size_t profile_key_start = content.find('"', current_pos);
        if (profile_key_start == std::string::npos) break;
        profile_key_start++;
        size_t profile_key_end = findStringEnd(content, profile_key_start);
        if (profile_key_end == std::string::npos) break;

        std::string profileName = jsonUnescape(content.substr(profile_key_start, profile_key_end - profile_key_start));

        size_t block_start = content.find('{', profile_key_end);
        if (block_start == std::string::npos) break;

        // Find the matching closing brace for this profile
        int brace_level = 1;
        size_t block_end = block_start + 1;
        while(block_end < content.length() && brace_level > 0) {
            if (content[block_end] == '"') {  // braces inside string values do not count
                size_t end = findStringEnd(content, block_end + 1);
                if (end == std::string::npos) break;
                block_end = end + 1;
                continue;
            }
            if (content[block_end] == '{') brace_level++;
            if (content[block_end] == '}') brace_level--;
            block_end++;
        }
        if (brace_level != 0) break; // Malformed JSON

        std::string profile_block = content.substr(block_start, block_end - block_start);

        OAuthConfig config;
        config.provider_name = extractJsonString(profile_block, "provider_name");
        config.client_id = extractJsonString(profile_block, "client_id");
        config.client_secret = extractJsonString(profile_block, "client_secret");
        config.authorization_url = extractJsonString(profile_block, "authorization_url");
        config.token_url = extractJsonString(profile_block, "token_url");
        config.api_base_url = extractJsonString(profile_block, "api_base_url");
        config.redirect_uri = extractJsonString(profile_block, "redirect_uri");
        config.use_pkce = extractJsonBool(profile_block, "use_pkce");
        config.scopes = extractJsonScopes(profile_block);

        configurations[profileName] = config;
        current_pos = block_end;
    }
    return true;
}

bool ConfigManager::saveConfigurations() {
    std::string filePath = getConfigFilePath();
    std::ofstream configFile(filePath);
    if (!configFile.is_open()) {
        return false;
    }

    configFile << "{\n";
    bool firstProfile = true;
    for (const auto& pair : configurations) {
        if (!firstProfile) {
            configFile << ",\n";
        }
        configFile << "  \"" << jsonEscape(pair.first) << "\": {\n";
        configFile << "    \"provider_name\": \"" << jsonEscape(pair.second.provider_name) << "\",\n";
        configFile << "    \"client_id\": \"" << jsonEscape(pair.second.client_id) << "\",\n";
        configFile << "    \"client_secret\": \"" << jsonEscape(pair.second.client_secret) << "\",\n";
        configFile << "    \"authorization_url\": \"" << jsonEscape(pair.second.authorization_url) << "\",\n";
        configFile << "    \"token_url\": \"" << jsonEscape(pair.second.token_url) << "\",\n";
        configFile << "    \"api_base_url\": \"" << jsonEscape(pair.second.api_base_url) << "\",\n";
        configFile << "    \"redirect_uri\": \"" << jsonEscape(pair.second.redirect_uri) << "\",\n";
        configFile << "    \"use_pkce\": " << (pair.second.use_pkce ? "true" : "false") << ",\n";
        configFile << "    \"scopes\": [";
        bool firstScope = true;
        for (const auto& scope : pair.second.scopes) {
            if (!firstScope) {
                configFile << ", ";
            }
            configFile << "\"" << jsonEscape(scope) << "\"";
            firstScope = false;
        }
        configFile << "]\n";
        configFile << "  }";
        firstProfile = false;
    }
    configFile << "\n}\n";
    return true;
}

OAuthConfig ConfigManager::getConfiguration(const std::string& profileName) {
    if (configurations.count(profileName)) {
        return configurations[profileName];
    }
    return OAuthConfig{};
}

std::vector<std::string> ConfigManager::getProfileNames() {
    std::vector<std::string> names;
    for (const auto& pair : configurations) {
        names.push_back(pair.first);
    }
    return names;
}

bool ConfigManager::saveConfiguration(const std::string& profileName, const OAuthConfig& config) {
    StringUtils::ensureDirectoryExists("haba");
    configurations[profileName] = config;
    return saveConfigurations();
}

bool ConfigManager::deleteConfiguration(const std::string& profileName) {
    if (configurations.erase(profileName) > 0) {
        return saveConfigurations();
    }
    return false;
}
