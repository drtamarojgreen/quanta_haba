// PageEditor.cpp - the sheets of the context editor: layout, painting, caret and editing.
#include "ContextView.h"
#include <algorithm>
#include <cmath>

namespace haba {
namespace ui {

namespace {

const int kGap = 14;       // between sheets
const int kPadX = 44, kPadY = 26;
const int kMaxSheet = 800;

// What is drawn for a character: tabs are four spaces wide, other control characters a dot.
uint32_t shown(uint32_t cp) { return cp < 0x20 || cp == 0x7F ? 0xB7 : cp; }

class Advances {
public:
    explicit Advances(const FontSpec& f) : f_(f) {
        for (uint32_t c = 0; c < 128; ++c) ascii_[c] = c == '\t' ? 4 * cachedGlyph(f, ' ').advance : cachedGlyph(f, shown(c)).advance;
    }
    int of(uint32_t cp) const { return cp < 128 ? ascii_[cp] : cachedGlyph(f_, cp).advance; }
private:
    FontSpec f_;
    int ascii_[128];
};

const Advances& advances(const FontSpec& f) {
    static std::map<FontSpec, Advances> cache;
    auto it = cache.find(f);
    return it != cache.end() ? it->second : cache.emplace(f, Advances(f)).first->second;
}

std::string printable(const std::string& text, uint32_t from, uint32_t to) {
    std::string out;
    out.reserve(to - from);
    for (uint32_t i = from; i < to; ++i) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == '\t') out += "    ";
        else if (c < 0x20 || c == 0x7F) out += "\xC2\xB7";
        else out += text[i];
    }
    return out;
}

void squiggle(Painter& p, int x0, int x1, int y, Color c) {
    for (int x = x0; x < x1; ++x) {
        int d = (x & 3) < 3 ? (x & 3) : 1;
        p.fill(Rect(x, y + d, 1, 1), c);
        p.fillBlend(Rect(x, y + d + 1, 1, 1), c, 90);
    }
}

bool wordByte(char ch) {
    unsigned char c = static_cast<unsigned char>(ch);
    return std::isalnum(c) || c == '_' || c >= 0x80;
}

}  // namespace

PageEditor::PageEditor(Widget* parent, SpellChecker& spell) : Widget(parent), spell_(spell) { focusable = true; }

void PageEditor::setDocument(PageDocument* d) {
    doc_ = d;
    sheets_.clear();
    caret_ = anchor_ = 0;
    scroll_ = -kGap;
    goalX_ = -1;
    update();
}

// ------------------------------------------------------------------ layout
Rect PageEditor::sheetRect() const {
    int room = width() - kScrollbarWidth, w = std::min(kMaxSheet, std::max(120, room - 2 * kGap));
    return Rect((room - w) / 2, 0, w, height());
}

FontSpec PageEditor::font(const CharStyle& c) {
    FontSpec f = uiFont(2);
    if (c.size) f.size = std::max(4, (c.size * 4 + 1) / 3);  // points to pixels
    f.bold = c.bold;
    f.italic = c.italic;
    if (!c.font.empty()) f.family = fontFamily(c.font);
    return f;
}

void PageEditor::wrap(const RichText& rich, int width, bool last, Sheet& s) const {
    const std::string& t = rich.text();
    uint32_t n = static_cast<uint32_t>(t.size());
    s.pieces.clear();
    uint32_t from = 0;
    for (const RichText::Run& r : rich.runs()) {
        s.pieces.push_back({from, static_cast<uint32_t>(r.end), font(r.style), r.style.underline});
        from = static_cast<uint32_t>(r.end);
    }
    if (s.pieces.empty()) s.pieces.push_back({0, n, font(CharStyle()), false});

    std::vector<Row>& rows = s.rows;
    rows.clear();
    size_t piece = 0;
    const Advances* adv = &advances(s.pieces[0].font);
    for (uint32_t pos = 0; pos < n;) {
        uint32_t nl = static_cast<uint32_t>(std::min(t.find('\n', pos), t.size()));
        uint32_t end = nl > pos && nl < n && t[nl - 1] == '\r' ? nl - 1 : nl;
        uint32_t start = pos, breakAt = 0;
        int w = 0;
        for (size_t i = pos; i < end;) {
            size_t at = i;
            if (at < s.pieces[piece].start || at >= s.pieces[piece].end) {
                piece = pieceOf(s, static_cast<uint32_t>(at));
                adv = &advances(s.pieces[piece].font);
            }
            uint32_t cp = decodeUtf8(t, i);
            w += adv->of(cp);
            if (w > width && cp != ' ' && at > start) {  // spaces may hang over the edge
                uint32_t next = breakAt > start ? breakAt : static_cast<uint32_t>(at);
                rows.push_back({start, next});
                start = next;
                i = next;
                w = 0;
                continue;
            }
            if (cp == ' ' || cp == '-' || cp >= 0x2E80) breakAt = static_cast<uint32_t>(i);
        }
        rows.push_back({start, end});
        pos = nl + 1;
    }
    if (rows.empty() || (last && !t.empty() && t.back() == '\n')) rows.push_back({n, n});

    // A row is as high as its largest font; an empty one as its line break.
    int y = 0;
    for (Row& r : rows) {
        int below = 0;
        for (size_t k = pieceOf(s, std::min(r.start, n ? n - 1 : 0)); k < s.pieces.size(); ++k) {
            if (k > 0 && s.pieces[k].start >= std::max(r.end, r.start + 1)) break;
            FontMetrics m = Painter::metrics(s.pieces[k].font);
            r.base = std::max(r.base, m.ascent);
            below = std::max(below, m.lineHeight - m.ascent);
        }
        r.y = y;
        r.height = r.base + below;
        y += r.height;
    }
    s.height = y;
}

