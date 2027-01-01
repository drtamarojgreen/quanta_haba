// GraphPanel.cpp - the page graph on the right of the context editor.
#include "ContextView.h"
#include <algorithm>

namespace haba {
namespace ui {

namespace {
// Height of a preview by its distance from the current page, along the edges of the graph.
const int kHeights[] = {184, 108, 60, 38, 26, 19, 15, 13};
const int kBarW = kScrollbarWidth;
int previewHeight(size_t distance) { return kHeights[std::min(distance, sizeof kHeights / sizeof kHeights[0] - 1)]; }
int previewGap(size_t distance) { return distance < 2 ? 13 : distance < 4 ? 9 : 6; }
}  // namespace

GraphPanel::GraphPanel(Widget* parent) : Widget(parent) { focusable = true; }

std::vector<GraphPanel::Preview> GraphPanel::previews() const {
    std::vector<Preview> out;
    if (!doc_ || doc_->pageCount() == 0) return out;
    size_t cur = doc_->current(), n = doc_->pageCount();
    int axis = 12 + previewHeight(0) * 77 / 200;  // the pages hang on one line, with room for titles beside the small ones
    auto rect = [&](size_t d, int top) { int h = previewHeight(d), w = h * 77 / 100; return Rect(axis - w / 2, top, w, h); };
    int mid = (height() - previewHeight(0)) / 2;
    out.push_back({cur, rect(0, mid)});
    for (int top = mid, d = 1; static_cast<size_t>(d) <= cur && top > -20; ++d) {
        top -= previewHeight(static_cast<size_t>(d)) + previewGap(static_cast<size_t>(d));
        out.insert(out.begin(), {cur - static_cast<size_t>(d), rect(static_cast<size_t>(d), top)});
    }
    int shift = out.front().page == 0 ? std::min(0, 12 - out.front().rect.y) : 0;  // no empty space above the first page
    for (int top = mid + previewHeight(0), d = 1; cur + static_cast<size_t>(d) < n && top + shift < height() + 20; ++d) {
        top += previewGap(static_cast<size_t>(d));
        out.push_back({cur + static_cast<size_t>(d), rect(static_cast<size_t>(d), top)});
        top += previewHeight(static_cast<size_t>(d));
    }
    for (auto& p : out) p.rect.y += shift;
    return out;
}

void GraphPanel::paint(Painter& p) {
    Rect all(0, 0, width(), height());
    p.fill(all, themeColor("bg"));
    p.fill(Rect(0, 0, 1, height()), themeColor("border"));
    if (!doc_) return;
    auto l = doc_->lock();
    size_t n = doc_->pageCount();
    if (n == 0) return;
    size_t cur = doc_->current();
    std::vector<Preview> list = previews();
    int right = width() - kBarW - 6;
    for (size_t i = 0; i < list.size(); ++i) {
        const Preview& v = list[i];
        size_t d = v.page > cur ? v.page - cur : cur - v.page;
        const Rect& r = v.rect;
        int x = r.x + r.w / 2;
        if (i + 1 < list.size()) {  // the edge to the next page
            int y0 = r.bottom(), y1 = list[i + 1].rect.y;
            Color c = themeColor(d <= 1 && list[i + 1].page <= cur + 1 ? "select_bg" : "tick");
            p.line(x, y0, x, y1, c, d <= 1 ? 2 : 1);
            if (y1 - y0 >= 8) p.fillPolygon({{x - 4, y1 - 6}, {x + 4, y1 - 6}, {x, y1 - 1}}, c);
        }
        bool match = matches_.count(v.page) != 0;
        p.fill(r, themeColor("input_bg"));
        if (match) p.fillBlend(r, themeColor("marker"), 60);
        Color ink = themeColor("input_fg");
        int pad = std::max(2, r.w / 14), rows = static_cast<int>(kPageLines);
        double step = static_cast<double>(r.h - 2 * pad) / rows;
        p.pushClip(r.adjusted(pad, 1, -pad, -1));
        if (doc_->isLoaded(v.page) && d <= 1) {
            // In memory: the real text.
            const std::string& t = doc_->text(v.page);
            FontSpec f = uiFont();
            f.size = std::max(3, static_cast<int>(step + 0.7));
            if (f.size < 4) {  // letters become blots: lighter
                Color paper = themeColor("input_bg");
                auto mix = [&](int shift) { return (((ink >> shift) & 255) + ((paper >> shift) & 255)) / 2 << shift; };
                ink = mix(16) | mix(8) | mix(0);
            }
            size_t row = 0;
            for (size_t pos = 0; pos < t.size() && row < kPageLines; ++row) {
                size_t end = std::min(t.find('\n', pos), t.size()), stop = std::min(end, pos + 66);
                if (stop < end) {
                    size_t space = t.rfind(' ', stop);
                    if (space != std::string::npos && space > pos + 40) stop = space + 1;
                    while (stop > pos && (static_cast<unsigned char>(t[stop]) & 0xC0) == 0x80) --stop;
                }
                p.text(r.x + pad, r.y + pad + static_cast<int>(static_cast<double>(row) * step), t.substr(pos, stop - pos), ink, f);
                pos = stop == end ? end + 1 : stop;
            }
        } else if (r.h > 18) {
            std::string shape = doc_->shape(v.page);
            size_t every = std::max<size_t>(1, static_cast<size_t>(2.0 / std::max(0.1, step) + 0.99));
            for (size_t k = 0; k < shape.size(); k += every) {
                int w = (r.w - 2 * pad) * (shape[k] - '0') / 9;
                p.fillBlend(Rect(r.x + pad, r.y + pad + static_cast<int>(static_cast<double>(k) * step), w, 1), ink, 120);
            }
        }
        p.popClip();
        p.frame(r, themeColor(v.page == cur ? "select_bg" : match ? "marker_outline" : v.page == hover_ ? "heading" : "border"), v.page == cur ? 2 : 1);
        // Number and title, beside every page small enough to leave room.
        int lx = r.right() + 8;
        if (right - lx > 30 && r.h >= 13) {
            std::string title = doc_->title(v.page), label = std::to_string(v.page + 1);
            if (!title.empty() && d >= 2) label += "  " + title;
            FontSpec f = uiFont(d <= 2 ? -1 : d <= 4 ? -2 : -3, v.page == cur);
            p.textIn(Rect(lx, r.y, right - lx, r.h), label, themeColor(v.page == cur || v.page == hover_ ? "heading" : "muted"), f);
        }
    }
    // All pages, with the ones containing the searched text.
    Rect track(width() - kBarW, 0, kBarW, height());
    p.fill(track, themeColor("trough"));
    for (size_t m : matches_) p.fill(Rect(track.x, static_cast<int>(static_cast<double>(m) / static_cast<double>(n) * track.h), kBarW, 2), themeColor("marker"));
    int th = std::max(20, static_cast<int>(track.h / n));
    int ty = n > 1 ? static_cast<int>(static_cast<double>(cur) / static_cast<double>(n - 1) * (track.h - th)) : 0;
    p.fill(Rect(track.x + 2, ty, kBarW - 4, th), themeColor("button_bg"));
    p.frame(Rect(track.x + 2, ty, kBarW - 4, th), themeColor("heading"));
    if (hasFocus()) p.frame(all, themeColor("select_bg"));
}

void GraphPanel::go(long page) {
    if (!doc_ || doc_->pageCount() == 0) return;
    size_t to = static_cast<size_t>(std::max(0L, std::min(static_cast<long>(doc_->pageCount()) - 1, page)));
    if (onGoTo) onGoTo(to);
    update();
}

size_t GraphPanel::atBar(int y) const {
    double f = std::max(0.0, std::min(1.0, (y - 10.0) / std::max(1, height() - 20)));
    return static_cast<size_t>(f * static_cast<double>(doc_->pageCount() - 1) + 0.5);
}

bool GraphPanel::mouseDown(const MouseEvent& e) {
    if (!doc_ || doc_->pageCount() == 0 || e.button != MouseButton::Left) return false;
    if (e.x >= width() - kBarW) {
        bar_ = true;
        go(static_cast<long>(atBar(e.y)));
        return true;
    }
    for (const Preview& v : previews())
        if (e.y >= v.rect.y - 3 && e.y < v.rect.bottom() + 3) { go(static_cast<long>(v.page)); break; }
    return true;
}

bool GraphPanel::mouseMove(const MouseEvent& e) {
    if (!doc_ || doc_->pageCount() == 0) return false;
    if (bar_ && e.buttonDown) {
        size_t to = atBar(e.y);
        if (to != doc_->current()) go(static_cast<long>(to));
        return true;
    }
    size_t over = size_t(-1);
    for (const Preview& v : previews()) if (e.x < width() - kBarW && e.y >= v.rect.y && e.y < v.rect.bottom()) over = v.page;
    if (over != hover_) { hover_ = over; update(); }
    return true;
}

bool GraphPanel::wheel(int steps, int, int, Mods m) {
    if (!doc_) return false;
    go(static_cast<long>(doc_->current()) - steps * (m.ctrl || m.shift ? 10 : 1));
    return true;
}

bool GraphPanel::textInput(const std::string& t) {
    if (!doc_ || doc_->pageCount() == 0 || !onType) return false;
    onType(t);
    return true;
}

bool GraphPanel::key(int k, Mods) {
    if (!doc_) return false;
    long cur = static_cast<long>(doc_->current());
    switch (k) {
        case KeyReturn: return textInput("");
        case KeyUp: go(cur - 1); return true;
        case KeyDown: go(cur + 1); return true;
        case KeyPageUp: go(cur - 10); return true;
        case KeyPageDown: go(cur + 10); return true;
        case KeyHome: go(0); return true;
        case KeyEnd: go(static_cast<long>(doc_->pageCount()) - 1); return true;
    }
    return false;
}

}  // namespace ui
}  // namespace haba
