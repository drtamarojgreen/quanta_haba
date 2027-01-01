// Widgets.h - standard widgets of the portable toolkit.
#pragma once
#include "Toolkit.h"
#include <functional>
#include <string>
#include <vector>

namespace haba {
namespace ui {

const int kScrollbarWidth = 16;
// `position`: 0 at the top to 1 at the bottom; `shown`: how much of the whole is visible, 1: all of it (no handle).
void drawScrollbar(Painter& p, const Rect& track, double position, double shown);
// The position for a mouse at y.
double scrollbarPosition(int y, const Rect& track, double shown);

class Label : public Widget {
public:
    Label(Widget* parent, const std::string& text, const std::string& role = "");
    void setText(const std::string& t) { if (t != text_) { text_ = t; update(); } }
    const std::string& text() const { return text_; }
    int align = AlignLeft;
    bool wrap = false;
    FontSpec font;
    int preferredWidth() const;
    int heightForWidth(int w) const;  // wrapped height
    void paint(Painter& p) override;
private:
    std::string text_;
};

class Button : public Widget {
public:
    enum Kind { Push, Toggle, Swatch, Check, Radio };
    Button(Widget* parent, const std::string& text, Kind kind = Push, const std::string& role = "");
    void setText(const std::string& t) { text_ = t; update(); }
    const std::string& text() const { return text_; }
    void setChecked(bool c) { if (c != checked_) { checked_ = c; update(); } }
    bool checked() const { return checked_; }
    bool bold = false, italic = false, underline = false;  // of the text
    void setSwatch(Color c) { swatch_ = c; update(); }
    Color swatchColor() const { return swatch_; }
    int preferredWidth() const;
    std::function<void()> onClick;
    void paint(Painter& p) override;
    bool mouseDown(const MouseEvent& e) override;
    bool mouseUp(const MouseEvent& e) override;
    bool mouseMove(const MouseEvent& e) override;
    void mouseLeave() override { hot_ = false; update(); }
    bool key(int k, Mods m) override;
    // Check boxes and radios take Space only, so Enter still reaches the dialog's default button.
    bool claimsKey(int k, Mods m) const override {
        return !m.ctrl && (k == ' ' || (k == KeyReturn && kind_ != Check && kind_ != Radio));
    }
    Cursor cursor(int, int) const override { return Cursor::Hand; }
    Kind kind() const { return kind_; }
private:
    void activate();
    std::string text_;
    Kind kind_;
    bool checked_ = false, pressed_ = false, hot_ = false;
    Color swatch_ = 0xcccccc;
};

class LineEdit : public Widget {
public:
    explicit LineEdit(Widget* parent, const std::string& text = "");
    void setText(const std::string& t);
    const std::string& text() const { return text_; }
    void selectAll();
    bool readOnly = false;
    std::function<void()> onCommit;  // Enter or focus lost after a change
    std::function<void()> onChange;
    void paint(Painter& p) override;
    bool mouseDown(const MouseEvent& e) override;
    bool mouseMove(const MouseEvent& e) override;
    bool key(int k, Mods m) override;
    bool claimsKey(int k, Mods m) const override;
    bool textInput(const std::string& t) override;
    void focusChanged(bool f) override;
    Cursor cursor(int, int) const override { return Cursor::IBeam; }
private:
    size_t hit(int x) const;
    void insert(const std::string& s);
    bool deleteSelection();
    std::string text_;
    size_t caret_ = 0, anchor_ = 0;
    int scroll_ = 0;
    bool changed_ = false;
};

struct LineStyle {
    Color color = 0;
    int size = 0;       // 0 = default
    bool bold = false;
    bool custom = false;
};

// Overwrite mode of all multi-line text boxes: typed characters replace the ones at the caret, which is then a
// block over the next one. The Insert key switches it.
bool overwriteMode();
void setOverwriteMode(bool on);
// Bytes of text[at...] that typing `typed` there replaces: as many characters, but never the line break.
size_t overwrittenLength(const std::string& text, size_t at, const std::string& typed);

class TextEdit : public Widget {
public:
    explicit TextEdit(Widget* parent, bool mono = true);
    void setText(const std::string& t, bool resetUndo = true);
    std::string text() const;
    void append(const std::string& t);  // appends a line (read-only consoles)
    bool readOnly = false;
    bool paper = false;  // WYSIWYG page colours
    void setLineStyles(std::vector<LineStyle> s) { styles_ = std::move(s); update(); }
    bool undo();
    bool redo();
    bool find(const std::string& needle);  // selects the next match (wraps)
    void insertText(const std::string& s);  // at the caret (macro playback)
    std::function<void()> onChange;
    std::function<void(const std::string&)> onTyped;  // typed text (macro recording)