size_t PageEditor::pieceOf(const Sheet& s, uint32_t local) const {
    auto it = std::upper_bound(s.pieces.begin(), s.pieces.end(), local, [](uint32_t v, const Piece& p) { return v < p.end; });
    return it == s.pieces.end() ? s.pieces.size() - 1 : static_cast<size_t>(it - s.pieces.begin());
}

size_t PageEditor::rowAtY(const Sheet& s, int y) const {
    auto it = std::upper_bound(s.rows.begin(), s.rows.end(), y, [](int v, const Row& r) { return v < r.y; });
    return it == s.rows.begin() ? 0 : static_cast<size_t>(it - s.rows.begin()) - 1;
}

PageEditor::Sheet& PageEditor::sheet(size_t page) {
    PageId id = doc_->pageId(page);
    const RichText& rich = doc_->rich(page);
    const std::string& t = rich.text();
    int w = sheetRect().w - 2 * kPadX;
    bool last = page + 1 == doc_->pageCount();
    uint64_t rev = std::hash<std::string>()(t), format = rich.formatted() ? std::hash<std::string>()(rich.format()) : 0;
    Sheet* s = nullptr;
    for (auto& c : sheets_) if (c.id == id) s = &c;
    if (!s) {
        // Pages that left memory are forgotten.
        size_t cur = doc_->current();
        std::set<PageId> keep;
        for (size_t i = cur - std::min(cur, size_t(1)); i <= cur + 1 && i < doc_->pageCount(); ++i) keep.insert(doc_->pageId(i));
        sheets_.erase(std::remove_if(sheets_.begin(), sheets_.end(), [&](const Sheet& c) { return !keep.count(c.id); }), sheets_.end());
        sheets_.reserve(8);
        sheets_.emplace_back();
        s = &sheets_.back();
        s->id = id;
    }
    if (s->revision != rev || s->format != format || s->width != w || s->last != last || s->rows.empty()) {
        if (s->revision != rev) s->checked = false;
        s->revision = rev;
        s->format = format;
        s->width = w;
        s->last = last;
        wrap(rich, w, last, *s);
    }
    return *s;
}

int PageEditor::sheetHeight(size_t page) {
    return doc_->isLoaded(page) ? sheet(page).height + 2 * kPadY : 2 * kPadY;
}

int PageEditor::sheetTop(size_t page) {
    size_t cur = doc_->current();
    if (page == cur) return 0;
    return page > cur ? sheetHeight(cur) + kGap : -(sheetHeight(page) + kGap);
}

const std::vector<WordSpan>& PageEditor::misspellings(size_t page) {
    auto l = doc_->lock();
    if (!doc_->isLoaded(page) || !spell_.active()) return none_;
    Sheet& s = sheet(page);
    if (!s.checked || s.spellRevision != spell_.revision()) {
        s.wrong = spell_.check(doc_->text(page));
        s.checked = true;
        s.spellRevision = spell_.revision();
    }
    return s.wrong;
}

size_t PageEditor::rowOf(const Sheet& s, uint32_t local) const {
    auto it = std::upper_bound(s.rows.begin(), s.rows.end(), local, [](uint32_t v, const Row& r) { return v < r.start; });
    return it == s.rows.begin() ? 0 : static_cast<size_t>(it - s.rows.begin()) - 1;
}

int PageEditor::xOf(const Sheet& s, const std::string& t, uint32_t from, uint32_t to) const {
    int w = 0;
    to = std::min(to, static_cast<uint32_t>(t.size()));
    for (size_t i = from, k = from < to ? pieceOf(s, from) : 0; i < to; ++k) {
        const Advances& adv = advances(s.pieces[k].font);
        for (size_t end = k + 1 < s.pieces.size() ? std::min(to, s.pieces[k].end) : to; i < end;) w += adv.of(decodeUtf8(t, i));
    }
    return w;
}

