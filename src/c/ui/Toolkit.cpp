#include "Toolkit.h"
#include "I18n.h"
#include "Themes.h"
#include <algorithm>
#include <chrono>

namespace haba {
namespace ui {

Color themeColor(const char* role) { return haba::color(role); }

FontSpec uiFont(int delta, bool bold) {
    FontSpec f;
    f.size = 13 + delta;
    f.bold = bold;
    return f;
}

FontSpec monoFont() {
    FontSpec f;
    f.size = 13;
    f.mono = true;
    return f;
}

// ------------------------------------------------------------------ Widget
Widget::Widget(Widget* parent) : parent_(parent) {
    if (parent_) parent_->children_.push_back(this);
}

Widget::~Widget() {
    for (Widget* c : std::vector<Widget*>(children_)) {
        c->parent_ = nullptr;
        delete c;
    }
    for (Window* w : Window::all()) w->widgetDestroyed(this);
    if (parent_) parent_->detach(this);
}

void Widget::detach(Widget* c) { children_.erase(std::remove(children_.begin(), children_.end(), c), children_.end()); }

void Widget::setGeometry(int x, int y, int w, int h) {
    Rect n(x, y, std::max(0, w), std::max(0, h));
    bool resized = n.w != geom_.w || n.h != geom_.h;
    geom_ = n;
    if (resized) layout();
    update();
}

Rect Widget::globalRect() const {
    Rect r = geom_;
    for (Widget* p = parent_; p; p = p->parent_) { r.x += p->geom_.x; r.y += p->geom_.y; }
    return r;
}

void Widget::setVisible(bool v) {
    if (visible_ == v) return;
    visible_ = v;
    if (!v) if (Window* w = window()) w->widgetDestroyed(this);  // drop focus/capture inside
    update();
}

bool Widget::visibleInTree() const {
    for (const Widget* w = this; w; w = w->parent_) if (!w->visible_) return false;
    return true;
}

bool Widget::enabled() const {
    for (const Widget* w = this; w; w = w->parent_) if (!w->enabled_) return false;
    return true;
}

Window* Widget::window() const {
    const Widget* w = this;
    while (w->parent_) w = w->parent_;
    for (Window* win : Window::all()) if (win->root() == w || win->popup() == w) return win;
    return nullptr;
}

void Widget::update() { if (Window* w = window()) w->update(); }
void Widget::setFocus() { if (Window* w = window()) w->setFocusWidget(this); }
bool Widget::hasFocus() const { Window* w = window(); return w && w->focusWidget() == this; }

void Widget::raise() {
    if (!parent_) return;
    auto& c = parent_->children_;
    c.erase(std::remove(c.begin(), c.end(), this), c.end());
    c.push_back(this);
    update();
}

void Widget::paint(Painter& p) {
    if (paintsBackground()) p.fill(Rect(0, 0, geom_.w, geom_.h), themeColor("bg"));
}

Widget* Widget::childAt(int x, int y) {
    for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
        Widget* c = *it;
        if (!c->visible_ || !c->geom_.contains(x, y)) continue;
        Widget* deeper = c->childAt(x - c->geom_.x, y - c->geom_.y);
        return deeper ? deeper : c;
    }
    return nullptr;
}

// ------------------------------------------------------------------ Window
namespace {
std::vector<Window*>& windows() {
    static std::vector<Window*> w;
    return w;
}

class RootWidget : public Widget {
public:
    RootWidget() : Widget(nullptr) {}
    bool paintsBackground() const override { return true; }
};
}  // namespace

const std::vector<Window*>& Window::all() { return windows(); }

Window::Window(const std::string& title, int w, int h, Window* owner)
    : owner_(owner), root_(new RootWidget()), w_(w), h_(h), title_(title) {
    windows().push_back(this);
    root_->setGeometry(0, 0, w, h);
    fb_.assign(static_cast<size_t>(w) * h, 0);
    native_ = Platform::instance().createWindow(this, title, w, h, owner ? owner->native_ : nullptr);
}

Window::~Window() {
    close();
    focus_ = capture_ = hover_ = nullptr;
    if (popup_) { Widget* p = popup_; popup_ = nullptr; delete p; }
    root_.reset();
    auto& ws = windows();
    ws.erase(std::remove(ws.begin(), ws.end(), this), ws.end());
}

void Window::setTitle(const std::string& t) {
    title_ = t;
    if (native_) native_->setTitle(t);
}
void Window::show() { if (native_) { native_->show(); dirty_ = true; } }
void Window::setMinimumSize(int w, int h) { if (native_) native_->setMinimumSize(w, h); }

void Window::close() {
    if (!native_) return;
    closePopup();
    PlatformWindow* n = native_;
    native_ = nullptr;
    Platform::instance().destroyWindow(n);
    if (owner_ && owner_->native_) owner_->native_->raise();
}

bool Window::blocked() const {
    for (Window* w : windows())
        if (w != this && w->modal_ && w->native_) {
            for (Window* o = w->owner_; o; o = o->owner_) if (o == this) return true;
        }
    return false;
}

int Window::exec() {
    modal_ = true;
    show();
    while (native_ && Application::instance().step()) {
    }
    modal_ = false;
    return result_;
}

void Window::widgetDestroyed(Widget* w) {
    auto inside = [w](Widget* x) {
        for (Widget* p = x; p; p = p->parent()) if (p == w) return true;
        return false;
    };
    if (focus_ && inside(focus_)) focus_ = nullptr;
    if (capture_ && inside(capture_)) capture_ = nullptr;
    if (hover_ && inside(hover_)) hover_ = nullptr;
    if (popup_ == w) popup_ = nullptr;
}

bool Window::contains(const Widget* w) const {
    if (!w) return false;
    std::function<bool(const Widget*)> search = [&](const Widget* n) {
        if (n == w) return true;
        for (const Widget* c : n->children()) if (search(c)) return true;
        return false;
    };
    return search(root_.get()) || (popup_ && search(popup_));
}

void Window::setFocusWidget(Widget* w) {
    if (focus_ == w) return;
    Widget* old = focus_;
    focus_ = w;
    if (old) old->focusChanged(false);
    if (w) w->focusChanged(true);
    dirty_ = true;
}

void Window::addShortcut(int key, bool ctrl, bool shift, std::function<void()> fn) {
    shortcuts_.push_back({key, ctrl, shift, std::move(fn)});
}

void Window::openPopup(Widget* p) {
    closePopup();
    popup_ = p;
    dirty_ = true;
}

void Window::closePopup() {
    if (!popup_) return;
    Widget* p = popup_;
    popup_ = nullptr;
    if (capture_ && capture_ == p) capture_ = nullptr;
    delete p;
    dirty_ = true;
}

void Window::onResize(int w, int h) {
    if (w == w_ && h == h_) return;
    w_ = std::max(1, w);
    h_ = std::max(1, h);
    fb_.assign(static_cast<size_t>(w_) * h_, 0);
    root_->setGeometry(0, 0, w_, h_);
    if (onLayout) onLayout();
    closePopup();
    dirty_ = true;
}

void Window::paintWidget(Painter& p, Widget* w) {
    if (!w->visible()) return;
    const Rect& g = w->geometry();
    p.translate(g.x, g.y);
    p.pushClip(Rect(0, 0, g.w, g.h));
    if (!p.clip().empty()) {
        w->paint(p);
        for (Widget* c : w->children()) paintWidget(p, c);
    }
    p.popClip();
    p.translate(-g.x, -g.y);
}

void Window::paintNow() {
    if (!native_) return;
    dirty_ = false;
    Painter p(fb_.data(), w_, h_);
    paintWidget(p, root_.get());
    if (popup_) paintWidget(p, popup_);
    if (blocked()) p.fillBlend(Rect(0, 0, w_, h_), 0x000000, 40);
    native_->present(fb_.data(), w_, h_);
}

Widget* Window::hitTest(int x, int y, int& lx, int& ly) {
    Widget* base = popup_ && popup_->geometry().contains(x, y) ? popup_ : root_.get();
    Widget* w = base == popup_ ? (popup_->childAt(x - popup_->geometry().x, y - popup_->geometry().y)) : root_->childAt(x, y);
    if (!w) w = base;
    while (w && !w->enabled()) w = w->parent();
    if (!w) w = root_.get();
    Rect g = w->globalRect();
    lx = x - g.x;
    ly = y - g.y;
    return w;
}

MouseEvent Window::local(Widget* w, int x, int y, Mods m) const {
    MouseEvent e;
    Rect g = w->globalRect();
    e.x = x - g.x;
    e.y = y - g.y;
    e.mods = m;
    return e;
}

void Window::onMouseDown(MouseButton b, int x, int y, Mods m, int clicks) {
    if (blocked()) return;
    if (popup_ && !popup_->geometry().contains(x, y)) {  // click outside closes the popup
        closePopup();
        return;
    }
    int lx, ly;
    Widget* w = hitTest(x, y, lx, ly);
    // Focus the first focusable ancestor.
    for (Widget* f = w; f; f = f->parent())
        if (f->focusable) {
            if (f->focusOnClick) setFocusWidget(f);
            break;
        }
    for (Widget* t = w; t; t = t->parent()) {
        MouseEvent te = local(t, x, y, m);
        te.button = b;
        te.clicks = clicks;
        te.buttonDown = true;
        if (t->mouseDown(te)) { capture_ = t; break; }
    }
    dirty_ = true;
}

void Window::onMouseMove(int x, int y, Mods m, bool down) {
    if (blocked()) return;
    Widget* target = capture_;
    int lx, ly;
    Widget* under = hitTest(x, y, lx, ly);
    if (!target) {
        if (hover_ != under) {
            if (hover_) hover_->mouseLeave();
            hover_ = under;
            dirty_ = true;
        }
        target = under;
    }
    Cursor c = target->cursor(x - target->globalRect().x, y - target->globalRect().y);
    if (c != cursor_ && native_) { cursor_ = c; native_->setCursor(c); }
    for (Widget* t = target; t; t = t->parent()) {
        MouseEvent e = local(t, x, y, m);
        e.buttonDown = down;
        if (t->mouseMove(e) || capture_) break;
    }
}

void Window::onMouseUp(MouseButton b, int x, int y, Mods m) {
    if (blocked()) return;
    Widget* t = capture_;
    capture_ = nullptr;
    if (!t) {
        int lx, ly;
        t = hitTest(x, y, lx, ly);
    }
    MouseEvent e = local(t, x, y, m);
    e.button = b;
    t->mouseUp(e);
    dirty_ = true;
}

void Window::onMouseLeave() {
    if (hover_) { hover_->mouseLeave(); hover_ = nullptr; }
}

void Window::onWheel(int steps, int x, int y, Mods m) {
    if (blocked()) return;
    int lx, ly;
    for (Widget* t = hitTest(x, y, lx, ly); t; t = t->parent()) {
        Rect g = t->globalRect();
        if (t->wheel(steps, x - g.x, y - g.y, m)) break;
    }
}

void Window::onKey(int key, Mods m) {
    if (blocked()) return;
    bool ctrl = m.ctrl;  // backends report the platform shortcut modifier (Cmd on macOS) as ctrl
    if (popup_ && key == KeyEscape) { closePopup(); return; }
    if (popup_) { popup_->key(key, m); return; }
    if (focus_ && focus_->claimsKey(key, m) && focus_->key(key, m)) { dirty_ = true; return; }
    if (menuAccess && menuAccess(key, m)) { dirty_ = true; return; }
    for (auto& s : shortcuts_)
        if (s.key == key && s.ctrl == ctrl && s.shift == m.shift) { s.action(); dirty_ = true; return; }
    for (Widget* t = focus_; t; t = t->parent())
        if (t->key(key, m)) { dirty_ = true; return; }
    if (key == KeyTab) {  // focus traversal
        std::vector<Widget*> order;
        std::function<void(Widget*)> collect = [&](Widget* w) {
            if (!w->visible() || !w->enabled()) return;
            if (w->focusable) order.push_back(w);
            for (Widget* c : w->children()) collect(c);
        };
        collect(root_.get());
        if (order.empty()) return;
        auto it = std::find(order.begin(), order.end(), focus_);
        size_t i = it == order.end() ? 0 : static_cast<size_t>(it - order.begin());
        i = m.shift ? (i + order.size() - 1) % order.size() : (it == order.end() ? 0 : (i + 1) % order.size());
        setFocusWidget(order[i]);
    }
}

void Window::onText(const std::string& t) {
    if (blocked()) return;
    if (focus_ && focus_->textInput(t)) dirty_ = true;
}

void Window::onCloseRequest() {
    if (blocked()) return;
    if (canClose && !canClose()) return;
    close();
}

// ------------------------------------------------------------------ Application
Application& Application::instance() {
    static Application a;
    return a;
}

double Application::now() const {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

int Application::addTimer(int ms, bool repeat, std::function<void()> fn) {
    int id = nextId_++;
    timers_.push_back({id, now() + ms / 1000.0, ms, repeat, std::move(fn)});
    return id;
}

void Application::removeTimer(int id) {
    timers_.erase(std::remove_if(timers_.begin(), timers_.end(), [id](const Timer& t) { return t.id == id; }), timers_.end());
}

void Application::post(std::function<void()> fn) { posted_.push_back(std::move(fn)); }

void Application::paintWindows() {
    for (Window* w : std::vector<Window*>(Window::all()))
        if (w->isOpen() && w->dirty()) w->paintNow();
}

int Application::nextDue() const {
    if (!posted_.empty()) return 0;
    double t = now();
    int wait = -1;
    for (auto& tm : timers_) {
        int ms = std::max(0, static_cast<int>((tm.due - t) * 1000));
        wait = wait < 0 ? ms : std::min(wait, ms);
    }
    return wait;
}

void Application::runDue() {
    double t = now();
    std::vector<int> due;
    for (auto& tm : timers_) if (tm.due <= t) due.push_back(tm.id);
    for (int id : due) {
        // A timer callback may remove other timers: re-check before running each one.
        auto it = std::find_if(timers_.begin(), timers_.end(), [id](const Timer& x) { return x.id == id; });
        if (it == timers_.end()) continue;
        std::function<void()> fn = it->fn;
        if (it->repeat) it->due = t + it->ms / 1000.0;
        else timers_.erase(it);
        fn();
    }
    auto posted = std::move(posted_);
    posted_.clear();
    for (auto& f : posted) f();
}

bool Application::step(int maxWait) {
    if (quit_) return false;
    // Paint first so the UI reflects the last events before we wait again.
    paintWindows();
    int due = nextDue();
    int wait = maxWait < 0 ? due : due < 0 ? maxWait : std::min(maxWait, due);
    if (!Platform::instance().pump(wait)) { quit_ = true; return false; }
    runDue();
    return !quit_;
}

int Application::process() {
    runDue();
    paintWindows();
    return nextDue();
}

int Application::run() {
    while (step()) {
        bool any = false;
        for (Window* w : Window::all()) if (w->isOpen()) any = true;
        if (!any) break;
    }
    return 0;
}

}  // namespace ui
}  // namespace haba
