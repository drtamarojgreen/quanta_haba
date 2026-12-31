// Painter.h - software 2D drawing into a 0x00RRGGBB framebuffer (used by all widgets).
#pragma once
#include "Platform.h"
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace haba {
namespace ui {

using Color = uint32_t;  // 0xRRGGBB

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    Rect() = default;
    Rect(int x_, int y_, int w_, int h_) : x(x_), y(y_), w(w_), h(h_) {}
    int right() const { return x + w; }
    int bottom() const { return y + h; }
    bool contains(int px, int py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    bool empty() const { return w <= 0 || h <= 0; }
    Rect intersect(const Rect& o) const;
    Rect adjusted(int dx0, int dy0, int dx1, int dy1) const { return Rect(x + dx0, y + dy0, w - dx0 + dx1, h - dy0 + dy1); }
};

enum Align { AlignLeft = 1, AlignCenter = 2, AlignRight = 4 };

// UTF-8 helpers shared by the text widgets.
uint32_t decodeUtf8(const std::string& s, size_t& i);
void appendUtf8(std::string& out, uint32_t cp);
size_t nextChar(const std::string& s, size_t i);
size_t prevChar(const std::string& s, size_t i);

class Painter {
public:
    Painter(uint32_t* pixels, int w, int h);
    int width() const { return w_; }
    int height() const { return h_; }

    void pushClip(const Rect& r);  // in current coordinates
    void popClip();
    void translate(int dx, int dy) { ox_ += dx; oy_ += dy; }
    Rect clip() const;

    void fill(const Rect& r, Color c);
    void fillBlend(const Rect& r, Color c, int alpha);  // 0..255
    void frame(const Rect& r, Color c, int width = 1);
    void line(int x0, int y0, int x1, int y1, Color c, int width = 1, bool dotted = false);
    void polyline(const std::vector<std::pair<int, int>>& pts, Color c, int width = 1, bool dotted = false);
    void ellipse(const Rect& r, Color c, bool dotted = false);
    void fillPolygon(const std::vector<std::pair<int, int>>& pts, Color c);
    // RGBA8 source scaled (nearest) into dst.
    void image(const uint8_t* rgba, int iw, int ih, const Rect& dst);

    // Text (top-left of the line box); returns the advance width.
    int text(int x, int y, const std::string& utf8, Color c, const FontSpec& f = FontSpec());
    void textIn(const Rect& r, const std::string& utf8, Color c, const FontSpec& f = FontSpec(), int align = AlignLeft,
                bool ellipsis = true);
    static int measure(const std::string& utf8, const FontSpec& f = FontSpec());
    static FontMetrics metrics(const FontSpec& f = FontSpec());
    // Word-wraps text into lines no wider than width (explicit '\n' honoured).
    static std::vector<std::string> wrap(const std::string& utf8, int width, const FontSpec& f = FontSpec());

private:
    void plot(int x, int y, Color c);
    void blendPixel(int x, int y, Color c, int alpha);
    uint32_t* px_;
    int w_, h_;
    int ox_ = 0, oy_ = 0;
    std::vector<Rect> clips_;  // absolute
};

// Glyph cache (process-wide) over the platform rasterizer.
const Glyph& cachedGlyph(const FontSpec& f, uint32_t cp);
void clearGlyphCache();

}  // namespace ui
}  // namespace haba