uint32_t PageEditor::byteAt(const Sheet& s, const std::string& t, const Row& r, int x) const {
    int w = 0;
    for (size_t i = r.start, k = r.start < r.end ? pieceOf(s, r.start) : 0; i < r.end; ++k) {
        const Advances& adv = advances(s.pieces[k].font);
        for (size_t end = k + 1 < s.pieces.size() ? std::min(r.end, s.pieces[k].end) : r.end; i < end;) {
            size_t at = i;
            int a = adv.of(decodeUtf8(t, i));
            if (x < w + a / 2) return static_cast<uint32_t>(at);
            w += a;
        }
    }
    // The end of a wrapped row is the start of the next one: stay before its last space.
    bool wrapped = r.end < t.size() && t[r.end] != '\n' && t[r.end] != '\r';
    return wrapped && r.end > r.start ? static_cast<uint32_t>(prevChar(t, r.end)) : r.end;
}

std::optional<uint64_t> PageEditor::hit(int x, int y) {
    if (!doc_ || doc_->pageCount() == 0) return std::nullopt;
    int docY = y + scroll_;
    size_t cur = doc_->current(), page = cur;
    if (docY < -kGap / 2 && cur > 0) page = cur - 1;
    else if (docY > sheetHeight(cur) + kGap / 2 && cur + 1 < doc_->pageCount()) page = cur + 1;
    if (!doc_->isLoaded(page)) return std::nullopt;
    Sheet& s = sheet(page);
    const Row& r = s.rows[rowAtY(s, docY - sheetTop(page) - kPadY)];
    return doc_->pageStart(page) + byteAt(s, doc_->text(page), r, x - sheetRect().x - kPadX);
}

bool PageEditor::setPage(size_t page) {
    try {
        doc_->setCurrent(page);
        return true;
    } catch (const StoreError& e) {
        if (onError) onError(e.what());
        return false;
    }
}

void PageEditor::settle() {
    if (!doc_ || doc_->pageCount() == 0) return;
    for (int pass = 0; pass < 2; ++pass) {
        for (;;) {
            size_t cur = doc_->current();
            int h = sheetHeight(cur), middle = scroll_ + height() / 2;
            if (middle > h + kGap / 2 && cur + 1 < doc_->pageCount()) {
                if (!setPage(cur + 1)) break;
                scroll_ -= h + kGap;
            } else if (middle < -kGap / 2 && cur > 0) {
                if (!setPage(cur - 1)) break;
                scroll_ += sheetHeight(cur - 1) + kGap;
            } else {
                break;
            }
        }
        size_t cur = doc_->current(), last = doc_->pageCount() - 1;
        // Stops at the ends; a short first or last page can still be scrolled to the middle, to be the current one.
        auto centered = [&](size_t p) { return sheetTop(p) + sheetHeight(p) / 2 - height() / 2; };
        if (cur + 1 >= last) scroll_ = std::min(scroll_, std::max(sheetTop(last) + sheetHeight(last) + kGap - height(), centered(last)));
        if (cur <= 1) scroll_ = std::max(scroll_, last == 0 ? -kGap : std::min(sheetTop(0) - kGap, centered(0)));
    }
    update();
}

void PageEditor::layout() {
    if (!doc_) return;
    auto l = doc_->lock();
    settle();
}

void PageEditor::showCaret(bool center) {
    size_t page = doc_->pageAt(caret_), cur = doc_->current();
    bool near = page + 1 >= cur && page <= cur + 1 && doc_->isLoaded(page);
    if (!near && !setPage(page)) return;
    Sheet& s = sheet(page);
    const Row& row = s.rows[rowOf(s, static_cast<uint32_t>(caret_ - doc_->pageStart(page)))];
    int rh = row.height, y = sheetTop(page) + kPadY + row.y;
    int margin = std::min(rh, height() / 4);
    if (!near || (center && (y < scroll_ + margin || y + rh > scroll_ + height() - margin))) scroll_ = y - height() / 3;
    else if (y < scroll_ + margin) scroll_ = y - margin;
    else if (y + rh > scroll_ + height() - margin) scroll_ = y + rh + margin - height();
    settle();
    if (onMoved) onMoved();
}

// ------------------------------------------------------------------ caret and selection
std::string PageEditor::selectedText() const {
    try {
        return doc_ ? doc_->textRange(selectionStart(), selectionEnd() - selectionStart()) : "";
    } catch (const StoreError& e) {
        if (onError) onError(e.what());
        return "";
    }
}

bool PageEditor::guarded(const std::function<bool()>& action) {
    try {
        return action();
    } catch (const StoreError& e) {
        if (onError) onError(e.what());
        return true;
    }
}

void PageEditor::select(uint64_t from, uint64_t to) {
    if (!doc_) return;
    auto l = doc_->lock();
    anchor_ = from;
    caret_ = to;
    goalX_ = -1;
    typing_.reset();
    doc_->endUndoGroup();
    showCaret(true);
    update();
}

void PageEditor::goToPage(size_t page) {
    if (!doc_ || doc_->pageCount() == 0) return;
    auto l = doc_->lock();
    page = std::min(page, doc_->pageCount() - 1);
    if (!setPage(page)) return;
    caret_ = anchor_ = doc_->pageStart(page);
    goalX_ = -1;
    typing_.reset();
    doc_->endUndoGroup();
    scroll_ = -kGap;
    if (height() / 2 - kGap > sheetHeight(page)) scroll_ = (sheetHeight(page) - height()) / 2;  // short: to the middle
    settle();
    if (onMoved) onMoved();
}