    void paint(Painter& p) override;
    bool mouseDown(const MouseEvent& e) override;
    bool mouseMove(const MouseEvent& e) override;
    bool mouseUp(const MouseEvent& e) override;
    bool wheel(int steps, int x, int y, Mods m) override;
    bool key(int k, Mods m) override;
    bool claimsKey(int k, Mods m) const override;
    bool textInput(const std::string& t) override;
    Cursor cursor(int x, int) const override { return x > width() - kScrollbarWidth - 2 ? Cursor::Arrow : Cursor::IBeam; }

private:
    struct Pos { size_t line = 0, col = 0; };
    bool less(const Pos& a, const Pos& b) const { return a.line != b.line ? a.line < b.line : a.col < b.col; }
    FontSpec fontFor(size_t line) const;
    int lineHeight(size_t line) const;
    int lineTop(size_t line) const;
    Pos hit(int x, int y) const;
    void ensureCaretVisible();
    void snapshot(bool grouped);
    bool deleteSelection();
    void changed();
    std::vector<std::string> lines_{""};
    std::vector<LineStyle> styles_;
    Pos caret_, anchor_;
    int scrollY_ = 0, scrollX_ = 0;
    bool mono_;
    bool dragging_ = false, draggingBar_ = false;
    struct Snap { std::vector<std::string> lines; Pos caret; };
    std::vector<Snap> undo_, redo_;
    double lastTyping_ = 0;
};

class ListBox : public Widget {
public:
    explicit ListBox(Widget* parent);
    void setItems(const std::vector<std::string>& items);
    const std::vector<std::string>& items() const { return items_; }
    void setCurrent(int i);
    int current() const { return current_; }
    std::function<void(int)> onSelect;
    std::function<void(int)> onActivate;  // double-click / Enter
    // Multi-selection: Ctrl+click toggles a row, Shift+click selects a range.
    bool multiSelect = false;
    std::vector<int> selectedRows() const;
    void setSelectedRows(const std::vector<int>& rows, int current);
    std::function<void(const std::vector<int>& rows, int current)> onSelectionChanged;
    // Right click on a row (-1: below the last row), window coordinates for popupMenu().
    std::function<void(int row, int x, int y)> onContextMenu;
    void paint(Painter& p) override;
    bool mouseDown(const MouseEvent& e) override;
    bool mouseMove(const MouseEvent& e) override;
    bool wheel(int steps, int x, int y, Mods m) override;
    bool key(int k, Mods m) override;
    bool claimsKey(int k, Mods) const override { return k == KeyUp || k == KeyDown || k == KeyReturn; }
    int rowHeight() const;
private:
    void selectionChanged();
    std::vector<std::string> items_;
    std::vector<char> marked_;  // multi-selection flags
    int current_ = -1, scroll_ = 0, anchor_ = -1;
    bool dragBar_ = false;
};

// Opens a box with the items: a scrollbar when there are many, typed letters find one.
class ComboBox : public Widget {
public:
    explicit ComboBox(Widget* parent, const std::vector<std::string>& items = {});
    void setItems(const std::vector<std::string>& items) { items_ = items; update(); }
    const std::vector<std::string>& items() const { return items_; }
    // Favorites: a star beside every item from `firstFavorite` on; starred ones are also listed at the top.
    bool useFavorites = false;
    int firstFavorite = 0;
    std::vector<std::string> favorites;
    std::string favoritesTitle, othersTitle;
    std::function<void()> onFavorites;  // the user changed them
    std::function<void()> onOpen;       // before the box opens: last chance for setItems()
    void setCurrent(int i) { current_ = i; update(); }
    int current() const { return current_; }
    std::function<void(int)> onChange;
    void paint(Painter& p) override;
    bool mouseDown(const MouseEvent& e) override;
    bool key(int k, Mods m) override;
    bool claimsKey(int k, Mods m) const override { return k == KeyUp || k == KeyDown || (k == ' ' && !m.ctrl); }
    FontSpec font;
    void open();
private:
    void choose(int i);
    std::vector<std::string> items_;
    int current_ = 0;
};

class Slider : public Widget {
public:
    Slider(Widget* parent, int lo, int hi);
    void setValue(int v);
    int value() const { return value_; }
    std::function<void(int, bool)> onChange;  // value, final (mouse released)
    void paint(Painter& p) override;
    bool mouseDown(const MouseEvent& e) override;
    bool mouseMove(const MouseEvent& e) override;
    bool mouseUp(const MouseEvent& e) override;
    bool key(int k, Mods m) override;
private:
    int fromX(int x) const;
    int lo_, hi_, value_;
    bool drag_ = false;
};

class ProgressBar : public Widget {
public:
    explicit ProgressBar(Widget* parent) : Widget(parent) {}
    void setRange(int total) { total_ = total; update(); }
    void setValue(int v) { value_ = v; update(); }
    void paint(Painter& p) override;
private:
    int total_ = 100, value_ = 0;
};

class GroupBox : public Widget {
public:
    GroupBox(Widget* parent, const std::string& title) : Widget(parent), title_(title) {}
    void paint(Painter& p) override;
private:
    std::string title_;
};

class TabWidget : public Widget {
public:
    explicit TabWidget(Widget* parent);
    Widget* addTab(const std::string& title);  // returns the page container
    void setCurrent(int i);
    int current() const { return current_; }
    Rect pageRect() const;
    std::function<void(int)> onChange;
    void paint(Painter& p) override;
    void layout() override;
    bool mouseDown(const MouseEvent& e) override;
private:
    std::vector<std::string> titles_;
    std::vector<Widget*> pages_;
    int current_ = 0;
};

// Vertically scrolling container. layoutFn(yOffset, width) positions the children of content()
// and returns the content height.
class ScrollArea : public Widget {
public:
    explicit ScrollArea(Widget* parent);
    Widget* content() { return content_; }
    std::function<int(int, int)> layoutFn;
    void layout() override;
    void paint(Painter& p) override;
    bool wheel(int steps, int x, int y, Mods m) override;
    bool mouseDown(const MouseEvent& e) override;
    bool mouseMove(const MouseEvent& e) override;
private:
    Widget* content_;
    int scroll_ = 0, total_ = 0;
    bool drag_ = false;
    int dragStart_ = 0, dragScroll_ = 0;
};

struct MenuItem {
    std::string label;      // already translated
    std::string shortcut;   // display text
    std::function<void()> action;
    std::function<bool()> checked;  // null: not checkable
    bool radio = false;
    bool separator = false;
    bool enabled = true;
};

struct Menu {
    std::string title;
    std::vector<MenuItem> items;
};

// Keyboard: Tab reaches the bar (←/→ pick a title, Enter/↓/Space open it); F10 or Alt+<first letter>
// opens a menu from anywhere. In an open menu ↑/↓/Home/End move, Enter/Space run the item,
// ←/→ and Tab/Shift+Tab move to the neighbouring menu, Esc returns to the bar, Esc again leaves it.
class MenuBar : public Widget {
public:
    explicit MenuBar(Widget* parent);
    ~MenuBar() override;
    void setMenus(std::vector<Menu> menus);
    const std::vector<Menu>& menus() const { return menus_; }
    void paint(Painter& p) override;
    bool mouseDown(const MouseEvent& e) override;
    bool mouseMove(const MouseEvent& e) override;
    bool key(int k, Mods m) override;
    bool claimsKey(int k, Mods m) const override;
    void focusChanged(bool f) override;
    bool paintsBackground() const override { return true; }
    void activate(int index = 0);  // keyboard entry: focus the bar and open a menu
    int openIndex = -1;
    int hotIndex() const { return hot_; }

private:
    void open(int i, bool fromKeyboard);
    void leave();  // back to the widget that had the focus before
    bool access(int k, Mods m);
    int itemAt(int x) const;
    int titleX(int i) const;
    std::vector<Menu> menus_;
    int hot_ = 0;
    Widget* before_ = nullptr;
    bool switching_ = false;
};

struct PopupOptions {
    std::function<void()> onClose;
    std::function<void()> beforeAction;      // runs after the popup closed, before the item's action
    std::function<void(int)> onSideways;     // ←/→/Tab: -1 / +1 (menu bars switch menus)
    bool highlightFirst = false;             // opened from the keyboard
};

// Shows a popup list of items at a global position (menus, "Add ▾").
void popupMenu(Window* w, int x, int y, std::vector<MenuItem> items, std::function<void()> onClose = nullptr);
void popupMenu(Window* w, int x, int y, std::vector<MenuItem> items, PopupOptions options);

// Custom-drawn area (viewports, timeline strip, previews).
class Canvas : public Widget {
public:
    explicit Canvas(Widget* parent) : Widget(parent) {}
    std::function<void(Painter&)> onPaint;
    std::function<bool(const MouseEvent&)> onMouseDown, onMouseMove, onMouseUp;
    std::function<bool(int, int, int, Mods)> onWheel;
    std::function<bool(int, Mods)> onKey;
    std::function<void()> onLeave;
    Cursor cursorShape = Cursor::Arrow;
    void paint(Painter& p) override { if (onPaint) onPaint(p); }
    bool mouseDown(const MouseEvent& e) override { return onMouseDown ? onMouseDown(e) : false; }
    bool mouseMove(const MouseEvent& e) override { return onMouseMove ? onMouseMove(e) : false; }
    bool mouseUp(const MouseEvent& e) override { return onMouseUp ? onMouseUp(e) : false; }
    bool wheel(int s, int x, int y, Mods m) override { return onWheel ? onWheel(s, x, y, m) : false; }
    bool key(int k, Mods m) override { return onKey ? onKey(k, m) : false; }
    // Viewports take plain keys (Tab toggles the 3D mode, F frames, arrows nudge) and Ctrl+D;
    // unhandled keys still fall through to the window's shortcuts.
    bool claimsKey(int k, Mods m) const override { return focusable && onKey && (!m.ctrl || k == 'D'); }
    void mouseLeave() override { if (onLeave) onLeave(); }
    Cursor cursor(int, int) const override { return cursorShape; }
};

}  // namespace ui
}  // namespace haba
