#include "Json.h"
#include <cstdlib>

namespace haba {
namespace json {

namespace {

struct Parser {
    const std::string& s;
    size_t p = 0;
    std::string err;

    void ws() { while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\n' || s[p] == '\r')) ++p; }
    bool fail(const std::string& m) { if (err.empty()) err = m + " at offset " + std::to_string(p); return false; }

    static void appendUtf8(std::string& o, unsigned cp) {
        if (cp < 0x80) o += static_cast<char>(cp);
        else if (cp < 0x800) { o += static_cast<char>(0xC0 | (cp >> 6)); o += static_cast<char>(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) {
            o += static_cast<char>(0xE0 | (cp >> 12)); o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            o += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            o += static_cast<char>(0xF0 | (cp >> 18)); o += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); o += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    bool hex4(unsigned& v) {
        if (p + 4 > s.size()) return fail("truncated \\u escape");
        v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = s[p++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= unsigned(c - '0');
            else if (c >= 'a' && c <= 'f') v |= unsigned(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= unsigned(c - 'A' + 10);
            else return fail("bad \\u escape");
        }
        return true;
    }

    bool string(std::string& out) {
        if (p >= s.size() || s[p] != '"') return fail("expected string");
        ++p;
        out.clear();
        while (p < s.size()) {
            char c = s[p++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return fail("control character in string");
            if (c != '\\') { out += c; continue; }
            if (p >= s.size()) break;
            char e = s[p++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    unsigned cp;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF && p + 6 <= s.size() && s[p] == '\\' && s[p + 1] == 'u') {
                        p += 2;
                        unsigned lo;
                        if (!hex4(lo)) return false;
                        if (lo >= 0xDC00 && lo <= 0xDFFF) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        else { appendUtf8(out, 0xFFFD); cp = lo; }
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default: return fail("bad escape");
            }
        }
        return fail("unterminated string");
    }

    bool value(Value& v, int depth) {
        if (depth > 64) return fail("nesting too deep");
        ws();
        size_t start = p;
        if (p >= s.size()) return fail("unexpected end");
        char c = s[p];
        if (c == '{') {
            v.type = Value::Object;
            ++p; ws();
            if (p < s.size() && s[p] == '}') { ++p; }
            else {
                for (;;) {
                    ws();
                    std::string key;
                    if (!string(key)) return false;
                    ws();
                    if (p >= s.size() || s[p] != ':') return fail("expected ':'");
                    ++p;
                    Value child;
                    if (!value(child, depth + 1)) return false;
                    v.members.emplace_back(std::move(key), std::move(child));
                    ws();
                    if (p < s.size() && s[p] == ',') { ++p; continue; }
                    if (p < s.size() && s[p] == '}') { ++p; break; }
                    return fail("expected ',' or '}'");
                }
            }
        } else if (c == '[') {
            v.type = Value::Array;
            ++p; ws();
            if (p < s.size() && s[p] == ']') { ++p; }
            else {
                for (;;) {
                    Value child;
                    if (!value(child, depth + 1)) return false;
                    v.items.push_back(std::move(child));
                    ws();
                    if (p < s.size() && s[p] == ',') { ++p; continue; }
                    if (p < s.size() && s[p] == ']') { ++p; break; }
                    return fail("expected ',' or ']'");
                }
            }
        } else if (c == '"') {
            v.type = Value::String;
            if (!string(v.str)) return false;
        } else if (s.compare(p, 4, "true") == 0) { v.type = Value::Bool; v.boolean = true; p += 4; }
        else if (s.compare(p, 5, "false") == 0) { v.type = Value::Bool; p += 5; }
        else if (s.compare(p, 4, "null") == 0) { v.type = Value::Null; p += 4; }
        else if (c == '-' || (c >= '0' && c <= '9')) {
            const char* b = s.c_str() + p;
            char* e = nullptr;
            v.number = std::strtod(b, &e);
            if (e == b) return fail("bad number");
            v.type = Value::Number;
            p += static_cast<size_t>(e - b);
        } else {
            return fail("unexpected character");
        }
        v.raw = s.substr(start, p - start);
        return true;
    }
};

}  // namespace

bool parse(const std::string& text, Value& out, std::string* error) {
    Parser ps{text};
    size_t skip = (text.size() >= 3 && text.compare(0, 3, "\xEF\xBB\xBF") == 0) ? 3 : 0;  // UTF-8 BOM
    ps.p = skip;
    Value v;
    bool ok = ps.value(v, 0);
    if (ok) {
        ps.ws();
        if (ps.p != text.size()) ok = ps.fail("trailing characters");
    }
    if (!ok) {
        if (error) *error = ps.err;
        return false;
    }
    out = std::move(v);
    return true;
}

std::string quote(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) {
                    static const char* hex = "0123456789abcdef";
                    o += "\\u00";
                    o += hex[c >> 4];
                    o += hex[c & 15];
                } else {
                    o += static_cast<char>(c);
                }
        }
    }
    return o + "\"";
}

}  // namespace json
}  // namespace haba