void PageEditor::moveCaret(uint64_t to, bool sel) {
    caret_ = std::min(to, doc_->size());
    if (!sel) anchor_ = caret_;
    typing_.reset();
    doc_->endUndoGroup();
    showCaret();
}

uint64_t PageEditor::next(uint64_t at) {
    std::string s = doc_->textRange(at, 8);
    if (s.empty()) return at;
    return at + (s.compare(0, 2, "\r\n") == 0 ? 2 : nextChar(s, 0));
}

uint64_t PageEditor::previous(uint64_t at) {
    uint64_t from = at - std::min<uint64_t>(at, 8);
    std::string s = doc_->textRange(from, at - from);
    if (s.empty()) return at;
    if (s.size() > 1 && s.compare(s.size() - 2, 2, "\r\n") == 0) return at - 2;
    return from + prevChar(s, s.size());
}

uint64_t PageEditor::wordEdge(uint64_t at, bool forward) {
    if (forward) {
        std::string s = doc_->textRange(at, 512);
        size_t i = 0;
        while (i < s.size() && wordByte(s[i])) ++i;
        while (i < s.size() && !wordByte(s[i])) ++i;
        return at + i;
    }
    uint64_t from = at - std::min<uint64_t>(at, 512);
    std::string s = doc_->textRange(from, at - from);
    size_t i = s.size();
    while (i > 0 && !wordByte(s[i - 1])) --i;
    while (i > 0 && wordByte(s[i - 1])) --i;
    return from + i;
}

void PageEditor::moveRows(int rows, bool sel) {
    size_t page = doc_->pageAt(caret_);
    if (!doc_->isLoaded(page)) { showCaret(); page = doc_->pageAt(caret_); }
    if (!doc_->isLoaded(page)) return;
    uint32_t local = static_cast<uint32_t>(caret_ - doc_->pageStart(page));
    long row = static_cast<long>(rowOf(sheet(page), local));
    int goal = goalX_ >= 0 ? goalX_ : xOf(sheet(page), doc_->text(page), sheet(page).rows[static_cast<size_t>(row)].start, local);
    row += rows;
    while (row < 0 && page > 0) {
        if (!doc_->isLoaded(page - 1) && !setPage(page - 1)) return;
        row += static_cast<long>(sheet(--page).rows.size());
    }
    while (row >= static_cast<long>(sheet(page).rows.size()) && page + 1 < doc_->pageCount()) {
        row -= static_cast<long>(sheet(page).rows.size());
        if (!doc_->isLoaded(page + 1) && !setPage(page + 1)) return;
        ++page;
    }
    Sheet& s = sheet(page);
    uint64_t to = row < 0 ? 0 : row >= static_cast<long>(s.rows.size()) ? doc_->size()
                  : doc_->pageStart(page) + byteAt(s, doc_->text(page), s.rows[static_cast<size_t>(row)], goal);
    moveCaret(to, sel);
    goalX_ = goal;
}

// ------------------------------------------------------------------ editing
bool PageEditor::edit(uint64_t at, uint64_t length, const std::string& with) {
    if (typing_ && !with.empty()) return edit(at, length, RichText(with, *typing_));
    if (locked_) return false;
    if (Application::instance().now() - lastKey_ > 1.5) doc_->endUndoGroup();
    return finishEdit(doc_->replace(at, length, with), at + with.size());
}

bool PageEditor::edit(uint64_t at, uint64_t length, const RichText& with) {
    if (locked_) return false;
    if (Application::instance().now() - lastKey_ > 1.5) doc_->endUndoGroup();
    return finishEdit(doc_->replace(at, length, with), at + with.size());
}

bool PageEditor::finishEdit(bool done, uint64_t caret) {
    if (!done) {
        if (onError) onError(doc_->lastError());
        return false;
    }
    lastKey_ = Application::instance().now();
    caret_ = anchor_ = caret;
    goalX_ = -1;
    typing_.reset();
    showCaret();
    if (onEdited) onEdited();
    return true;
}

CharStyle PageEditor::style() {
    if (!doc_ || doc_->pageCount() == 0) return CharStyle();
    if (typing_) return *typing_;
    try {
        return caret_ != anchor_ ? doc_->style(selectionStart(), false) : doc_->style(caret_, true);
    } catch (const StoreError&) {
        return CharStyle();
    }
}

bool PageEditor::usesCrLf(uint64_t at) const {
    size_t page = doc_->pageAt(at);
    if (!doc_->isLoaded(page)) return false;
    const std::string& t = doc_->text(page);
    size_t nl = t.find('\n');
    if (nl == std::string::npos && page > 0 && doc_->isLoaded(page - 1)) return !doc_->text(page - 1).empty() && doc_->text(page - 1).find("\r\n") != std::string::npos;
    return nl != std::string::npos && nl > 0 && t[nl - 1] == '\r';
}

