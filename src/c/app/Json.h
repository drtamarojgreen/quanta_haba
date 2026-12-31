// Json.h - minimal JSON reader/writer for settings and locale catalogs.
#pragma once
#include <string>
#include <utility>
#include <vector>

namespace haba {
namespace json {

struct Value {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    bool boolean = false;
    double number = 0;
    std::string str;
    std::vector<Value> items;
    std::vector<std::pair<std::string, Value>> members;  // insertion order preserved
    std::string raw;                                     // exact source text of this value

    const Value* get(const std::string& key) const {
        for (const auto& m : members) if (m.first == key) return &m.second;
        return nullptr;
    }
};

bool parse(const std::string& text, Value& out, std::string* error = nullptr);
std::string quote(const std::string& utf8);  // JSON string literal (non-ASCII kept as UTF-8)

}  // namespace json
}  // namespace haba
