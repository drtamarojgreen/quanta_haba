#include "StringUtils.h"
#include <sstream>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace StringUtils {

std::string escapeJson(const std::string& input) {
    std::ostringstream ss;
    for (char c : input) {
        switch (c) {
            case '\"': ss << "\\\""; break;
            case '\\': ss << "\\\\"; break;
            case '\b': ss << "\\b"; break;
            case '\f': ss << "\\f"; break;
            case '\n': ss << "\\n"; break;
            case '\r': ss << "\\r"; break;
            case '\t': ss << "\\t"; break;
            default:
                if ('\x00' <= c && c <= '\x1f') {
                    const char* hex = "0123456789abcdef";
                    ss << "\\u00" << hex[c >> 4] << hex[c & 15];  // always four digits
                } else {
                    ss << c;
                }
        }
    }
    return ss.str();
}

// The four hexadecimal digits at `pos`, or -1.
static int hex4(const std::string& s, size_t pos) {
    if (pos + 4 > s.size()) return -1;
    int v = 0;
    for (size_t i = pos; i < pos + 4; ++i) {
        char c = s[i];
        int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (digit < 0) return -1;
        v = v * 16 + digit;
    }
    return v;
}

static void appendUtf8(std::string& out, int cp) {
    auto tail = [&](int shift) { out += static_cast<char>(0x80 | ((cp >> shift) & 0x3F)); };
    if (cp < 0x80) out += static_cast<char>(cp);
    else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); tail(0); }
    else if (cp < 0x10000) { out += static_cast<char>(0xE0 | (cp >> 12)); tail(6); tail(0); }
    else { out += static_cast<char>(0xF0 | (cp >> 18)); tail(12); tail(6); tail(0); }
}

size_t jsonStringEnd(const std::string& s, size_t start) {
    for (size_t i = start; i < s.size(); ++i) {
        if (s[i] == '\\') ++i;
        else if (s[i] == '"') return i;
    }
    return std::string::npos;
}

std::string unescapeJson(const std::string& input) {
    std::string out;
    for (size_t i = 0; i < input.length(); ++i) {
        if (input[i] == '\\' && i + 1 < input.length()) {
            switch (input[++i]) {
                case '\"': out += '\"'; break;
                case '\\': out += '\\'; break;
                case 'b':  out += '\b'; break;
                case 'f':  out += '\f'; break;
                case 'n':  out += '\n'; break;
                case 'r':  out += '\r'; break;
                case 't':  out += '\t'; break;
                case 'u': {
                    int cp = hex4(input, i + 1);
                    if (cp < 0) { out += 'u'; break; }
                    i += 4;
                    if (cp >= 0xD800 && cp < 0xE000) {  // half of a pair
                        int low = cp < 0xDC00 && input.compare(i + 1, 2, "\\u") == 0 ? hex4(input, i + 3) : -1;
                        if (low >= 0xDC00 && low < 0xE000) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                            i += 6;
                        } else {
                            cp = 0xFFFD;
                        }
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default:   out += input[i]; break;
            }
        } else {
            out += input[i];
        }
    }
    return out;
}

bool ensureDirectoryExists(const std::string& path) {
#ifdef _WIN32
    return CreateDirectoryA(path.c_str(), NULL) || ERROR_ALREADY_EXISTS == GetLastError();
#else
    return mkdir(path.c_str(), 0755) == 0 || errno == EEXIST;
#endif
}

}
