#include "RichText.h"
#include <algorithm>

namespace haba {

void StyleChange::apply(CharStyle& s) const {
    if (bold) s.bold = *bold;
    if (italic) s.italic = *italic;
    if (underline) s.underline = *underline;
    if (size) s.size = *size;
    if (font) {
        s.font = *font;
        s.font.erase(std::remove(s.font.begin(), s.font.end(), ';'), s.font.end());  // separates runs in format()
    }
}

RichText::RichText(std::string text, const CharStyle& style) : text_(std::move(text)) {
    if (!text_.empty() && !style.plain()) runs_.push_back({text_.size(), style});
}

// Extends the last run or starts a new one.
void RichText::add(size_t end, const CharStyle& style) {
    size_t start = runs_.empty() ? 0 : runs_.back().end;
    if (end <= start) return;
    if (!runs_.empty() && runs_.back().style == style) runs_.back().end = end;
    else runs_.push_back({end, style});
}

size_t RichText::runAt(size_t pos) const {
    return static_cast<size_t>(std::upper_bound(runs_.begin(), runs_.end(), pos, [](size_t p, const Run& r) { return p < r.end; }) - runs_.begin());
}

CharStyle RichText::styleAt(size_t pos) const {
    size_t i = runAt(pos);
    return i < runs_.size() ? runs_[i].style : CharStyle();
}

RichText RichText::substr(size_t pos, size_t length) const {
    RichText out;
    out.append(*this, pos, length);
    return out;
}

RichText& RichText::append(const RichText& o, size_t pos, size_t length) {
    if (&o == this) { RichText copy = o; return append(copy, pos, length); }
    pos = std::min(pos, o.size());
    length = std::min(length, o.size() - pos);
    size_t at = size();
    text_.append(o.text_, pos, length);
    if (length == 0 || (runs_.empty() && o.runs_.empty())) return *this;
    if (runs_.empty()) add(at, CharStyle());
    if (o.runs_.empty()) add(at + length, CharStyle());
    for (size_t i = o.runAt(pos); i < o.runs_.size(); ++i) {
        size_t end = std::min(o.runs_[i].end, pos + length);
        add(at + end - pos, o.runs_[i].style);
        if (end == pos + length) break;
    }
    if (runs_.size() == 1 && runs_[0].style.plain()) runs_.clear();
    return *this;
}

void RichText::restyle(size_t pos, size_t length, const std::function<void(CharStyle&)>& change) {
    pos = std::min(pos, size());
    length = std::min(length, size() - pos);
    if (length == 0) return;
    RichText out = substr(0, pos), middle = substr(pos, length);
    if (middle.runs_.empty()) middle.runs_.push_back({length, CharStyle()});
    for (Run& r : middle.runs_) change(r.style);
    out.append(middle);
    out.append(*this, pos + length);
    *this = std::move(out);
}

std::string RichText::format() const {
    std::string out;
    size_t start = 0;
    for (const Run& r : runs_) {
        if (!out.empty()) out += ';';
        out += std::to_string(r.end - start);
        start = r.end;
        if (r.style.plain()) continue;
        out += ':';
        if (r.style.bold) out += 'b';
        if (r.style.italic) out += 'i';
        if (r.style.underline) out += 'u';
        if (r.style.size) out += 's' + std::to_string(r.style.size);
        if (!r.style.font.empty()) out += 'f' + r.style.font;
    }
    return out;
}

bool RichText::setFormat(const std::string& f) {
    runs_.clear();
    size_t end = 0, i = 0;
    auto number = [&](size_t most) -> size_t {  // 0: none, or too large
        size_t n = 0, digits = 0;
        for (; i < f.size() && f[i] >= '0' && f[i] <= '9'; ++i, ++digits) n = digits < 9 ? n * 10 + static_cast<size_t>(f[i] - '0') : most + 1;
        return n <= most ? n : 0;
    };
    bool ok = true;
    while (ok && i < f.size()) {
        size_t length = number(size() - end);
        CharStyle s;
        ok = length > 0;
        if (ok && i < f.size() && f[i] == ':') {
            ++i;
            while (ok && i < f.size() && f[i] != ';') {
                char c = f[i++];
                if (c == 'b') s.bold = true;
                else if (c == 'i') s.italic = true;
                else if (c == 'u') s.underline = true;
                else if (c == 's') ok = (s.size = static_cast<int>(number(400))) > 0;
                else if (c == 'f') {
                    size_t stop = std::min(f.find(';', i), f.size());
                    s.font = f.substr(i, stop - i);
                    i = stop;
                } else ok = false;
            }
        }
        if (i < f.size()) ok = ok && f[i++] == ';' && i < f.size();
        if (ok) add(end += length, s);
    }
    if (!f.empty() && (!ok || end != size())) { runs_.clear(); return false; }
    if (runs_.size() == 1 && runs_[0].style.plain()) runs_.clear();
    return true;
}

}  // namespace haba