bool PageEditor::insert(const std::string& text) {
    if (!doc_) return false;
    auto l = doc_->lock();
    return edit(selectionStart(), selectionEnd() - selectionStart(), text);
}

std::pair<size_t, uint64_t> PageEditor::place() const {
    if (!doc_) return {0, 0};
    auto l = doc_->lock();
    size_t page = doc_->pageAt(caret_);
    return {page, caret_ - doc_->pageStart(page)};
}

void PageEditor::restore(std::pair<size_t, uint64_t> at) {
    if (!doc_) return;
    auto l = doc_->lock();
    size_t page = std::min(at.first, doc_->pageCount() - 1);
    uint64_t start = doc_->pageStart(page), end = page + 1 < doc_->pageCount() ? doc_->pageStart(page + 1) : doc_->size();
    uint64_t to = std::min(start + at.second, end);
    // Not inside a character.
    guarded([&] {
        while (to > start && (static_cast<unsigned char>(doc_->textRange(to, 1).c_str()[0]) & 0xC0) == 0x80) --to;
        return true;
    });
    select(to, to);
}

bool PageEditor::copy() {
    if (!doc_ || caret_ == anchor_) return false;
    bool done = false;
    guarded([&] {
        copied_ = doc_->richRange(selectionStart(), selectionEnd() - selectionStart());
        Platform::instance().setClipboardText(copied_.text());
        return done = true;
    });
    return done;
}

void PageEditor::paste() {
    if (!doc_ || doc_->pageCount() == 0 || locked_) return;
    auto l = doc_->lock();
    uint64_t a = selectionStart(), n = selectionEnd() - a;
    std::string raw = Platform::instance().clipboardText(), t;
    bool crlf = usesCrLf(a);
    for (size_t i = 0; i < raw.size(); ++i) {  // with the line breaks of this document
        if (raw[i] == '\r' && i + 1 < raw.size() && raw[i + 1] == '\n') continue;
        if (raw[i] == '\n' && crlf) t += '\r';
        t += raw[i];
    }
    if (t.empty()) return;
    doc_->endUndoGroup();
    if (copied_.formatted() && t == copied_.text()) edit(a, n, copied_);  // from here: with its fonts and styles
    else edit(a, n, t);
}

bool PageEditor::claimsKey(int k, Mods m) const {
    if (!doc_) return false;
    if (k == KeyInsert) return true;
    if (!m.ctrl && !m.alt && k >= 0x20 && k < 0x7f) return true;
    if (m.ctrl && !m.shift && (k == 'A' || k == 'C' || k == 'V' || k == 'X' || k == 'B' || k == 'I' || k == 'U' || k == KeyHome || k == KeyEnd)) return true;
    if (m.ctrl && (k == KeyPageUp || k == KeyPageDown || k == KeyLeft || k == KeyRight || k == KeyBackspace || k == KeyDelete)) return true;
    if (m.ctrl) return k == KeyHome || k == KeyEnd;
    return k == KeyLeft || k == KeyRight || k == KeyUp || k == KeyDown || k == KeyHome || k == KeyEnd || k == KeyPageUp ||
           k == KeyPageDown || k == KeyBackspace || k == KeyDelete || k == KeyReturn || k == KeyTab;
}

