// RichText.h - text with fonts, sizes, bold, italics and underline.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace haba {

struct CharStyle {
    bool bold = false, italic = false, underline = false;
    int size = 0;      // points, 0: the usual size
    std::string font;  // "": the usual font
    bool operator==(const CharStyle& o) const {
        return bold == o.bold && italic == o.italic && underline == o.underline && size == o.size && font == o.font;
    }
    bool plain() const { return *this == CharStyle(); }
};

struct StyleChange {  // what is not set stays
    std::optional<bool> bold, italic, underline;
    std::optional<int> size;
    std::optional<std::string> font;
    void apply(CharStyle& s) const;
};

class RichText {
public:
    struct Run {
        size_t end;  // the run reaches from the end of the one before to here
        CharStyle style;
    };
    RichText() = default;
    RichText(std::string text) : text_(std::move(text)) {}
    RichText(std::string text, const CharStyle& style);

    const std::string& text() const { return text_; }
    size_t size() const { return text_.size(); }
    bool empty() const { return text_.empty(); }
    // Empty for plain text, otherwise they cover the text and neighbours differ.
    const std::vector<Run>& runs() const { return runs_; }
    bool formatted() const { return !runs_.empty(); }
    CharStyle styleAt(size_t pos) const;  // of the character there

    RichText substr(size_t pos, size_t length = std::string::npos) const;
    RichText& append(const RichText& o, size_t pos = 0, size_t length = std::string::npos);
    void restyle(size_t pos, size_t length, const std::function<void(CharStyle&)>& change);

    // The runs as text, "" for plain text: "12;5:b;7:bis14fDejaVu Serif" are 12 plain bytes, 5 bold ones, ...
    std::string format() const;
    bool setFormat(const std::string& format);  // false (and plain) unless it fits the text

private:
    size_t runAt(size_t pos) const;
    void add(size_t end, const CharStyle& style);
    std::string text_;
    std::vector<Run> runs_;
};

}  // namespace haba
