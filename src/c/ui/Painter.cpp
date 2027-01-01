#include "Painter.h"
#include <algorithm>
#include <cmath>
#include <map>

namespace haba {
namespace ui {

Rect Rect::intersect(const Rect& o) const {
    int x0 = std::max(x, o.x), y0 = std::max(y, o.y);
    int x1 = std::min(right(), o.right()), y1 = std::min(bottom(), o.bottom());
    return Rect(x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0));
}

uint32_t decodeUtf8(const std::string& s, size_t& i) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    int extra = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
    if (extra < 0) { ++i; return 0xFFFD; }
    uint32_t cp = extra == 0 ? c : extra == 1 ? (c & 0x1F) : extra == 2 ? (c & 0x0F) : (c & 0x07);
    for (int k = 1; k <= extra; ++k) {
        if (i + k >= s.size() || (static_cast<unsigned char>(s[i + k]) >> 6) != 2) { ++i; return 0xFFFD; }
        cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    }
    i += extra + 1;
    return cp;
}

void appendUtf8(std::string& o, uint32_t cp) {
    if (cp < 0x80) o += static_cast<char>(cp);
    else if (cp < 0x800) { o += static_cast<char>(0xC0 | (cp >> 6)); o += static_cast<char>(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) {
        o += static_cast<char>(0xE0 | (cp >> 12)); o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); o += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        o += static_cast<char>(0xF0 | (cp >> 18)); o += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); o += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

size_t nextChar(const std::string& s, size_t i) {
    if (i >= s.size()) return s.size();
    ++i;
    while (i < s.size() && (static_cast<unsigned char>(s[i]) >> 6) == 2) ++i;
    return i;
}

size_t prevChar(const std::string& s, size_t i) {
    if (i == 0) return 0;
    --i;
    while (i > 0 && (static_cast<unsigned char>(s[i]) >> 6) == 2) --i;
    return i;
}

namespace {
std::map<std::pair<FontSpec, uint32_t>, Glyph>& glyphCache() {
    static std::map<std::pair<FontSpec, uint32_t>, Glyph> c;
    return c;
}
std::map<FontSpec, FontMetrics>& metricCache() {
    static std::map<FontSpec, FontMetrics> c;
    return c;
}
}  // namespace

namespace {
std::vector<std::string>& familyNames() {
    static std::vector<std::string> names{""};
    return names;
}
}  // namespace

uint16_t fontFamily(const std::string& name) {
    auto& names = familyNames();
    auto it = std::find(names.begin(), names.end(), name);
    if (it == names.end() && names.size() < 0xFFFF) it = names.insert(names.end(), name);
    return it == names.end() ? 0 : static_cast<uint16_t>(it - names.begin());
}

const std::string& fontFamilyName(uint16_t family) { return familyNames()[family < familyNames().size() ? family : 0]; }

const Glyph& cachedGlyph(const FontSpec& f, uint32_t cp) {
    auto key = std::make_pair(f, cp);
    auto& c = glyphCache();
    auto it = c.find(key);
    if (it != c.end()) return it->second;
    return c.emplace(key, Platform::instance().text().glyph(f, cp)).first->second;
}

void clearGlyphCache() {
    glyphCache().clear();
    metricCache().clear();
}

FontMetrics Painter::metrics(const FontSpec& f) {
    auto& c = metricCache();
    auto it = c.find(f);
    if (it != c.end()) return it->second;
    return c.emplace(f, Platform::instance().text().metrics(f)).first->second;
}

Painter::Painter(uint32_t* pixels, int w, int h) : px_(pixels), w_(w), h_(h) { clips_.push_back(Rect(0, 0, w, h)); }

Rect Painter::clip() const {
    Rect c = clips_.back();
    return Rect(c.x - ox_, c.y - oy_, c.w, c.h);
}

void Painter::pushClip(const Rect& r) {
    Rect abs(r.x + ox_, r.y + oy_, r.w, r.h);
    clips_.push_back(abs.intersect(clips_.back()));
}

void Painter::popClip() {
    if (clips_.size() > 1) clips_.pop_back();
}

void Painter::plot(int x, int y, Color c) {
    x += ox_; y += oy_;
    const Rect& cl = clips_.back();
    if (cl.contains(x, y)) px_[static_cast<size_t>(y) * w_ + x] = c;
}

void Painter::blendPixel(int x, int y, Color c, int a) {
    x += ox_; y += oy_;
    const Rect& cl = clips_.back();
    if (a <= 0 || !cl.contains(x, y)) return;
    uint32_t& d = px_[static_cast<size_t>(y) * w_ + x];
    if (a >= 255) { d = c; return; }
    int ia = 255 - a;
    uint32_t r = (((c >> 16) & 255) * a + ((d >> 16) & 255) * ia) / 255;
    uint32_t g = (((c >> 8) & 255) * a + ((d >> 8) & 255) * ia) / 255;
    uint32_t b = ((c & 255) * a + (d & 255) * ia) / 255;
    d = (r << 16) | (g << 8) | b;
}

void Painter::fill(const Rect& r, Color c) {
    Rect a = Rect(r.x + ox_, r.y + oy_, r.w, r.h).intersect(clips_.back());
    for (int y = a.y; y < a.bottom(); ++y) std::fill(px_ + static_cast<size_t>(y) * w_ + a.x, px_ + static_cast<size_t>(y) * w_ + a.right(), c);
}

void Painter::fillBlend(const Rect& r, Color c, int alpha) {
    Rect a = Rect(r.x + ox_, r.y + oy_, r.w, r.h).intersect(clips_.back());
    for (int y = a.y; y < a.bottom(); ++y)
        for (int x = a.x; x < a.right(); ++x) blendPixel(x - ox_, y - oy_, c, alpha);
}

void Painter::frame(const Rect& r, Color c, int width) {
    fill(Rect(r.x, r.y, r.w, width), c);
    fill(Rect(r.x, r.bottom() - width, r.w, width), c);
    fill(Rect(r.x, r.y, width, r.h), c);
    fill(Rect(r.right() - width, r.y, width, r.h), c);
}

void Painter::line(int x0, int y0, int x1, int y1, Color c, int width, bool dotted) {
    int dx = std::abs(x1 - x0), dy = -std::abs(y1 - y0);
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx + dy, n = 0;
    int r = width / 2;
    for (;;) {
        if (!dotted || (n / 3) % 2 == 0) {
            if (width <= 1) plot(x0, y0, c);
            else fill(Rect(x0 - r, y0 - r, width, width), c);
        }
        ++n;
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void Painter::polyline(const std::vector<std::pair<int, int>>& p, Color c, int width, bool dotted) {
    for (size_t i = 1; i < p.size(); ++i) line(p[i - 1].first, p[i - 1].second, p[i].first, p[i].second, c, width, dotted);
}

void Painter::ellipse(const Rect& r, Color c, bool dotted) {
    double cx = r.x + r.w / 2.0, cy = r.y + r.h / 2.0, rx = r.w / 2.0, ry = r.h / 2.0;
    int seg = std::max(16, static_cast<int>((rx + ry) * 1.5));
    int px = static_cast<int>(cx + rx), py = static_cast<int>(cy);
    for (int i = 1; i <= seg; ++i) {
        double a = 2 * 3.14159265358979 * i / seg;
        int x = static_cast<int>(std::lround(cx + rx * std::cos(a))), y = static_cast<int>(std::lround(cy + ry * std::sin(a)));
        if (!dotted || i % 2 == 0) line(px, py, x, y, c);
        px = x; py = y;
    }
}

void Painter::fillPolygon(const std::vector<std::pair<int, int>>& p, Color c) {
    if (p.size() < 3) return;
    int y0 = p[0].second, y1 = p[0].second;
    for (auto& q : p) { y0 = std::min(y0, q.second); y1 = std::max(y1, q.second); }
    std::vector<double> xs;
    for (int y = y0; y <= y1; ++y) {
        xs.clear();
        double sy = y + 0.5;
        for (size_t i = 0; i < p.size(); ++i) {
            auto a = p[i], b = p[(i + 1) % p.size()];
            if ((a.second <= sy) != (b.second <= sy))
                xs.push_back(a.first + (sy - a.second) / static_cast<double>(b.second - a.second) * (b.first - a.first));
        }
        std::sort(xs.begin(), xs.end());
        for (size_t i = 0; i + 1 < xs.size(); i += 2) {
            int xa = static_cast<int>(std::ceil(xs[i] - 0.5)), xb = static_cast<int>(std::floor(xs[i + 1] - 0.5));
            if (xb >= xa) fill(Rect(xa, y, xb - xa + 1, 1), c);
        }
    }
}

void Painter::image(const uint8_t* rgba, int iw, int ih, const Rect& dst) {
    if (!rgba || iw <= 0 || ih <= 0 || dst.empty()) return;
    Rect a = Rect(dst.x + ox_, dst.y + oy_, dst.w, dst.h).intersect(clips_.back());
    for (int y = a.y; y < a.bottom(); ++y) {
        int sy = static_cast<int>((static_cast<long long>(y - (dst.y + oy_)) * ih) / dst.h);
        const uint8_t* row = rgba + static_cast<size_t>(sy) * iw * 4;
        uint32_t* out = px_ + static_cast<size_t>(y) * w_;
        for (int x = a.x; x < a.right(); ++x) {
            int sx = static_cast<int>((static_cast<long long>(x - (dst.x + ox_)) * iw) / dst.w);
            const uint8_t* s = row + sx * 4;
            out[x] = (static_cast<uint32_t>(s[0]) << 16) | (static_cast<uint32_t>(s[1]) << 8) | s[2];
        }
    }
}

int Painter::measure(const std::string& s, const FontSpec& f) {
    int w = 0;
    for (size_t i = 0; i < s.size();) w += cachedGlyph(f, decodeUtf8(s, i)).advance;
    return w;
}

int Painter::text(int x, int y, const std::string& s, Color c, const FontSpec& f) {
    FontMetrics m = metrics(f);
    int pen = x, base = y + m.ascent;
    for (size_t i = 0; i < s.size();) {
        uint32_t cp = decodeUtf8(s, i);
        const Glyph& g = cachedGlyph(f, cp);
        int gx = pen + g.left, gy = base - g.top;
        for (int r = 0; r < g.height; ++r)
            for (int k = 0; k < g.width; ++k) blendPixel(gx + k, gy + r, c, g.alpha[static_cast<size_t>(r) * g.width + k]);
        pen += g.advance;
    }
    return pen - x;
}

void Painter::textIn(const Rect& r, const std::string& s, Color c, const FontSpec& f, int align, bool ellipsis) {
    FontMetrics m = metrics(f);
    std::string t = s;
    int w = measure(t, f);
    if (ellipsis && w > r.w && r.w > 0) {
        const std::string dots = "\xE2\x80\xA6";
        while (!t.empty() && measure(t + dots, f) > r.w) t.erase(prevChar(t, t.size()));
        t += dots;
        w = measure(t, f);
    }
    int x = align & AlignCenter ? r.x + (r.w - w) / 2 : align & AlignRight ? r.right() - w : r.x;
    int y = r.y + (r.h - m.lineHeight) / 2;
    pushClip(r);
    text(x, y, t, c, f);
    popClip();
}

std::vector<std::string> Painter::wrap(const std::string& s, int width, const FontSpec& f) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= s.size()) {
        size_t nl = s.find('\n', start);
        std::string para = s.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        std::string line;
        size_t i = 0;
        while (i < para.size()) {
            size_t j = i;
            while (j < para.size() && para[j] != ' ') j = nextChar(para, j);
            std::string word = para.substr(i, j - i);
            std::string candidate = line.empty() ? word : line + " " + word;
            // CJK words (lead byte E3-E9: kana and ideographs) fill the line and are broken between characters.
            unsigned char lead = word.empty() ? 0 : static_cast<unsigned char>(word[0]);
            bool cjk = lead >= 0xE3 && lead <= 0xE9;
            if (!line.empty() && !cjk && measure(candidate, f) > width) { out.push_back(line); line = word; }
            else line = candidate;
            // Text without spaces (Japanese, long paths) is broken between characters.
            while (width > 0 && measure(line, f) > width) {
                size_t cut = 0;
                for (size_t k = nextChar(line, 0); k < line.size() && measure(line.substr(0, k), f) <= width; k = nextChar(line, k))
                    cut = k;
                if (cut == 0) cut = nextChar(line, 0);
                if (cut >= line.size()) break;
                out.push_back(line.substr(0, cut));
                line = line.substr(cut);
            }
            i = j < para.size() ? j + 1 : j;
        }
        out.push_back(line);
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    return out;
}

}  // namespace ui
}  // namespace haba