bool PageEditor::handleKey(int k, Mods m) {
    if (!doc_ || doc_->pageCount() == 0 || !claimsKey(k, m)) return false;
    if (!m.ctrl && !m.alt && k >= 0x20 && k < 0x7f) return true;  // arrives as text
    auto l = doc_->lock();
    bool hasSel = caret_ != anchor_;
    uint64_t a = selectionStart(), n = selectionEnd() - a;
    goalX_ = k == KeyUp || k == KeyDown || ((k == KeyPageUp || k == KeyPageDown) && !m.ctrl) ? goalX_ : -1;
    switch (k) {
        case 'A':
            anchor_ = 0;
            caret_ = doc_->size();
            typing_.reset();
            doc_->endUndoGroup();
            if (onMoved) onMoved();
            update();
            return true;
        case 'B':
        case 'I':
        case 'U':
            if (onStyleKey) onStyleKey(static_cast<char>(k));
            return true;
        case 'C': copy(); return true;
        case 'X':
            if (hasSel && !locked_ && copy()) { doc_->endUndoGroup(); edit(a, n, ""); }
            return true;
        case 'V': paste(); return true;
        case KeyInsert:
            if (m.ctrl) copy();
            else if (m.shift) paste();
            else {
                setOverwriteMode(!overwriteMode());
                if (onMode) onMode();
                update();
            }
            return true;
        case KeyLeft:
            if (m.ctrl) moveCaret(wordEdge(caret_, false), m.shift);
            else moveCaret(hasSel && !m.shift ? a : previous(caret_), m.shift);
            return true;
        case KeyRight:
            if (m.ctrl) moveCaret(wordEdge(caret_, true), m.shift);
            else moveCaret(hasSel && !m.shift ? a + n : next(caret_), m.shift);
            return true;
        case KeyUp: moveRows(-1, m.shift); return true;
        case KeyDown: moveRows(1, m.shift); return true;
        case KeyPageUp:
        case KeyPageDown: {
            int dir = k == KeyPageUp ? -1 : 1;
            if (!m.ctrl) { moveRows(dir * std::max(1, height() / rowHeight() - 2), m.shift); return true; }
            size_t page = doc_->pageAt(caret_);
            if (dir > 0 ? page + 1 < doc_->pageCount() : page > 0) goToPage(dir > 0 ? page + 1 : page - 1);
            return true;
        }
        case KeyHome:
        case KeyEnd: {
            if (m.ctrl) { moveCaret(k == KeyHome ? 0 : doc_->size(), m.shift); return true; }
            showCaret();
            size_t page = doc_->pageAt(caret_);
            if (!doc_->isLoaded(page)) return true;
            uint64_t start = doc_->pageStart(page);
            Sheet& s = sheet(page);
            const Row& r = s.rows[rowOf(s, static_cast<uint32_t>(caret_ - start))];
            moveCaret(start + (k == KeyHome ? r.start : byteAt(s, doc_->text(page), r, 1 << 28)), m.shift);
            return true;
        }
        case KeyBackspace: {
            if (!hasSel) { uint64_t from = m.ctrl ? wordEdge(caret_, false) : previous(caret_); n = caret_ - from; a = from; }
            if (n > 0) edit(a, n, "");
            return true;
        }
        case KeyDelete:
            if (!hasSel) n = (m.ctrl ? wordEdge(caret_, true) : next(caret_)) - caret_;
            if (n > 0) edit(a, n, "");
            return true;
        case KeyReturn: edit(a, n, usesCrLf(a) ? "\r\n" : "\n"); return true;
        case KeyTab: edit(a, n, "\t"); return true;
    }
    return false;
}

bool PageEditor::typed(const std::string& t) {
    if (!doc_ || doc_->pageCount() == 0) return false;
    auto l = doc_->lock();
    uint64_t at = selectionStart(), n = selectionEnd() - at;
    if (n == 0 && overwriteMode()) n = overwrittenLength(doc_->textRange(at, 4 * t.size()), 0, t);
    edit(at, n, t);
    return true;
}

// ------------------------------------------------------------------ mouse
// How much of the document is visible, in pages: the exact heights of most are not known.
double PageEditor::shownPart() const {
    size_t n = doc_->pageCount();
    double sheet = std::max(1, static_cast<int>(kPageLines) * rowHeight() / 2);
    return n > 1 ? std::min(0.95, height() / sheet / static_cast<double>(n)) : 1.0;
}

void PageEditor::scrollToBar(int y) {
    size_t n = doc_->pageCount();
    double to = scrollbarPosition(y, bar(), shownPart()) * static_cast<double>(n);
    size_t page = std::min(n - 1, static_cast<size_t>(to));
    if (!setPage(page)) return;
    scroll_ = static_cast<int>((to - static_cast<double>(page)) * sheetHeight(page)) - height() / 2;
    settle();
    if (onMoved) onMoved();
}

bool PageEditor::pressed(const MouseEvent& e) {
    if (!doc_ || doc_->pageCount() == 0) return false;
    auto l = doc_->lock();
    draggingBar_ = false;
    if (e.x >= bar().x) {
        draggingBar_ = e.button == MouseButton::Left && doc_->pageCount() > 1;
        if (draggingBar_) scrollToBar(e.y);
        return true;
    }
    auto at = hit(e.x, e.y);
    if (!at) return true;
    if (e.button == MouseButton::Right) {
        if (*at < selectionStart() || *at > selectionEnd() || caret_ == anchor_) { caret_ = anchor_ = *at; doc_->endUndoGroup(); }
        update();
        showMenu(e.x, e.y);
        return true;
    }
    if (e.button != MouseButton::Left) return false;
    caret_ = *at;
    if (!e.mods.shift) anchor_ = caret_;
    goalX_ = -1;
    typing_.reset();
    doc_->endUndoGroup();
    if (e.clicks == 2) {  // the word
        std::string before = doc_->textRange(caret_ - std::min<uint64_t>(caret_, 256), std::min<uint64_t>(caret_, 256)), after = doc_->textRange(caret_, 256);
        size_t b = 0, f = 0;
        while (b < before.size() && wordByte(before[before.size() - 1 - b])) ++b;
        while (f < after.size() && wordByte(after[f])) ++f;
        anchor_ = caret_ - b;
        caret_ += f;
    } else if (e.clicks == 3) {  // the row
        size_t page = doc_->pageAt(caret_);
        uint64_t start = doc_->pageStart(page);
        Sheet& s = sheet(page);
        const Row& r = s.rows[rowOf(s, static_cast<uint32_t>(caret_ - start))];
        anchor_ = start + r.start;
        caret_ = start + r.end;
    }
    dragging_ = e.clicks == 1;
    if (onMoved) onMoved();
    update();
    return true;
}

