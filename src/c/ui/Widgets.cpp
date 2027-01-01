#include "Widgets.h"
#include <algorithm>
#include <cctype>
#include <cmath>

namespace haba {
namespace ui {

namespace {
const int kBar = kScrollbarWidth;

double shownPart(int total, int page) { return total > page && total > 0 ? static_cast<double>(page) / total : 1.0; }

void drawScrollbar(Painter& p, const Rect& track, int total, int page, int pos) {
    ui::drawScrollbar(p, track, static_cast<double>(pos) / std::max(1, total - page), shownPart(total, page));
}

int scrollFromBar(int y, const Rect& track, int total, int page) {
    return static_cast<int>(scrollbarPosition(y, track, shownPart(total, page)) * std::max(0, total - page));
}

Color textColorFor(const std::string& role) {
    if (role == "heading") return themeColor("heading");
    if (role == "secondary") return themeColor("secondary");
    if (role == "muted") return themeColor("muted");
    if (role == "status") return themeColor("status_fg");
    return themeColor("fg");
}
int handleHeight(const Rect& track, double shown) { return std::min(track.h, std::max(28, static_cast<int>(track.h * shown))); }
}  // namespace

void drawScrollbar(Painter& p, const Rect& track, double position, double shown) {
    p.fill(track, themeColor("trough"));
    if (shown >= 1) return;
    int h = handleHeight(track, shown), y = track.y + static_cast<int>((track.h - h) * std::max(0.0, std::min(1.0, position)));
    Rect handle(track.x + 2, y, track.w - 4, h);
    p.fill(handle, themeColor("button_bg"));
    p.fillBlend(handle, themeColor("fg"), 70);
    p.frame(handle, themeColor("muted"));
}

double scrollbarPosition(int y, const Rect& track, double shown) {
    if (shown >= 1) return 0;
    int h = handleHeight(track, shown);
    return std::max(0.0, std::min(1.0, static_cast<double>(y - track.y - h / 2) / std::max(1, track.h - h)));
}

// ------------------------------------------------------------------ Label
Label::Label(Widget* parent, const std::string& text, const std::string& r) : Widget(parent), text_(text) {
    role = r;
    if (r == "heading") font = uiFont(2, true);
    else if (r == "muted") font = uiFont(-2);
    else font = uiFont();
}

int Label::preferredWidth() const { return Painter::measure(text_, font) + 4; }

int Label::heightForWidth(int w) const {
    return static_cast<int>(Painter::wrap(text_, std::max(10, w), font).size()) * Painter::metrics(font).lineHeight;
}

void Label::paint(Painter& p) {
    Rect r(0, 0, width(), height());
    if (role == "status") { p.fill(r, themeColor("status_bg")); r = r.adjusted(6, 0, 0, 0); }
    Color c = enabled() ? textColorFor(role) : themeColor("muted");
    if (!wrap && text_.find('\n') == std::string::npos) {
        p.textIn(r, text_, c, font, align, true);
        return;
    }
    int lh = Painter::metrics(font).lineHeight;
    int y = 0;
    for (const auto& line : Painter::wrap(text_, std::max(10, r.w), font)) {
        p.textIn(Rect(r.x, y, r.w, lh), line, c, font, align, false);
        y += lh;
    }
}

// ------------------------------------------------------------------ Button
Button::Button(Widget* parent, const std::string& text, Kind kind, const std::string& r) : Widget(parent), text_(text), kind_(kind) {
    role = r;
    focusable = true;
}

int Button::preferredWidth() const {
    int w = Painter::measure(text_, uiFont(0, role == "accent" || role == "key")) + 22;
    if (kind_ == Check || kind_ == Radio) w += 10;
    return w;
}

void Button::paint(Painter& p) {
    Rect r(0, 0, width(), height());
    bool on = enabled();
    if (kind_ == Check || kind_ == Radio) {
        int bs = 14, by = (r.h - bs) / 2;
        Rect box(1, by, bs, bs);
        p.fill(box, themeColor("input_bg"));
        p.frame(box, hasFocus() ? themeColor("select_bg") : themeColor("border"));
        if (checked_) {
            if (kind_ == Check) {
                p.line(4, by + 7, 6, by + 10, themeColor("input_fg"), 2);
                p.line(6, by + 10, 11, by + 4, themeColor("input_fg"), 2);
            } else {
                p.fill(Rect(5, by + 4, 6, 6), themeColor("input_fg"));
            }
        }
        p.textIn(Rect(bs + 6, 0, r.w - bs - 6, r.h), text_, on ? themeColor("fg") : themeColor("muted"), uiFont(0, role == "bold"), AlignLeft);
        return;
    }
    if (kind_ == Swatch) {
        p.fill(r, themeColor("bg"));
        Rect in = r.adjusted(2, 2, -2, -2);
        p.fill(in, swatch_);
        p.frame(in, themeColor("border"));
        if (!text_.empty()) {
            int lum = (static_cast<int>((swatch_ >> 16) & 255) * 299 + static_cast<int>((swatch_ >> 8) & 255) * 587 + static_cast<int>(swatch_ & 255) * 114) / 1000;
            p.textIn(in, text_, lum > 128 ? 0x000000 : 0xffffff, uiFont(), AlignCenter);
        }
        return;
    }
    const char* bg = "button_bg";
    const char* fg = "button_fg";
    if (role == "accent") { bg = "accent_bg"; fg = "accent_fg"; }
    else if (role == "key") { bg = "key_bg"; fg = "key_fg"; }
    else if (kind_ == Toggle && checked_) bg = "toggle_on";
    else if (pressed_ || hot_) bg = "button_active";
    p.fill(r, themeColor(bg));
    p.frame(r, hasFocus() ? themeColor("select_bg") : themeColor("border"));
    Rect t = pressed_ ? r.adjusted(1, 1, 1, 1) : r;
    // Long translations: shrink the font a little before falling back to an ellipsis.
    FontSpec f = uiFont(0, bold || role == "accent" || role == "key");
    f.italic = italic;
    for (int step = 0; step < 2 && Painter::measure(text_, f) > t.w - 8; ++step) f.size -= 1;
    p.textIn(t.adjusted(4, 0, -4, 0), text_, on ? themeColor(fg) : themeColor("muted"), f, AlignCenter);
    if (underline) {
        int w = Painter::measure(text_, f);
        p.fill(Rect(t.x + (t.w - w) / 2, t.y + t.h / 2 + Painter::metrics(f).ascent / 2 + 2, w, 1), on ? themeColor(fg) : themeColor("muted"));
    }
}

bool Button::mouseDown(const MouseEvent& e) {
    if (e.button != MouseButton::Left) return false;
    pressed_ = true;
    update();
    return true;
}

bool Button::mouseMove(const MouseEvent& e) {
    bool in = Rect(0, 0, width(), height()).contains(e.x, e.y);
    if (in != hot_) { hot_ = in; update(); }
    return true;
}

bool Button::mouseUp(const MouseEvent& e) {
    bool was = pressed_;
    pressed_ = false;
    update();
    if (was && Rect(0, 0, width(), height()).contains(e.x, e.y)) activate();
    return true;
}

bool Button::key(int k, Mods m) {
    if (claimsKey(k, m)) { activate(); return true; }
    return false;
}

void Button::activate() {
    if (!enabled()) return;
    if (kind_ == Check) checked_ = !checked_;
    if (kind_ == Radio) checked_ = true;
    update();
    if (onClick) onClick();
}

// ------------------------------------------------------------------ LineEdit
LineEdit::LineEdit(Widget* parent, const std::string& text) : Widget(parent), text_(text) {
    focusable = true;
    caret_ = anchor_ = text_.size();
}

void LineEdit::setText(const std::string& t) {
    if (t == text_) return;
    text_ = t;
    caret_ = anchor_ = std::min(caret_, text_.size());
    while (caret_ > 0 && caret_ < text_.size() && (static_cast<unsigned char>(text_[caret_]) >> 6) == 2) --caret_;
    anchor_ = caret_;
    changed_ = false;
    update();
}

void LineEdit::selectAll() { anchor_ = 0; caret_ = text_.size(); update(); }

size_t LineEdit::hit(int x) const {
    x += scroll_ - 4;
    size_t best = 0;
    int bestD = 1 << 30;
    for (size_t i = 0;; i = nextChar(text_, i)) {
        int d = std::abs(Painter::measure(text_.substr(0, i), uiFont()) - x);
        if (d < bestD) { bestD = d; best = i; }
        if (i >= text_.size()) break;
    }
    return best;
}

void LineEdit::paint(Painter& p) {
    Rect r(0, 0, width(), height());
    p.fill(r, enabled() ? themeColor("input_bg") : themeColor("bg"));
    p.frame(r, hasFocus() ? themeColor("select_bg") : themeColor("border"));
    FontSpec f = uiFont();
    int caretX = Painter::measure(text_.substr(0, caret_), f);
    int inner = r.w - 8;
    if (caretX - scroll_ > inner) scroll_ = caretX - inner;
    if (caretX - scroll_ < 0) scroll_ = caretX;
    p.pushClip(r.adjusted(2, 2, -2, -2));
    int ty = (r.h - Painter::metrics(f).lineHeight) / 2;
    if (hasFocus() && caret_ != anchor_) {
        size_t a = std::min(caret_, anchor_), b = std::max(caret_, anchor_);
        int xa = Painter::measure(text_.substr(0, a), f), xb = Painter::measure(text_.substr(0, b), f);
        p.fill(Rect(4 + xa - scroll_, ty, xb - xa, Painter::metrics(f).lineHeight), themeColor("select_bg"));
    }
    p.text(4 - scroll_, ty, text_, enabled() ? themeColor("input_fg") : themeColor("muted"), f);
    if (hasFocus()) p.fill(Rect(4 + caretX - scroll_, ty, 1, Painter::metrics(f).lineHeight), themeColor("input_fg"));
    p.popClip();
}

bool LineEdit::mouseDown(const MouseEvent& e) {
    caret_ = hit(e.x);
    if (!e.mods.shift) anchor_ = caret_;
    if (e.clicks >= 2) selectAll();
    update();
    return true;
}

bool LineEdit::mouseMove(const MouseEvent& e) {
    if (!e.buttonDown) return false;
    caret_ = hit(e.x);
    update();
    return true;
}

namespace {
// Printable keys arrive again as text input; text widgets claim them so that plain-key
// window shortcuts (F, G, R, ...) never fire while typing.
bool printableKey(int k, Mods m) { return !m.ctrl && !m.alt && k >= 0x20 && k < 0x7f; }
}  // namespace

bool LineEdit::claimsKey(int k, Mods m) const {
    if (printableKey(k, m)) return true;
    if (m.ctrl) return k == 'A' || k == 'C' || k == 'V' || k == 'X';
    return k == KeyLeft || k == KeyRight || k == KeyHome || k == KeyEnd || k == KeyBackspace || k == KeyDelete || k == KeyReturn;
}

bool LineEdit::deleteSelection() {
    if (caret_ == anchor_) return false;
    size_t a = std::min(caret_, anchor_), b = std::max(caret_, anchor_);
    text_.erase(a, b - a);
    caret_ = anchor_ = a;
    return true;
}

void LineEdit::insert(const std::string& s) {
    if (readOnly) return;
    deleteSelection();
    std::string clean;
    for (char c : s) if (c != '\n' && c != '\r') clean += c;
    text_.insert(caret_, clean);
    caret_ = anchor_ = caret_ + clean.size();
    changed_ = true;
    if (onChange) onChange();
    update();
}

bool LineEdit::key(int k, Mods m) {
    if (printableKey(k, m)) return true;  // handled by textInput()
    bool sel = m.shift;
    auto moveTo = [&](size_t pos) { caret_ = pos; if (!sel) anchor_ = caret_; update(); return true; };
    if (m.ctrl) {
        if (k == 'A') { selectAll(); return true; }
        if (k == 'C' || k == 'X') {
            if (caret_ == anchor_) return true;
            size_t a = std::min(caret_, anchor_), b = std::max(caret_, anchor_);
            Platform::instance().setClipboardText(text_.substr(a, b - a));
            if (k == 'X' && !readOnly) { deleteSelection(); changed_ = true; if (onChange) onChange(); update(); }
            return true;
        }
        if (k == 'V') { insert(Platform::instance().clipboardText()); return true; }
        return false;
    }
    switch (k) {
        case KeyLeft: return moveTo(!sel && caret_ != anchor_ ? std::min(caret_, anchor_) : prevChar(text_, caret_));
        case KeyRight: return moveTo(!sel && caret_ != anchor_ ? std::max(caret_, anchor_) : nextChar(text_, caret_));
        case KeyHome: return moveTo(0);
        case KeyEnd: return moveTo(text_.size());
        case KeyBackspace:
            if (readOnly) return true;
            if (!deleteSelection() && caret_ > 0) { size_t p = prevChar(text_, caret_); text_.erase(p, caret_ - p); caret_ = anchor_ = p; }
            changed_ = true;
            if (onChange) onChange();
            update();
            return true;
        case KeyDelete:
            if (readOnly) return true;
            if (!deleteSelection() && caret_ < text_.size()) text_.erase(caret_, nextChar(text_, caret_) - caret_);
            changed_ = true;
            if (onChange) onChange();
            update();
            return true;
        case KeyReturn:
            changed_ = false;
            if (onCommit) onCommit();
            return true;
    }
    return false;
}

bool LineEdit::textInput(const std::string& t) {
    if (readOnly) return false;
    insert(t);
    return true;
}

void LineEdit::focusChanged(bool f) {
    if (!f) {
        anchor_ = caret_;
        if (changed_) { changed_ = false; if (onCommit) onCommit(); }
    }
    update();
}

// ------------------------------------------------------------------ TextEdit
namespace {
bool overwriting = false;
}

bool overwriteMode() { return overwriting; }
void setOverwriteMode(bool on) { overwriting = on; }

size_t overwrittenLength(const std::string& text, size_t at, const std::string& typed) {
    size_t end = at;
    for (size_t i = 0; i < typed.size() && end < text.size() && text[end] != '\n' && text[end] != '\r'; i = nextChar(typed, i)) end = nextChar(text, end);
    return end - at;
}

TextEdit::TextEdit(Widget* parent, bool mono) : Widget(parent), mono_(mono) { focusable = true; }

FontSpec TextEdit::fontFor(size_t line) const {
    FontSpec f = mono_ ? monoFont() : uiFont();
    if (line < styles_.size() && styles_[line].custom) {
        if (styles_[line].size > 0) f.size = styles_[line].size;
        f.bold = styles_[line].bold;
    }
    return f;
}

int TextEdit::lineHeight(size_t line) const { return Painter::metrics(fontFor(line)).lineHeight; }

int TextEdit::lineTop(size_t line) const {
    if (styles_.empty()) return static_cast<int>(line) * lineHeight(0);
    int y = 0;
    for (size_t i = 0; i < line && i < lines_.size(); ++i) y += lineHeight(i);
    return y;
}

void TextEdit::setText(const std::string& t, bool resetUndo) {
    lines_.clear();
    size_t start = 0;
    for (;;) {
        size_t nl = t.find('\n', start);
        std::string l = t.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        lines_.push_back(l);
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    caret_ = anchor_ = Pos();
    scrollY_ = scrollX_ = 0;
    if (resetUndo) { undo_.clear(); redo_.clear(); }
    update();
}

std::string TextEdit::text() const {
    std::string out;
    for (size_t i = 0; i < lines_.size(); ++i) {
        if (i) out += '\n';
        out += lines_[i];
    }
    return out;
}

void TextEdit::append(const std::string& t) {
    if (lines_.size() == 1 && lines_[0].empty()) lines_[0] = t;
    else lines_.push_back(t);
    int total = lineTop(lines_.size());
    scrollY_ = std::max(0, total - height() + 4);
    update();
}

void TextEdit::snapshot(bool grouped) {
    double now = Application::instance().now();
    if (grouped && !undo_.empty() && now - lastTyping_ < 1.0) { lastTyping_ = now; return; }
    lastTyping_ = grouped ? now : 0;
    undo_.push_back({lines_, caret_});
    if (undo_.size() > 300) undo_.erase(undo_.begin());
    redo_.clear();
}

bool TextEdit::undo() {
    if (undo_.empty()) return false;
    redo_.push_back({lines_, caret_});
    lines_ = undo_.back().lines;
    caret_ = anchor_ = undo_.back().caret;
    undo_.pop_back();
    lastTyping_ = 0;
    changed();
    return true;
}

bool TextEdit::redo() {
    if (redo_.empty()) return false;
    undo_.push_back({lines_, caret_});
    lines_ = redo_.back().lines;
    caret_ = anchor_ = redo_.back().caret;
    redo_.pop_back();
    lastTyping_ = 0;
    changed();
    return true;
}

void TextEdit::changed() {
    caret_.line = std::min(caret_.line, lines_.size() - 1);
    caret_.col = std::min(caret_.col, lines_[caret_.line].size());
    anchor_.line = std::min(anchor_.line, lines_.size() - 1);
    anchor_.col = std::min(anchor_.col, lines_[anchor_.line].size());
    ensureCaretVisible();
    update();
    if (onChange) onChange();
}

bool TextEdit::deleteSelection() {
    if (caret_.line == anchor_.line && caret_.col == anchor_.col) return false;
    Pos a = less(caret_, anchor_) ? caret_ : anchor_, b = less(caret_, anchor_) ? anchor_ : caret_;
    lines_[a.line] = lines_[a.line].substr(0, a.col) + lines_[b.line].substr(b.col);
    lines_.erase(lines_.begin() + static_cast<long>(a.line) + 1, lines_.begin() + static_cast<long>(b.line) + 1);
    caret_ = anchor_ = a;
    return true;
}

void TextEdit::insertText(const std::string& s) {
    if (readOnly) return;
    deleteSelection();
    std::string rest = lines_[caret_.line].substr(caret_.col);
    lines_[caret_.line].erase(caret_.col);
    size_t start = 0;
    for (;;) {
        size_t nl = s.find('\n', start);
        std::string piece = s.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        if (!piece.empty() && piece.back() == '\r') piece.pop_back();
        lines_[caret_.line] += piece;
        caret_.col = lines_[caret_.line].size();
        if (nl == std::string::npos) break;
        lines_.insert(lines_.begin() + static_cast<long>(caret_.line) + 1, std::string());
        ++caret_.line;
        caret_.col = 0;
        start = nl + 1;
    }
    lines_[caret_.line] += rest;
    anchor_ = caret_;
    changed();
}

TextEdit::Pos TextEdit::hit(int x, int y) const {
    Pos p;
    y += scrollY_;
    int top = 0;
    p.line = lines_.size() - 1;
    for (size_t i = 0; i < lines_.size(); ++i) {
        int h = lineHeight(i);
        if (y < top + h) { p.line = i; break; }
        top += h;
    }
    const std::string& l = lines_[p.line];
    FontSpec f = fontFor(p.line);
    x += scrollX_ - 4;
    int bestD = 1 << 30;
    for (size_t i = 0;; i = nextChar(l, i)) {
        int d = std::abs(Painter::measure(l.substr(0, i), f) - x);
        if (d < bestD) { bestD = d; p.col = i; }
        if (i >= l.size()) break;
    }
    return p;
}

void TextEdit::ensureCaretVisible() {
    int top = lineTop(caret_.line), h = lineHeight(caret_.line);
    int viewH = height() - 4 - kBar;
    if (top < scrollY_) scrollY_ = top;
    if (top + h > scrollY_ + viewH) scrollY_ = top + h - viewH;
    int cx = Painter::measure(lines_[caret_.line].substr(0, caret_.col), fontFor(caret_.line));
    int viewW = width() - 8 - kBar;
    if (cx - scrollX_ > viewW) scrollX_ = cx - viewW + 20;
    if (cx < scrollX_) scrollX_ = std::max(0, cx - 20);
}

void TextEdit::paint(Painter& p) {
    Rect r(0, 0, width(), height());
    Color bg = paper ? themeColor("paper_bg") : themeColor("input_bg");
    Color fg = paper ? themeColor("paper_fg") : themeColor("input_fg");
    p.fill(r, bg);
    p.frame(r, hasFocus() ? themeColor("select_bg") : themeColor("border"));
    Rect view = r.adjusted(2, 2, -kBar - 1, -2);
    p.pushClip(view);
    Pos a = less(caret_, anchor_) ? caret_ : anchor_, b = less(caret_, anchor_) ? anchor_ : caret_;
    bool hasSel = less(a, b);
    int y = -scrollY_ + 2;
    for (size_t i = 0; i < lines_.size(); ++i) {
        int h = lineHeight(i);
        if (y + h >= 0 && y < r.h) {
            FontSpec f = fontFor(i);
            const std::string& l = lines_[i];
            if (hasSel && i >= a.line && i <= b.line) {
                size_t c0 = i == a.line ? a.col : 0, c1 = i == b.line ? b.col : l.size();
                int x0 = Painter::measure(l.substr(0, c0), f), x1 = Painter::measure(l.substr(0, c1), f) + (i != b.line ? 6 : 0);
                p.fill(Rect(4 + x0 - scrollX_, y, x1 - x0, h), themeColor("select_bg"));
            }
            Color c = (i < styles_.size() && styles_[i].custom) ? styles_[i].color : fg;
            p.text(4 - scrollX_, y, l, c, f);
            if (hasFocus() && !readOnly && i == caret_.line) {
                int cx = Painter::measure(l.substr(0, caret_.col), f);
                if (overwriteMode() && !hasSel) {
                    std::string under = l.substr(caret_.col, nextChar(l, caret_.col) - caret_.col);
                    int w = Painter::measure(under.empty() ? " " : under, f);
                    p.fill(Rect(4 + cx - scrollX_, y, std::max(3, w), h), fg);
                    p.text(4 + cx - scrollX_, y, under, bg, f);
                } else {
                    p.fill(Rect(4 + cx - scrollX_, y, 1, h), fg);
                }
            }
        }
        y += h;
        if (y > r.h) break;
    }
    p.popClip();
    int total = lineTop(lines_.size());
    drawScrollbar(p, Rect(r.w - kBar - 1, 1, kBar, r.h - 2), total, r.h - 4, std::min(scrollY_, std::max(0, total - (r.h - 4))));
}

bool TextEdit::mouseDown(const MouseEvent& e) {
    if (e.x > width() - kBar - 2) {
        draggingBar_ = true;
        scrollY_ = scrollFromBar(e.y, Rect(0, 1, kBar, height() - 2), lineTop(lines_.size()), height() - 4);
        update();
        return true;
    }
    caret_ = hit(e.x, e.y);
    if (!e.mods.shift) anchor_ = caret_;
    if (e.clicks == 2) {  // select word
        const std::string& l = lines_[caret_.line];
        size_t s0 = caret_.col, s1 = caret_.col;
        auto word = [&](size_t i) { unsigned char c = static_cast<unsigned char>(l[i]); return std::isalnum(c) || c == '_' || c >= 0x80; };
        while (s0 > 0 && word(s0 - 1)) --s0;
        while (s1 < l.size() && word(s1)) ++s1;
        anchor_ = {caret_.line, s0};
        caret_.col = s1;
    }
    dragging_ = true;
    update();
    return true;
}

bool TextEdit::mouseMove(const MouseEvent& e) {
    if (draggingBar_ && e.buttonDown) {
        scrollY_ = scrollFromBar(e.y, Rect(0, 1, kBar, height() - 2), lineTop(lines_.size()), height() - 4);
        update();
        return true;
    }
    if (!dragging_ || !e.buttonDown) return false;
    caret_ = hit(e.x, e.y);
    ensureCaretVisible();
    update();
    return true;
}

bool TextEdit::mouseUp(const MouseEvent&) {
    dragging_ = draggingBar_ = false;
    return true;
}

bool TextEdit::wheel(int steps, int, int, Mods) {
    int total = lineTop(lines_.size());
    scrollY_ = std::max(0, std::min(std::max(0, total - height() + 8), scrollY_ - steps * 3 * lineHeight(0)));
    update();
    return true;
}

bool TextEdit::claimsKey(int k, Mods m) const {
    if (printableKey(k, m)) return !readOnly;
    if (k == KeyInsert) return m.ctrl || !readOnly;
    if (m.ctrl) return k == 'A' || k == 'C' || (!readOnly && (k == 'V' || k == 'X' || k == 'Z' || k == 'Y'));
    return k == KeyLeft || k == KeyRight || k == KeyUp || k == KeyDown || k == KeyHome || k == KeyEnd || k == KeyPageUp ||
           k == KeyPageDown || k == KeyBackspace || k == KeyDelete || k == KeyReturn || (k == KeyTab && !readOnly);
}

bool TextEdit::key(int k, Mods m) {
    if (printableKey(k, m)) return !readOnly;  // handled by textInput()
    if (k == KeyInsert) {  // with Ctrl or Shift: copy and paste
        if (!m.ctrl && readOnly) return false;
        if (m.ctrl || m.shift) {
            Mods ctrl;
            ctrl.ctrl = true;
            return key(m.ctrl ? 'C' : 'V', ctrl);
        }
        setOverwriteMode(!overwriteMode());
        update();
        return true;
    }
    bool sel = m.shift;
    auto finish = [&]() { if (!sel) anchor_ = caret_; ensureCaretVisible(); update(); return true; };
    if (m.ctrl) {
        if (k == 'A') { anchor_ = Pos(); caret_ = {lines_.size() - 1, lines_.back().size()}; update(); return true; }
        if (k == 'C' || k == 'X') {
            Pos a = less(caret_, anchor_) ? caret_ : anchor_, b = less(caret_, anchor_) ? anchor_ : caret_;
            if (!less(a, b)) return true;
            std::string s;
            for (size_t i = a.line; i <= b.line; ++i) {
                size_t c0 = i == a.line ? a.col : 0, c1 = i == b.line ? b.col : lines_[i].size();
                s += lines_[i].substr(c0, c1 - c0);
                if (i != b.line) s += '\n';
            }
            Platform::instance().setClipboardText(s);
            if (k == 'X' && !readOnly) { snapshot(false); deleteSelection(); changed(); }
            return true;
        }
        if (readOnly) return false;
        if (k == 'V') { snapshot(false); insertText(Platform::instance().clipboardText()); return true; }
        if (k == 'Z') return undo() || true;
        if (k == 'Y') return redo() || true;
        return false;
    }
    switch (k) {
        case KeyLeft:
            if (caret_.col > 0) caret_.col = prevChar(lines_[caret_.line], caret_.col);
            else if (caret_.line > 0) { --caret_.line; caret_.col = lines_[caret_.line].size(); }
            return finish();
        case KeyRight:
            if (caret_.col < lines_[caret_.line].size()) caret_.col = nextChar(lines_[caret_.line], caret_.col);
            else if (caret_.line + 1 < lines_.size()) { ++caret_.line; caret_.col = 0; }
            return finish();
        case KeyUp:
        case KeyDown:
        case KeyPageUp:
        case KeyPageDown: {
            int x = Painter::measure(lines_[caret_.line].substr(0, caret_.col), fontFor(caret_.line)) + 4 - scrollX_;
            int page = std::max(1, (height() - 8) / std::max(1, lineHeight(0)));
            long n = k == KeyUp ? -1 : k == KeyDown ? 1 : k == KeyPageUp ? -page : page;
            long target = std::max(0L, std::min(static_cast<long>(lines_.size()) - 1, static_cast<long>(caret_.line) + n));
            caret_ = hit(x, lineTop(static_cast<size_t>(target)) - scrollY_ + 1);
            return finish();
        }
        case KeyHome: caret_.col = 0; return finish();
        case KeyEnd: caret_.col = lines_[caret_.line].size(); return finish();
    }
    if (readOnly) return false;
    switch (k) {
        case KeyBackspace:
            snapshot(true);
            if (!deleteSelection()) {
                if (caret_.col > 0) {
                    size_t p = prevChar(lines_[caret_.line], caret_.col);
                    lines_[caret_.line].erase(p, caret_.col - p);
                    caret_.col = p;
                } else if (caret_.line > 0) {
                    caret_.col = lines_[caret_.line - 1].size();
                    lines_[caret_.line - 1] += lines_[caret_.line];
                    lines_.erase(lines_.begin() + static_cast<long>(caret_.line));
                    --caret_.line;
                }
            }
            anchor_ = caret_;
            changed();
            return true;
        case KeyDelete:
            snapshot(true);
            if (!deleteSelection()) {
                std::string& l = lines_[caret_.line];
                if (caret_.col < l.size()) l.erase(caret_.col, nextChar(l, caret_.col) - caret_.col);
                else if (caret_.line + 1 < lines_.size()) {
                    l += lines_[caret_.line + 1];
                    lines_.erase(lines_.begin() + static_cast<long>(caret_.line) + 1);
                }
            }
            anchor_ = caret_;
            changed();
            return true;
        case KeyReturn: {
            snapshot(false);
            // Keep the current line's indentation.
            std::string indent;
            for (char c : lines_[caret_.line]) { if (c == ' ' || c == '\t') indent += c; else break; }
            insertText("\n" + indent);
            if (onTyped) onTyped("\n");
            return true;
        }
        case KeyTab:
            snapshot(true);
            insertText("    ");
            if (onTyped) onTyped("    ");
            return true;
    }
    return false;
}

bool TextEdit::textInput(const std::string& t) {
    if (readOnly) return false;
    snapshot(true);
    if (overwriteMode() && caret_.line == anchor_.line && caret_.col == anchor_.col) {
        std::string& l = lines_[caret_.line];
        l.erase(caret_.col, overwrittenLength(l, caret_.col, t));
    }
    insertText(t);
    if (onTyped) onTyped(t);
    return true;
}

bool TextEdit::find(const std::string& needle) {
    if (needle.empty()) return false;
    Pos start = less(caret_, anchor_) ? anchor_ : caret_;
    for (size_t pass = 0; pass < 2; ++pass) {
        for (size_t i = pass == 0 ? start.line : 0; i < lines_.size(); ++i) {
            size_t from = (pass == 0 && i == start.line) ? start.col : 0;
            size_t at = lines_[i].find(needle, from);
            if (at != std::string::npos) {
                anchor_ = {i, at};
                caret_ = {i, at + needle.size()};
                ensureCaretVisible();
                update();
                return true;
            }
        }
    }
    return false;
}

// ------------------------------------------------------------------ ListBox
ListBox::ListBox(Widget* parent) : Widget(parent) { focusable = true; }

int ListBox::rowHeight() const { return Painter::metrics(uiFont()).lineHeight + 4; }

void ListBox::setItems(const std::vector<std::string>& items) {
    items_ = items;
    marked_.assign(items_.size(), 0);
    if (current_ >= static_cast<int>(items_.size())) current_ = -1;
    update();
}

std::vector<int> ListBox::selectedRows() const {
    std::vector<int> rows;
    if (!multiSelect) {
        if (current_ >= 0) rows.push_back(current_);
        return rows;
    }
    for (size_t i = 0; i < marked_.size(); ++i) if (marked_[i]) rows.push_back(static_cast<int>(i));
    return rows;
}

void ListBox::setSelectedRows(const std::vector<int>& rows, int current) {
    marked_.assign(items_.size(), 0);
    for (int r : rows) if (r >= 0 && r < static_cast<int>(items_.size())) marked_[r] = 1;
    setCurrent(current);
}

void ListBox::selectionChanged() {
    update();
    if (onSelectionChanged) onSelectionChanged(selectedRows(), current_);
    if (onSelect && current_ >= 0) onSelect(current_);
}

void ListBox::setCurrent(int i) {
    current_ = (i >= 0 && i < static_cast<int>(items_.size())) ? i : -1;
    int rh = rowHeight();
    if (current_ >= 0 && height() > 0) {
        if (current_ * rh < scroll_) scroll_ = current_ * rh;
        if ((current_ + 1) * rh > scroll_ + height() - 4) scroll_ = (current_ + 1) * rh - height() + 4;
    }
    update();
}

void ListBox::paint(Painter& p) {
    Rect r(0, 0, width(), height());
    p.fill(r, themeColor("input_bg"));
    p.frame(r, hasFocus() ? themeColor("select_bg") : themeColor("border"));
    int rh = rowHeight();
    scroll_ = std::max(0, std::min(scroll_, static_cast<int>(items_.size()) * rh + 4 - r.h));
    p.pushClip(r.adjusted(1, 1, -kBar - 1, -1));
    for (size_t i = 0; i < items_.size(); ++i) {
        int y = 2 + static_cast<int>(i) * rh - scroll_;
        if (y + rh < 0 || y > r.h) continue;
        bool sel = multiSelect ? (i < marked_.size() && marked_[i]) : static_cast<int>(i) == current_;
        if (sel) p.fill(Rect(1, y, r.w - kBar - 2, rh), themeColor("select_bg"));
        p.textIn(Rect(5, y, r.w - kBar - 10, rh), items_[i], sel ? themeColor("select_fg") : themeColor("input_fg"), uiFont());
    }
    p.popClip();
    drawScrollbar(p, Rect(r.w - kBar - 1, 1, kBar, r.h - 2), static_cast<int>(items_.size()) * rh + 4, r.h, scroll_);
}

bool ListBox::mouseDown(const MouseEvent& e) {
    int rh = rowHeight();
    if (e.x > width() - kBar - 2) {
        dragBar_ = true;
        scroll_ = scrollFromBar(e.y, Rect(0, 1, kBar, height() - 2), static_cast<int>(items_.size()) * rh + 4, height());
        update();
        return true;
    }
    int i = (e.y - 2 + scroll_) / rh;
    bool onRow = i >= 0 && i < static_cast<int>(items_.size());
    if (marked_.size() != items_.size()) marked_.assign(items_.size(), 0);
    if (e.button == MouseButton::Right) {
        // The row under the cursor joins (or becomes) the selection, then the item menu opens.
        if (onRow && !(multiSelect ? marked_[i] : current_ == i)) {
            marked_.assign(items_.size(), 0);
            marked_[i] = 1;
            current_ = anchor_ = i;
            selectionChanged();
        }
        Rect g = globalRect();
        if (onContextMenu) onContextMenu(onRow ? i : -1, g.x + e.x, g.y + e.y);
        return true;
    }
    if (onRow) {
        if (multiSelect && e.mods.ctrl) {
            marked_[i] = !marked_[i];
            anchor_ = i;
        } else if (multiSelect && e.mods.shift && anchor_ >= 0) {
            marked_.assign(items_.size(), 0);
            for (int k = std::min(anchor_, i); k <= std::max(anchor_, i); ++k) marked_[k] = 1;
        } else {
            marked_.assign(items_.size(), 0);
            marked_[i] = 1;
            anchor_ = i;
        }
        current_ = i;
        selectionChanged();
        if (e.clicks >= 2 && onActivate) onActivate(i);
    }
    return true;
}

bool ListBox::mouseMove(const MouseEvent& e) {
    if (dragBar_ && e.buttonDown) {
        scroll_ = scrollFromBar(e.y, Rect(0, 1, kBar, height() - 2), static_cast<int>(items_.size()) * rowHeight() + 4, height());
        update();
        return true;
    }
    dragBar_ = false;
    return false;
}

bool ListBox::wheel(int steps, int, int, Mods) {
    int maxS = std::max(0, static_cast<int>(items_.size()) * rowHeight() + 4 - height());
    scroll_ = std::max(0, std::min(maxS, scroll_ - steps * 3 * rowHeight()));
    update();
    return true;
}

bool ListBox::key(int k, Mods) {
    if (items_.empty()) return false;
    if (k == KeyUp || k == KeyDown) {
        int n = std::max(0, std::min(static_cast<int>(items_.size()) - 1, current_ + (k == KeyUp ? -1 : 1)));
        marked_.assign(items_.size(), 0);
        if (n < static_cast<int>(marked_.size())) marked_[n] = 1;
        anchor_ = n;
        setCurrent(n);
        selectionChanged();
        return true;
    }
    if (k == KeyReturn && current_ >= 0 && onActivate) { onActivate(current_); return true; }
    return false;
}

// ------------------------------------------------------------------ popup list / menus
namespace {
class PopupList : public Widget {
public:
    PopupList(std::vector<MenuItem> items, PopupOptions opt) : Widget(nullptr), items_(std::move(items)), opt_(std::move(opt)) {
        if (opt_.highlightFirst) step(1);
    }
    ~PopupList() override { if (opt_.onClose) opt_.onClose(); }
    int rowH() const { return Painter::metrics(uiFont()).lineHeight + 8; }
    int preferredWidth() const {
        int w = 120;
        for (auto& it : items_) w = std::max(w, Painter::measure(it.label, uiFont()) + Painter::measure(it.shortcut, uiFont()) + 60);
        return w;
    }
    int preferredHeight() const {
        int h = 4;
        for (auto& it : items_) h += it.separator ? 7 : rowH();
        return h;
    }
    // Lists taller than the window scroll (wheel, arrow keys).
    void scrollTo(int y) { scroll_ = std::max(0, std::min(preferredHeight() - height(), y)); update(); }
    bool wheel(int steps, int, int, Mods) override { scrollTo(scroll_ - steps * 3 * rowH()); return true; }
    void showHot() {
        int top = 2;
        for (int i = 0; i < hot_; ++i) top += items_[static_cast<size_t>(i)].separator ? 7 : rowH();
        if (height() <= 0) return;  // not placed yet
        if (top < scroll_) scrollTo(top - 2);
        if (top + rowH() > scroll_ + height()) scrollTo(top + rowH() + 2 - height());
    }
    void layout() override {
        for (size_t i = 0; i < items_.size(); ++i) if (items_[i].radio && items_[i].checked && items_[i].checked()) {
            int hot = hot_;
            hot_ = static_cast<int>(i);
            showHot();
            hot_ = hot;
        }
    }
    int indexAt(int y) const {
        int top = 2 - scroll_;
        for (size_t i = 0; i < items_.size(); ++i) {
            int h = items_[i].separator ? 7 : rowH();
            if (y >= top && y < top + h) return items_[i].separator ? -1 : static_cast<int>(i);
            top += h;
        }
        return -1;
    }
    void paint(Painter& p) override {
        Rect r(0, 0, width(), height());
        p.fill(r, themeColor("menu_bg"));
        int top = 2 - scroll_;
        for (size_t i = 0; i < items_.size(); ++i) {
            const MenuItem& it = items_[i];
            if (it.separator) { p.fill(Rect(6, top + 3, r.w - 12, 1), themeColor("border")); top += 7; continue; }
            bool hot = static_cast<int>(i) == hot_ && it.enabled;
            Rect row(1, top, r.w - 2, rowH());
            if (hot) p.fill(row, themeColor("menu_active_bg"));
            Color fg = !it.enabled ? themeColor("muted") : hot ? themeColor("menu_active_fg") : themeColor("menu_fg");
            if (it.checked && it.checked()) p.textIn(Rect(6, top, 18, row.h), it.radio ? "\xE2\x97\x8F" : "\xE2\x9C\x93", fg, uiFont(), AlignCenter);
            p.textIn(Rect(28, top, r.w - 40, row.h), it.label, fg, uiFont());
            if (!it.shortcut.empty()) p.textIn(Rect(28, top, r.w - 40, row.h), it.shortcut, fg, uiFont(), AlignRight);
            top += rowH();
        }
        p.frame(r, themeColor("border"));
    }
    bool mouseMove(const MouseEvent& e) override {
        int i = indexAt(e.y);
        if (i != hot_) { hot_ = i; update(); }
        return true;
    }
    bool mouseDown(const MouseEvent&) override { return true; }
    bool mouseUp(const MouseEvent& e) override {
        int i = indexAt(e.y);
        if (i >= 0 && items_[i].enabled) trigger(i);
        return true;
    }
    bool selectable(int i) const { return !items_[i].separator && items_[i].enabled; }
    // Moves the highlight to the next selectable item in direction dir (wraps).
    void step(int dir) {
        int n = static_cast<int>(items_.size());
        for (int s = 1; s <= n; ++s) {
            int i = ((hot_ < 0 ? (dir < 0 ? 0 : -1) : hot_) + dir * s + n * 4) % n;
            if (selectable(i)) { hot_ = i; break; }
        }
        showHot();
        update();
    }
    bool key(int k, Mods m) override {
        switch (k) {
            case KeyUp: step(-1); return true;
            case KeyDown: step(1); return true;
            case KeyHome: hot_ = -1; step(1); return true;
            case KeyEnd: hot_ = -1; step(-1); return true;
            case KeyReturn:
            case ' ':
                if (hot_ >= 0 && selectable(hot_)) trigger(hot_);
                return true;
            case KeyLeft:
            case KeyRight:
            case KeyTab:
                if (opt_.onSideways) {
                    int dir = k == KeyLeft || (k == KeyTab && m.shift) ? -1 : 1;
                    auto sideways = opt_.onSideways;  // this popup is replaced (deleted) by the call
                    sideways(dir);
                }
                return true;
        }
        return false;
    }
    void trigger(int i) {
        auto action = items_[i].action;
        auto before = opt_.beforeAction;
        Window* w = window();
        if (w) w->closePopup();  // deletes this
        if (before) before();
        if (action) action();
    }
    int hot_ = -1;
private:
    int scroll_ = 0;
    std::vector<MenuItem> items_;
    PopupOptions opt_;
};
}  // namespace

void popupMenu(Window* w, int x, int y, std::vector<MenuItem> items, std::function<void()> onClose) {
    PopupOptions o;
    o.onClose = std::move(onClose);
    popupMenu(w, x, y, std::move(items), std::move(o));
}

void popupMenu(Window* w, int x, int y, std::vector<MenuItem> items, PopupOptions options) {
    auto* p = new PopupList(std::move(items), std::move(options));
    int pw = p->preferredWidth(), ph = std::min(p->preferredHeight(), w->height());  // a longer one scrolls
    x = std::max(0, std::min(x, w->width() - pw));
    if (y + ph > w->height()) y = std::max(0, w->height() - ph);
    p->setGeometry(x, y, pw, ph);
    w->openPopup(p);
}

// ------------------------------------------------------------------ ComboBox
namespace {
class DropBox : public Widget {
public:
    DropBox(ComboBox& owner, std::function<void(int)> choose) : Widget(nullptr), owner_(owner), choose_(std::move(choose)) {
        build();
        hot_ = rowOf(owner_.current());
    }
    int rowH() const { return Painter::metrics(uiFont()).lineHeight + 8; }
    int total() const { return static_cast<int>(rows_.size()) * rowH(); }
    int preferredHeight() const { return std::min(kMostRows, static_cast<int>(rows_.size())) * rowH() + 2; }
    int preferredWidth(int atLeast) const {
        int w = 0;
        for (const auto& t : owner_.items()) w = std::max(w, Painter::measure(t, uiFont()));
        return std::max(atLeast, std::min(w, 360) + 34 + (owner_.useFavorites ? kStar : 0) + kBar);
    }
    // Favorites are what the user wants to see first.
    void layout() override { if (!owner_.useFavorites || owner_.favorites.empty()) show(hot_, true); }

    void paint(Painter& p) override {
        Rect r(0, 0, width(), height());
        p.fill(r, themeColor("menu_bg"));
        int rh = rowH(), right = textRight();
        p.pushClip(r.adjusted(1, 1, -1, -1));
        for (int i = scroll_ / rh; i < static_cast<int>(rows_.size()); ++i) {
            int top = 1 + i * rh - scroll_;
            if (top >= r.h) break;
            const Row& row = rows_[static_cast<size_t>(i)];
            if (row.item < 0) {
                p.textIn(Rect(8, top, right - 8, rh), row.heading, themeColor("heading"), uiFont(-1, true));
                continue;
            }
            bool hot = i == hot_;
            if (hot) p.fill(Rect(1, top, right - 1, rh), themeColor("menu_active_bg"));
            Color fg = themeColor(hot ? "menu_active_fg" : "menu_fg");
            if (row.item == owner_.current()) p.textIn(Rect(5, top, 16, rh), "\xE2\x97\x8F", fg, uiFont(-2), AlignCenter);
            p.textIn(Rect(24, top, right - 28 - (hasStar(row) ? kStar : 0), rh), text(row), fg, uiFont());
            if (hasStar(row)) star(p, right - kStar / 2, top + rh / 2, favorite(text(row)), hot ? fg : themeColor(favorite(text(row)) ? "heading" : "muted"));
        }
        p.popClip();
        if (scrolls()) drawScrollbar(p, bar(), total(), height() - 2, scroll_);
        p.frame(r, themeColor("border"));
    }

    bool wheel(int steps, int, int, Mods) override { scrollTo(scroll_ - steps * 3 * rowH()); return true; }
    bool mouseMove(const MouseEvent& e) override {
        if (drag_ && e.buttonDown) { scrollTo(scrollFromBar(e.y, bar(), total(), height() - 2)); return true; }
        int i = rowAt(e.x, e.y);
        if (i >= 0 && i != hot_) { hot_ = i; update(); }
        return true;
    }
    bool mouseDown(const MouseEvent& e) override {
        drag_ = scrolls() && e.x >= textRight();
        if (drag_) scrollTo(scrollFromBar(e.y, bar(), total(), height() - 2));
        return true;
    }
    bool mouseUp(const MouseEvent& e) override {
        bool dragged = drag_;
        drag_ = false;
        int i = dragged ? -1 : rowAt(e.x, e.y);
        if (i < 0) return true;
        if (hasStar(rows_[static_cast<size_t>(i)]) && e.x >= textRight() - kStar) toggle(i);
        else accept(i);  // deletes this
        return true;
    }
    bool key(int k, Mods m) override {
        int page = std::max(1, height() / rowH() - 1), last = static_cast<int>(rows_.size()) - 1;
        switch (k) {
            case KeyUp: step(hot_ - 1, -1); return true;
            case KeyDown: step(hot_ + 1, 1); return true;
            case KeyPageUp: step(std::max(0, hot_ - page), 1); return true;
            case KeyPageDown: step(std::min(last, hot_ + page), -1); return true;
            case KeyHome: step(0, 1); return true;
            case KeyEnd: step(last, -1); return true;
            case KeyReturn: if (hot_ >= 0) accept(hot_); return true;
        }
        if (m.ctrl || m.alt || k < 0x20 || k >= 0x7F) return false;
        if (Application::instance().now() - typedAt_ > 1.0) typed_.clear();
        std::string search = typed_ + static_cast<char>(k);
        int found = k == ' ' && typed_.empty() ? -1 : find(search);
        if (k == ' ' && found < 0) {  // not part of a name
            if (hot_ >= 0 && hasStar(rows_[static_cast<size_t>(hot_)])) toggle(hot_);
            return true;
        }
        typed_ = search;
        typedAt_ = Application::instance().now();
        if (found >= 0) step(found, 1);
        return true;
    }

private:
    struct Row {
        int item;             // -1: a heading
        std::string heading;
        bool top = false;     // in the list of favorites
    };
    static constexpr int kMostRows = 14, kStar = 26;

    void build() {
        rows_.clear();
        const auto& items = owner_.items();
        int n = static_cast<int>(items.size()), first = owner_.useFavorites ? std::min(n, owner_.firstFavorite) : 0;
        std::vector<int> top;
        if (owner_.useFavorites)
            for (int i = first; i < n; ++i) if (favorite(items[static_cast<size_t>(i)])) top.push_back(i);
        for (int i = 0; i < first; ++i) rows_.push_back({i, ""});
        if (!top.empty()) rows_.push_back({-1, owner_.favoritesTitle});
        for (int i : top) rows_.push_back({i, "", true});
        if (!top.empty()) rows_.push_back({-1, owner_.othersTitle});
        for (int i = first; i < n; ++i) rows_.push_back({i, ""});
    }
    int find(const std::string& start) const {
        auto plain = [](std::string t) {  // '_' needs Shift, '-' finds it too
            for (char& c : t) c = c == '_' ? '-' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return t;
        };
        for (size_t i = 0; i < rows_.size(); ++i)  // favorites come again below
            if (rows_[i].item >= 0 && !rows_[i].top && plain(text(rows_[i]).substr(0, start.size())) == plain(start)) return static_cast<int>(i);
        return -1;
    }
    const std::string& text(const Row& r) const { return owner_.items()[static_cast<size_t>(r.item)]; }
    bool favorite(const std::string& t) const { return std::find(owner_.favorites.begin(), owner_.favorites.end(), t) != owner_.favorites.end(); }
    bool hasStar(const Row& r) const { return owner_.useFavorites && r.item >= owner_.firstFavorite; }
    bool scrolls() const { return total() > height() - 2; }
    int textRight() const { return width() - 1 - (scrolls() ? kBar : 0); }
    Rect bar() const { return Rect(width() - kBar - 1, 1, kBar, height() - 2); }
    int rowOf(int item) const {
        for (size_t i = 0; i < rows_.size(); ++i) if (rows_[i].item == item && item >= 0) return static_cast<int>(i);
        return -1;
    }
    int rowAt(int x, int y) const {
        int i = (y - 1 + scroll_) / rowH();
        bool inside = x >= 0 && x < textRight() && y >= 1 && y < height() - 1 && i < static_cast<int>(rows_.size());
        return inside && rows_[static_cast<size_t>(i)].item >= 0 ? i : -1;
    }
    void scrollTo(int y) { scroll_ = std::max(0, std::min(total() - (height() - 2), y)); update(); }
    void show(int row, bool middle) {
        if (row < 0 || height() <= 2) return;
        int top = row * rowH(), page = height() - 2;
        if (top >= scroll_ && top + rowH() <= scroll_ + page) return;
        scrollTo(middle ? top - page / 2 : top < scroll_ ? top : top + rowH() - page);
        update();
    }
    void step(int row, int dir) {  // to the next item from `row` on
        while (row >= 0 && row < static_cast<int>(rows_.size()) && rows_[static_cast<size_t>(row)].item < 0) row += dir;
        if (row < 0 || row >= static_cast<int>(rows_.size())) return;
        hot_ = row;
        show(hot_, false);
        update();
    }
    void toggle(int row) {
        Row r = rows_[static_cast<size_t>(row)];
        std::string t = text(r);
        typed_.clear();
        auto it = std::find(owner_.favorites.begin(), owner_.favorites.end(), t);
        if (it != owner_.favorites.end()) owner_.favorites.erase(it);
        else owner_.favorites.push_back(t);
        int before = static_cast<int>(rows_.size());
        build();
        // The list does not move under the mouse, although rows are added or removed at its top.
        int moved = static_cast<int>(rows_.size()) - before;
        if (!r.top) { hot_ = row + moved; scrollTo(scroll_ + moved * rowH()); }
        else { hot_ = -1; scrollTo(scroll_); }
        if (owner_.onFavorites) owner_.onFavorites();
        update();
    }
    void accept(int row) {
        int item = rows_[static_cast<size_t>(row)].item;
        auto choose = choose_;
        if (Window* w = window()) w->closePopup();  // deletes this
        choose(item);
    }
    static void star(Painter& p, int cx, int cy, bool full, Color c) {
        std::vector<std::pair<int, int>> pts;
        for (int i = 0; i < 10; ++i) {
            double a = -1.5708 + i * 0.628319, r = i % 2 ? 3.2 : 7.5;
            pts.push_back({cx + static_cast<int>(std::lround(r * std::cos(a))), cy + static_cast<int>(std::lround(r * std::sin(a)))});
        }
        if (full) p.fillPolygon(pts, c);
        pts.push_back(pts.front());
        p.polyline(pts, c);
    }

    ComboBox& owner_;
    std::function<void(int)> choose_;
    std::vector<Row> rows_;
    int hot_ = -1, scroll_ = 0;
    bool drag_ = false;
    std::string typed_;
    double typedAt_ = -10;
};
}  // namespace

ComboBox::ComboBox(Widget* parent, const std::vector<std::string>& items) : Widget(parent), items_(items) {
    focusable = true;
    font = uiFont();
}

void ComboBox::paint(Painter& p) {
    Rect r(0, 0, width(), height());
    p.fill(r, themeColor("input_bg"));
    p.frame(r, hasFocus() ? themeColor("select_bg") : themeColor("border"));
    std::string t = current_ >= 0 && current_ < static_cast<int>(items_.size()) ? items_[current_] : "";
    p.textIn(Rect(6, 0, r.w - 26, r.h), t, enabled() ? themeColor("input_fg") : themeColor("muted"), font);
    int cx = r.w - 12, cy = r.h / 2;
    p.fillPolygon({{cx - 4, cy - 2}, {cx + 4, cy - 2}, {cx, cy + 3}}, themeColor("input_fg"));
}

void ComboBox::choose(int i) {
    if (i < 0 || i >= static_cast<int>(items_.size())) return;
    current_ = i;
    update();
    if (onChange) onChange(i);
}

bool ComboBox::mouseDown(const MouseEvent& e) {
    if (e.button != MouseButton::Left) return false;
    open();
    return true;
}

void ComboBox::open() {
    if (onOpen) onOpen();
    Window* w = window();
    if (!w || items_.empty()) return;
    auto* box = new DropBox(*this, [this](int i) { choose(i); });
    Rect g = globalRect();
    int want = box->preferredHeight(), below = w->height() - g.bottom() - 4, above = g.y - 4;
    int h = std::min(want, std::max(below, above)), bw = std::min(box->preferredWidth(width()), w->width());
    box->setGeometry(std::max(0, std::min(g.x, w->width() - bw)), h <= below ? g.bottom() : g.y - h, bw, h);
    w->openPopup(box);
}

bool ComboBox::key(int k, Mods m) {
    if (k == KeyReturn || k == ' ' || (k == KeyDown && m.alt)) { open(); return true; }
    if (k == KeyUp) { choose(current_ - 1); return true; }
    if (k == KeyDown) { choose(current_ + 1); return true; }
    return false;
}

// ------------------------------------------------------------------ Slider
Slider::Slider(Widget* parent, int lo, int hi) : Widget(parent), lo_(lo), hi_(hi), value_(lo) { focusable = true; }

void Slider::setValue(int v) { value_ = std::max(lo_, std::min(hi_, v)); update(); }

int Slider::fromX(int x) const {
    double f = static_cast<double>(x - 6) / std::max(1, width() - 12);
    return std::max(lo_, std::min(hi_, lo_ + static_cast<int>(std::lround(f * (hi_ - lo_)))));
}

void Slider::paint(Painter& p) {
    int cy = height() / 2;
    p.fill(Rect(6, cy - 2, width() - 12, 4), themeColor("trough"));
    int x = 6 + (width() - 12) * (value_ - lo_) / std::max(1, hi_ - lo_);
    Rect knob(x - 6, cy - 8, 12, 16);
    p.fill(knob, enabled() ? themeColor("button_bg") : themeColor("bg"));
    p.frame(knob, hasFocus() ? themeColor("select_bg") : themeColor("border"));
}

bool Slider::mouseDown(const MouseEvent& e) {
    drag_ = true;
    setValue(fromX(e.x));
    if (onChange) onChange(value_, false);
    return true;
}

bool Slider::mouseMove(const MouseEvent& e) {
    if (!drag_ || !e.buttonDown) return false;
    int v = fromX(e.x);
    if (v != value_) { setValue(v); if (onChange) onChange(value_, false); }
    return true;
}

bool Slider::mouseUp(const MouseEvent&) {
    if (drag_ && onChange) onChange(value_, true);
    drag_ = false;
    return true;
}

bool Slider::key(int k, Mods) {
    int step = std::max(1, (hi_ - lo_) / 20);
    if (k == KeyLeft || k == KeyRight) {
        setValue(value_ + (k == KeyLeft ? -step : step));
        if (onChange) onChange(value_, true);
        return true;
    }
    return false;
}

// ------------------------------------------------------------------ ProgressBar / GroupBox
void ProgressBar::paint(Painter& p) {
    Rect r(0, 0, width(), height());
    p.fill(r, themeColor("trough"));
    p.frame(r, themeColor("border"));
    if (total_ > 0) p.fill(Rect(1, 1, (r.w - 2) * std::min(value_, total_) / total_, r.h - 2), themeColor("accent_bg"));
}

void GroupBox::paint(Painter& p) {
    FontSpec f = uiFont(0, true);
    int th = Painter::metrics(f).lineHeight;
    int tw = Painter::measure(title_, f);
    Color b = themeColor("border");
    int y = th / 2;
    p.fill(Rect(0, y, 6, 1), b);
    p.fill(Rect(tw + 12, y, width() - tw - 12, 1), b);
    p.fill(Rect(0, y, 1, height() - y), b);
    p.fill(Rect(width() - 1, y, 1, height() - y), b);
    p.fill(Rect(0, height() - 1, width(), 1), b);
    p.text(8, 0, title_, themeColor("heading"), f);
}

// ------------------------------------------------------------------ TabWidget
TabWidget::TabWidget(Widget* parent) : Widget(parent) {}

Widget* TabWidget::addTab(const std::string& title) {
    titles_.push_back(title);
    Widget* page = new Widget(this);
    page->setVisible(pages_.empty());
    pages_.push_back(page);
    layout();
    return page;
}

void TabWidget::setCurrent(int i) {
    if (i < 0 || i >= static_cast<int>(pages_.size())) return;
    current_ = i;
    for (size_t k = 0; k < pages_.size(); ++k) pages_[k]->setVisible(static_cast<int>(k) == i);
    layout();
    update();
    if (onChange) onChange(i);
}

Rect TabWidget::pageRect() const {
    int th = Painter::metrics(uiFont()).lineHeight + 10;
    return Rect(1, th + 1, width() - 2, height() - th - 2);
}

void TabWidget::layout() {
    Rect r = pageRect();
    for (Widget* p : pages_) {
        p->setGeometry(r.x, r.y, r.w, r.h);
        for (Widget* c : p->children()) c->setGeometry(0, 0, r.w, r.h);  // single full-page child
    }
}

void TabWidget::paint(Painter& p) {
    int th = Painter::metrics(uiFont()).lineHeight + 10;
    p.fill(Rect(0, 0, width(), th), themeColor("bg"));
    int x = 0;
    for (size_t i = 0; i < titles_.size(); ++i) {
        bool sel = static_cast<int>(i) == current_;
        FontSpec f = uiFont(0, sel);
        int w = Painter::measure(titles_[i], f) + 20;
        Rect tab(x, sel ? 0 : 2, w, th - (sel ? 0 : 2));
        p.fill(tab, themeColor(sel ? "input_bg" : "button_bg"));
        p.frame(tab, themeColor("border"));
        p.textIn(tab, titles_[i], themeColor(sel ? "input_fg" : "button_fg"), f, AlignCenter);
        x += w - 1;
    }
    p.frame(Rect(0, th, width(), height() - th), themeColor("border"));
}

bool TabWidget::mouseDown(const MouseEvent& e) {
    int th = Painter::metrics(uiFont()).lineHeight + 10;
    if (e.y > th) return false;
    int x = 0;
    for (size_t i = 0; i < titles_.size(); ++i) {
        int w = Painter::measure(titles_[i], uiFont(0, static_cast<int>(i) == current_)) + 20;
        if (e.x >= x && e.x < x + w) { setCurrent(static_cast<int>(i)); return true; }
        x += w - 1;
    }
    return true;
}

// ------------------------------------------------------------------ ScrollArea
ScrollArea::ScrollArea(Widget* parent) : Widget(parent) { content_ = new Widget(this); }

void ScrollArea::layout() {
    int w = width() - kBar - 2;
    total_ = layoutFn ? layoutFn(0, w) : 0;
    scroll_ = std::max(0, std::min(scroll_, std::max(0, total_ - height())));
    content_->setGeometry(0, -scroll_, w, std::max(total_, height()));
}

void ScrollArea::paint(Painter& p) {
    p.fill(Rect(0, 0, width(), height()), themeColor("bg"));
    drawScrollbar(p, Rect(width() - kBar, 0, kBar, height()), total_, height(), scroll_);
}

bool ScrollArea::wheel(int steps, int, int, Mods) {
    if (total_ <= height()) return false;
    scroll_ = std::max(0, std::min(total_ - height(), scroll_ - steps * 40));
    content_->setGeometry(0, -scroll_, content_->width(), content_->height());
    update();
    return true;
}

bool ScrollArea::mouseDown(const MouseEvent& e) {
    if (e.x < width() - kBar) return false;
    drag_ = true;
    scroll_ = scrollFromBar(e.y, Rect(0, 0, kBar, height()), total_, height());
    content_->setGeometry(0, -scroll_, content_->width(), content_->height());
    update();
    return true;
}

bool ScrollArea::mouseMove(const MouseEvent& e) {
    if (!drag_ || !e.buttonDown) { drag_ = false; return false; }
    scroll_ = scrollFromBar(e.y, Rect(0, 0, kBar, height()), total_, height());
    content_->setGeometry(0, -scroll_, content_->width(), content_->height());
    update();
    return true;
}

// ------------------------------------------------------------------ MenuBar
MenuBar::MenuBar(Widget* parent) : Widget(parent) {
    focusable = true;       // Tab reaches the menu bar
    focusOnClick = false;   // mouse use keeps the focus where it was (e.g. in the text being edited)
    if (Window* w = window()) w->menuAccess = [this](int k, Mods m) { return access(k, m); };
}

MenuBar::~MenuBar() {
    if (Window* w = window()) w->menuAccess = nullptr;
}

void MenuBar::setMenus(std::vector<Menu> menus) {
    menus_ = std::move(menus);
    hot_ = std::max(0, std::min(hot_, static_cast<int>(menus_.size()) - 1));
    update();
}

int MenuBar::titleX(int i) const {
    int x = 4;
    for (int k = 0; k < i && k < static_cast<int>(menus_.size()); ++k) x += Painter::measure(menus_[k].title, uiFont()) + 18;
    return x;
}

int MenuBar::itemAt(int x) const {
    int px = 4;
    for (size_t i = 0; i < menus_.size(); ++i) {
        int w = Painter::measure(menus_[i].title, uiFont()) + 18;
        if (x >= px && x < px + w) return static_cast<int>(i);
        px += w;
    }
    return -1;
}

void MenuBar::paint(Painter& p) {
    p.fill(Rect(0, 0, width(), height()), themeColor("menu_bg"));
    p.fill(Rect(0, height() - 1, width(), 1), themeColor("border"));
    bool popupOpen = window() && window()->popup() && openIndex >= 0;
    int x = 4;
    for (size_t i = 0; i < menus_.size(); ++i) {
        int w = Painter::measure(menus_[i].title, uiFont()) + 18;
        bool open = popupOpen && static_cast<int>(i) == openIndex;
        bool focused = !popupOpen && hasFocus() && static_cast<int>(i) == hot_;
        if (open || focused) p.fill(Rect(x, 0, w, height() - 1), themeColor("menu_active_bg"));
        p.textIn(Rect(x, 0, w, height()), menus_[i].title, themeColor(open || focused ? "menu_active_fg" : "menu_fg"), uiFont(),
                 AlignCenter);
        x += w;
    }
}

void MenuBar::open(int i, bool fromKeyboard) {
    if (i < 0 || i >= static_cast<int>(menus_.size())) return;
    Window* w = window();
    if (!w) return;
    openIndex = hot_ = i;
    Rect g = globalRect();
    PopupOptions o;
    o.highlightFirst = fromKeyboard;
    o.onClose = [this] {
        if (!switching_) openIndex = -1;
        update();
    };
    // Choosing an item returns the keyboard focus to where it was before the menu was entered.
    o.beforeAction = [this] { if (hasFocus()) leave(); };
    o.onSideways = [this](int dir) {
        int n = static_cast<int>(menus_.size());
        if (n == 0) return;
        switching_ = true;
        open(((openIndex < 0 ? hot_ : openIndex) + dir + n) % n, true);
        switching_ = false;
    };
    switching_ = true;  // replacing an open popup must not reset openIndex
    popupMenu(w, g.x + titleX(i), g.bottom(), menus_[i].items, o);
    switching_ = false;
    update();
}

void MenuBar::activate(int index) {
    Window* w = window();
    if (!w || menus_.empty()) return;
    if (!hasFocus()) {
        before_ = w->focusWidget();
        setFocus();
    }
    open(std::max(0, std::min(index, static_cast<int>(menus_.size()) - 1)), true);
}

void MenuBar::leave() {
    Window* w = window();
    if (!w) return;
    Widget* target = before_;
    before_ = nullptr;
    w->setFocusWidget(target && target != this && w->contains(target) && target->visibleInTree() ? target : nullptr);
    update();
}

void MenuBar::focusChanged(bool f) {
    if (f) hot_ = 0;            // entering the bar starts at the first menu (activate() then picks one)
    else before_ = nullptr;     // reached with Tab instead: Esc simply leaves the bar
    update();
}

bool MenuBar::claimsKey(int k, Mods m) const {
    if (m.ctrl || m.alt) return false;
    return k == KeyLeft || k == KeyRight || k == KeyDown || k == KeyUp || k == KeyReturn || k == ' ' || k == KeyEscape ||
           k == KeyHome || k == KeyEnd;
}

bool MenuBar::key(int k, Mods) {
    int n = static_cast<int>(menus_.size());
    if (n == 0) return false;
    switch (k) {
        case KeyLeft: hot_ = (hot_ + n - 1) % n; update(); return true;
        case KeyRight: hot_ = (hot_ + 1) % n; update(); return true;
        case KeyHome: hot_ = 0; update(); return true;
        case KeyEnd: hot_ = n - 1; update(); return true;
        case KeyDown:
        case KeyUp:
        case KeyReturn:
        case ' ': open(hot_, true); return true;
        case KeyEscape: leave(); return true;
    }
    return false;
}

// F10 opens the first menu; Alt+<letter> opens the menu whose title starts with it.
bool MenuBar::access(int k, Mods m) {
    if (!visibleInTree() || menus_.empty()) return false;
    if (k == KeyF10 && !m.ctrl && !m.alt) {
        if (hasFocus()) leave();
        else activate(0);
        return true;
    }
    if (m.alt && !m.ctrl && k >= 'A' && k <= 'Z') {
        for (size_t i = 0; i < menus_.size(); ++i) {
            const std::string& t = menus_[i].title;
            if (!t.empty() && std::toupper(static_cast<unsigned char>(t[0])) == k) {
                activate(static_cast<int>(i));
                return true;
            }
        }
    }
    return false;
}

bool MenuBar::mouseDown(const MouseEvent& e) {
    int i = itemAt(e.x);
    if (i >= 0) open(i, false);
    return false;  // no capture: the popup takes over
}

bool MenuBar::mouseMove(const MouseEvent& e) {
    // Moving across the bar while a menu is open switches menus.
    Window* w = window();
    int i = itemAt(e.x);
    if (w && w->popup() && openIndex >= 0 && i >= 0 && i != openIndex) open(i, false);
    return false;
}

}  // namespace ui
}  // namespace haba
