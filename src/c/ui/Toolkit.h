// Toolkit.h - portable widget toolkit core: widgets, top-level windows, event loop, timers.
// Widgets paint into the window's software framebuffer; a Platform backend presents it.
#pragma once
#include "Painter.h"
#include "Platform.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace haba {
namespace ui {

// Theme colours (shared palettes, src/c/app/Themes).
Color themeColor(const char* role);
FontSpec uiFont(int delta = 0, bool bold = false);
FontSpec monoFont();

struct MouseEvent {
    int x = 0, y = 0;  // widget-local
    MouseButton button = MouseButton::Left;
    Mods mods;
    int clicks = 1;
    bool buttonDown = false;
};

class Window;

class Widget {
public:
    explicit Widget(Widget* parent);
    virtual ~Widget();
    Widget(const Widget&) = delete;
    Widget& operator=(const Widget&) = delete;

    void setGeometry(int x, int y, int w, int h);
    const Rect& geometry() const { return geom_; }
    int width() const { return geom_.w; }
    int height() const { return geom_.h; }
    Rect globalRect() const;
    void setVisible(bool v);
    bool visible() const { return visible_; }
    bool visibleInTree() const;
    void setEnabled(bool e) { enabled_ = e; update(); }
    bool enabled() const;
    Widget* parent() const { return parent_; }
    const std::vector<Widget*>& children() const { return children_; }
    Window* window() const;
    void update();  // schedule a repaint
    void setFocus();
    bool hasFocus() const;
    void raise();   // paint above siblings

    std::string role;        // theme role (accent, key, muted, ...)
    bool focusable = false;      // reachable with Tab
    bool focusOnClick = true;    // a click moves the keyboard focus here (menu bars: no)

    // Overridables
    virtual void paint(Painter& p);
    virtual void layout() {}
    virtual bool mouseDown(const MouseEvent&) { return false; }
    virtual bool mouseMove(const MouseEvent&) { return false; }
    virtual bool mouseUp(const MouseEvent&) { return false; }
    virtual void mouseLeave() {}
    virtual bool wheel(int steps, int x, int y, Mods m) { (void)steps; (void)x; (void)y; (void)m; return false; }
    virtual bool key(int key, Mods m) { (void)key; (void)m; return false; }
    virtual bool textInput(const std::string&) { return false; }
    // True when the widget handles this key itself (so window shortcuts must not take it).
    virtual bool claimsKey(int key, Mods m) const { (void)key; (void)m; return false; }
    virtual void focusChanged(bool) { update(); }
    virtual Cursor cursor(int, int) const { return Cursor::Arrow; }
    virtual bool paintsBackground() const { return false; }

    Widget* childAt(int x, int y);  // deepest visible enabled child (local coords)

private:
    friend class Window;
    void detach(Widget* c);
    Widget* parent_;
    std::vector<Widget*> children_;
    Rect geom_;
    bool visible_ = true;
    bool enabled_ = true;
};

struct Shortcut {
    int key;
    bool ctrl, shift;
    std::function<void()> action;
};

class Window : public WindowEvents {
public:
    Window(const std::string& title, int w, int h, Window* owner = nullptr);
    virtual ~Window();
    Widget* root() { return root_.get(); }
    void setTitle(const std::string& t);
    const std::string& title() const { return title_; }
    void show();
    void close();     // destroys the native window; exec() returns
    bool isOpen() const { return native_ != nullptr; }
    int exec();       // modal: runs until closed; returns result()
    void setResult(int r) { result_ = r; }
    int result() const { return result_; }
    void update() { dirty_ = true; }
    void paintNow();
    void setFocusWidget(Widget* w);
    Widget* focusWidget() const { return focus_; }
    void widgetDestroyed(Widget* w);
    void addShortcut(int key, bool ctrl, bool shift, std::function<void()> fn);
    void clearShortcuts() { shortcuts_.clear(); }
    // Popups (menus, drop-down lists): drawn on top, get input first, closed on outside click.
    void openPopup(Widget* popup);
    void closePopup();
    Widget* popup() const { return popup_; }
    PlatformWindow* native() const { return native_; }
    Window* owner() const { return owner_; }
    int width() const { return w_; }
    int height() const { return h_; }
    void setMinimumSize(int w, int h);

    std::function<bool()> canClose;  // return false to keep the window open
    // Keyboard access to the menu bar (F10, Alt+letter); installed by MenuBar.
    std::function<bool(int, Mods)> menuAccess;
    bool contains(const Widget* w) const;  // w is (still) part of this window
    std::function<void()> onLayout;        // called after resize

    // WindowEvents
    void onResize(int w, int h) override;
    void onExpose() override { dirty_ = true; }
    void onMouseDown(MouseButton b, int x, int y, Mods m, int clicks) override;
    void onMouseMove(int x, int y, Mods m, bool anyButtonDown) override;
    void onMouseUp(MouseButton b, int x, int y, Mods m) override;
    void onMouseLeave() override;
    void onWheel(int steps, int x, int y, Mods m) override;
    void onKey(int key, Mods m) override;
    void onText(const std::string& utf8) override;
    void onCloseRequest() override;

    bool dirty() const { return dirty_; }
    static const std::vector<Window*>& all();
    bool blocked() const;  // a modal child is open

private:
    void paintWidget(Painter& p, Widget* w);
    Widget* hitTest(int x, int y, int& lx, int& ly);
    MouseEvent local(Widget* w, int x, int y, Mods m) const;
    PlatformWindow* native_ = nullptr;
    Window* owner_;
    std::unique_ptr<Widget> root_;
    std::vector<uint32_t> fb_;
    int w_, h_;
    bool dirty_ = true;
    Widget* focus_ = nullptr;
    Widget* capture_ = nullptr;
    Widget* hover_ = nullptr;
    Widget* popup_ = nullptr;
    std::vector<Shortcut> shortcuts_;
    int result_ = 0;
    std::string title_;
    bool modal_ = false;
    Cursor cursor_ = Cursor::Arrow;
};

// Event loop, timers and deferred calls (single UI thread).
class Application {
public:
    static Application& instance();
    int addTimer(int ms, bool repeat, std::function<void()> fn);
    void removeTimer(int id);
    void post(std::function<void()> fn);  // run on the next loop iteration (UI thread only)
    bool step(int maxWaitMs = -1);       // one iteration; false when quitting
    // For a host with its own event loop: everything step() does except waiting for events. Returns the
    // milliseconds until it should be called again, -1: not before something happens.
    int process();
    int run();
    void quit() { quit_ = true; }
    void resume() { quit_ = false; }  // tests: reuse the loop after quit()
    bool quitting() const { return quit_; }
    double now() const;
private:
    void paintWindows();
    void runDue();
    int nextDue() const;  // milliseconds, -1: nothing
    struct Timer { int id; double due; int ms; bool repeat; std::function<void()> fn; };
    std::vector<Timer> timers_;
    std::vector<std::function<void()>> posted_;
    int nextId_ = 1;
    bool quit_ = false;
};

}  // namespace ui
}  // namespace haba