bool PageEditor::mouseMove(const MouseEvent& e) {
    if (!(dragging_ || draggingBar_) || !e.buttonDown || !doc_) return false;
    auto l = doc_->lock();
    if (draggingBar_) { scrollToBar(e.y); return true; }
    if (e.y < 0) { scroll_ += e.y; settle(); }
    if (e.y > height()) { scroll_ += e.y - height(); settle(); }
    if (auto at = hit(e.x, std::max(0, std::min(height() - 1, e.y)))) caret_ = *at;
    update();
    return true;
}

bool PageEditor::mouseUp(const MouseEvent&) {
    if (dragging_ && caret_ != anchor_ && onMoved) onMoved();
    dragging_ = draggingBar_ = false;
    return true;
}

bool PageEditor::wheel(int steps, int, int, Mods) {
    if (!doc_) return false;
    auto l = doc_->lock();
    scroll_ -= steps * 3 * rowHeight();
    settle();
    if (onMoved) onMoved();
    return true;
}

// ------------------------------------------------------------------ spelling
bool PageEditor::nextMisspelling() {
    if (!doc_ || doc_->pageCount() == 0) return false;
    auto l = doc_->lock();
    showCaret();
    size_t page = doc_->pageAt(caret_);
    // From the caret to the end of the neighbour after it; moving there brings the next pages into memory.
    if (!doc_->isLoaded(page + 1) && page + 1 < doc_->pageCount()) setPage(page);
    for (size_t p = page; p <= page + 1 && p < doc_->pageCount(); ++p) {
        uint64_t start = doc_->pageStart(p);
        for (const WordSpan& w : misspellings(p))
            if (start + w.start >= selectionEnd() && start + w.end != caret_) { select(start + w.start, start + w.end); return true; }
    }
    return false;
}

std::vector<MenuItem> PageEditor::menuAt(uint64_t at) {
    std::vector<MenuItem> items;
    auto l = doc_->lock();
    auto add = [&](const std::string& label, std::function<void()> fn, bool enabled = true, const std::string& key = "") {
        MenuItem it;
        it.label = label;
        it.shortcut = key;
        it.action = std::move(fn);
        it.enabled = enabled;
        items.push_back(it);
    };
    auto line = [&] { MenuItem it; it.separator = true; items.push_back(it); };
    size_t page = doc_->pageAt(at);
    uint64_t start = doc_->pageStart(page);
    for (const WordSpan& w : misspellings(page)) {
        if (at < start + w.start || at > start + w.end) continue;
        uint64_t from = start + w.start, len = w.end - w.start;
        std::string word = doc_->text(page).substr(w.start, w.end - w.start);
        std::vector<std::string> ideas = spell_.suggest(word);
        for (const std::string& s : ideas)
            add(s, [this, from, len, word, s] {
                auto guard = doc_->lock();
                if (doc_->textRange(from, len) == word) { doc_->endUndoGroup(); edit(from, len, s); }
            }, !locked_);
        if (ideas.empty()) add(T("No suggestions"), nullptr, false);
        line();
        add(T("Add to Dictionary"), [this, word] { spell_.addToDictionary(word); update(); });
        add(T("Ignore"), [this, word] { spell_.ignore(word); update(); });
        line();
        break;
    }
    Mods ctrl;
    ctrl.ctrl = true;
    bool sel = caret_ != anchor_;
    add(T("Cut"), [this, ctrl] { key('X', ctrl); }, sel && !locked_);
    add(T("Copy"), [this, ctrl] { key('C', ctrl); }, sel);
    add(T("Paste"), [this, ctrl] { key('V', ctrl); }, !locked_);
    add(T("Select All"), [this, ctrl] { key('A', ctrl); });
    return items;
}

void PageEditor::showMenu(int x, int y) {
    Rect g = globalRect();
    popupMenu(window(), g.x + x, g.y + y, menuAt(caret_));
}

// ------------------------------------------------------------------ painting
void PageEditor::drawText(Painter& p, const Sheet& s, const std::string& t, const Row& r, uint32_t from, uint32_t to, int x, int y, Color c) const {
    for (size_t k = from < to ? pieceOf(s, from) : 0; from < to; ++k) {
        const Piece& piece = s.pieces[k];
        uint32_t end = k + 1 < s.pieces.size() ? std::min(to, piece.end) : to;
        int w = p.text(x, y + r.base - Painter::metrics(piece.font).ascent, printable(t, from, end), c, piece.font);
        if (piece.underline) p.fill(Rect(x, y + r.base + 2, w, std::max(1, piece.font.size / 14)), c);
        x += w;
        from = end;
    }
}

void PageEditor::paint(Painter& p) {
    p.fill(Rect(0, 0, width(), height()), themeColor("trough"));
    if (!doc_) return;
    auto l = doc_->lock();
    if (doc_->pageCount() == 0) return;
    Rect paper = sheetRect();
    Color fg = themeColor("input_fg"), selBg = themeColor("select_bg"), selFg = themeColor("select_fg");
    uint64_t selA = selectionStart(), selB = selectionEnd();
    size_t cur = doc_->current(), caretPage = doc_->pageAt(caret_);
    bool typing = Application::instance().now() - lastKey_ < 0.35;
    for (size_t page = cur - std::min(cur, size_t(1)); page <= cur + 1 && page < doc_->pageCount(); ++page) {
        if (!doc_->isLoaded(page)) continue;
        int top = sheetTop(page) - scroll_, h = sheetHeight(page);
        if (top >= height() || top + h <= 0) continue;
        const std::string& t = doc_->text(page);
        uint64_t start = doc_->pageStart(page);
        Sheet& s = sheet(page);
        Rect r(paper.x, top, paper.w, h);
        p.fill(r, themeColor("input_bg"));
        p.frame(r, themeColor(page == cur ? "select_bg" : "border"));
        p.textIn(Rect(r.x, r.bottom() - kPadY, r.w - 12, kPadY), std::to_string(page + 1), themeColor("muted"), uiFont(-2), AlignRight);

        std::vector<TextSpan> found;
        if (!highlight_.text.empty()) found = PageDocument::matches(t, highlight_);
        const std::vector<WordSpan>& wrong = misspellings(page);
        for (size_t i = rowAtY(s, -top - kPadY); i < s.rows.size(); ++i) {
            const Row& row = s.rows[i];
            int y = top + kPadY + row.y, rh = row.height;
            if (y >= height()) break;
            int x = paper.x + kPadX;
            auto band = [&](uint64_t a, uint64_t b, auto draw) {  // part of [a, b) in this row
                if (b <= row.start || a >= row.end) return;
                uint32_t from = static_cast<uint32_t>(std::max<uint64_t>(a, row.start)), to = static_cast<uint32_t>(std::min<uint64_t>(b, row.end));
                int x0 = x + xOf(s, t, row.start, from);
                draw(x0, x0 + xOf(s, t, from, to), from, to);
            };
            for (const TextSpan& m : found)
                band(m.offset, m.offset + m.length, [&](int x0, int x1, uint32_t, uint32_t) { p.fillBlend(Rect(x0, y, x1 - x0, rh), themeColor("marker"), 110); });
            drawText(p, s, t, row, row.start, row.end, x, y, fg);
            if (selB > selA && selB > start && selA < start + t.size() + 1) {
                uint64_t a = selA > start ? selA - start : 0, b = selB - start;
                band(a, b, [&](int x0, int x1, uint32_t from, uint32_t to) {
                    p.fill(Rect(x0, y, x1 - x0, rh), selBg);
                    drawText(p, s, t, row, from, to, x0, y, selFg);
                });
                if (a <= row.end && b > row.end) p.fill(Rect(x + xOf(s, t, row.start, row.end), y, 5, rh), selBg);  // the line break
            }
            for (const WordSpan& w : wrong) {
                // Not under the word being typed.
                if (typing && page == caretPage && caret_ > start + w.start && caret_ <= start + w.end) continue;
                band(w.start, w.end, [&](int x0, int x1, uint32_t, uint32_t) { squiggle(p, x0, x1, y + row.base + 2, themeColor("playhead")); });
            }
            if (hasFocus() && page == caretPage && rowOf(s, static_cast<uint32_t>(caret_ - start)) == i) {
                // As high as what is typed there.
                uint32_t at = static_cast<uint32_t>(caret_ - start);
                FontMetrics m = Painter::metrics(typing_ ? font(*typing_) : s.pieces[pieceOf(s, at > row.start ? at - 1 : at)].font);
                int h = std::min(rh, m.lineHeight), cy = std::max(y, y + row.base - m.ascent);
                int cx = x + xOf(s, t, row.start, at);
                Color c = locked_ ? themeColor("muted") : fg;
                if (overwriteMode() && selA == selB) {  // a block over the character that will be replaced
                    uint32_t after = at < row.end ? static_cast<uint32_t>(nextChar(t, at)) : at;
                    p.fill(Rect(cx, cy, after > at ? std::max(3, xOf(s, t, at, after)) : h / 3, h), c);
                    drawText(p, s, t, row, at, after, cx, y, themeColor("input_bg"));
                } else {
                    p.fill(Rect(cx, cy, 2, h), c);
                }
            }
        }
    }
    // How far down the document the view is.
    size_t n = doc_->pageCount();
    double at = (static_cast<double>(cur) + std::max(0.0, std::min(1.0, (scroll_ + height() / 2) / std::max(1.0, double(sheetHeight(cur)))))) / static_cast<double>(n);
    drawScrollbar(p, bar(), at, shownPart());
    if (hasFocus()) p.frame(Rect(0, 0, width(), height()), themeColor("select_bg"));
}

}  // namespace ui
}  // namespace haba
