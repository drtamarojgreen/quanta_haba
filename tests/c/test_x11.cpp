// Tests of the X11 backend (src/c/ui/platform/X11Platform.cpp) with a real display: windows,
// drawing, synthetic input events (keys, buttons, wheel, motion, leave, close), resizing, cursors,
// dialogs and the clipboard in both directions. Passes without running anything when there is no
// display (DISPLAY unset), so headless CI is unaffected.
#include "simple_test_framework.h"
#include "Toolkit.h"
#include "Widgets.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>
#include <unistd.h>

namespace hu = haba::ui;
using haba::ui::Application;
using haba::ui::Canvas;
using haba::ui::FontMetrics;
using haba::ui::FontSpec;
using haba::ui::Glyph;
using haba::ui::Label;
using haba::ui::LineEdit;
using haba::ui::MouseEvent;
using haba::ui::Painter;
using haba::ui::Platform;
using haba::ui::Rect;
using haba::ui::TextRasterizer;
using haba::ui::monoFont;
using haba::ui::uiFont;

namespace {

bool haveDisplay() {
    const char* d = std::getenv("DISPLAY");
    if (!d || !*d) return false;
    Display* dpy = XOpenDisplay(nullptr);
    if (!dpy) return false;
    XCloseDisplay(dpy);
    return true;
}

Platform& x11() {
    static bool installed = [] {
        unsetenv("HABA_UI_HEADLESS");
        Platform::install(Platform::createDefault());
        return true;
    }();
    (void)installed;
    return Platform::instance();
}

// Pumps the toolkit's event loop for `ms` milliseconds (or until `done`).
void pumpFor(int ms, const std::function<bool()>& done = nullptr) {
    auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end) {
        Application::instance().step(10);
        if (done && done()) return;
    }
}

// Finds a top-level X window by its WM_NAME (window managers may reparent it into a frame).
::Window findByName(Display* dpy, ::Window w, const std::string& name) {
    char* n = nullptr;
    if (XFetchName(dpy, w, &n) && n) {
        bool match = name == n;
        XFree(n);
        if (match) return w;
    }
    ::Window root, parent, *kids = nullptr;
    unsigned count = 0;
    if (!XQueryTree(dpy, w, &root, &parent, &kids, &count)) return 0;
    ::Window found = 0;
    for (unsigned i = 0; i < count && !found; ++i) found = findByName(dpy, kids[i], name);
    if (kids) XFree(kids);
    return found;
}

struct Client {  // a second connection that sends events to the test's window
    Display* dpy = XOpenDisplay(nullptr);
    ~Client() { XCloseDisplay(dpy); }
    void key(::Window w, KeySym ks, unsigned state = 0) {
        XKeyEvent e{};
        e.type = KeyPress;
        e.display = dpy;
        e.window = w;
        e.root = DefaultRootWindow(dpy);
        e.state = state;
        e.keycode = XKeysymToKeycode(dpy, ks);
        e.same_screen = True;
        e.time = CurrentTime;
        XSendEvent(dpy, w, True, KeyPressMask, reinterpret_cast<XEvent*>(&e));
        e.type = KeyRelease;
        XSendEvent(dpy, w, True, KeyReleaseMask, reinterpret_cast<XEvent*>(&e));
        XFlush(dpy);
    }
    void button(::Window w, int type, unsigned button, int x, int y, Time t, unsigned state = 0) {
        XButtonEvent e{};
        e.type = type;
        e.display = dpy;
        e.window = w;
        e.root = DefaultRootWindow(dpy);
        e.button = button;
        e.x = x;
        e.y = y;
        e.state = state;
        e.time = t;
        e.same_screen = True;
        XSendEvent(dpy, w, True, type == ButtonPress ? ButtonPressMask : ButtonReleaseMask, reinterpret_cast<XEvent*>(&e));
        XFlush(dpy);
    }
    void motion(::Window w, int x, int y, unsigned state) {
        XMotionEvent e{};
        e.type = MotionNotify;
        e.display = dpy;
        e.window = w;
        e.x = x;
        e.y = y;
        e.state = state;
        e.same_screen = True;
        XSendEvent(dpy, w, True, PointerMotionMask, reinterpret_cast<XEvent*>(&e));
        XFlush(dpy);
    }
    void leave(::Window w) {
        XCrossingEvent e{};
        e.type = LeaveNotify;
        e.display = dpy;
        e.window = w;
        e.mode = NotifyNormal;
        XSendEvent(dpy, w, True, LeaveWindowMask, reinterpret_cast<XEvent*>(&e));
        XFlush(dpy);
    }
    void close(::Window w) {
        XClientMessageEvent e{};
        e.type = ClientMessage;
        e.display = dpy;
        e.window = w;
        e.message_type = XInternAtom(dpy, "WM_PROTOCOLS", False);
        e.format = 32;
        e.data.l[0] = static_cast<long>(XInternAtom(dpy, "WM_DELETE_WINDOW", False));
        XSendEvent(dpy, w, False, NoEventMask, reinterpret_cast<XEvent*>(&e));
        XFlush(dpy);
    }
};

}  // namespace

bool X11_WindowsInputAndDrawing() {
    if (!haveDisplay()) { std::puts("  (no display: skipped)"); return true; }
    x11();
    const std::string title = "haba-x11-test-" + std::to_string(getpid());
    hu::Window w(title, 360, 240);
    auto* canvas = new Canvas(w.root());
    canvas->setGeometry(0, 0, 360, 140);
    int downs = 0, ups = 0, moves = 0, wheels = 0, leaves = 0, lastClicks = 0;
    haba::MouseButton lastButton = haba::MouseButton::Left;
    canvas->onMouseDown = [&](const MouseEvent& e) { ++downs; lastClicks = e.clicks; lastButton = e.button; return true; };
    canvas->onMouseUp = [&](const MouseEvent&) { ++ups; return true; };
    canvas->onMouseMove = [&](const MouseEvent&) { ++moves; return true; };
    canvas->onWheel = [&](int, int, int, haba::Mods) { ++wheels; return true; };
    canvas->onLeave = [&] { ++leaves; };
    canvas->onPaint = [](Painter& p) { p.fill(Rect(0, 0, 360, 140), 0x336699); };
    auto* label = new Label(w.root(), "Gr\xC3\xBC\xC3\x9F" "e \xE6\x97\xA5\xE6\x9C\xAC **");  // Latin-1, CJK, ASCII
    label->setGeometry(10, 150, 300, 24);
    auto* edit = new LineEdit(w.root());
    edit->setGeometry(10, 180, 200, 26);
    int saves = 0, closes = 0;
    w.addShortcut('S', true, false, [&] { ++saves; });
    w.canClose = [&] { ++closes; return false; };  // keep the window for the rest of the test
    w.setTitle(title);
    w.setMinimumSize(200, 150);
    w.show();
    Client c;
    ::Window xw = 0;
    pumpFor(3000, [&]() -> bool { xw = findByName(c.dpy, DefaultRootWindow(c.dpy), title); return xw != 0; });
    ASSERT_TRUE(xw != 0);
    pumpFor(200);
    w.paintNow();  // draws through the backend (shared memory or plain XPutImage)

    // Typing into the focused field, a shortcut, special keys.
    edit->setFocus();
    c.key(xw, XK_h);
    c.key(xw, XK_i);
    c.key(xw, XK_s, ControlMask);
    for (KeySym ks : {XK_Left, XK_Right, XK_Home, XK_End, XK_BackSpace, XK_Delete, XK_Tab, XK_F1, XK_F10, XK_Escape})
        c.key(xw, ks);
    pumpFor(3000, [&]() -> bool { return saves > 0 && !edit->text().empty(); });
    ASSERT_EQ(1, saves);
    ASSERT_TRUE(edit->text().find('h') != std::string::npos);

    // Mouse: a double click, the right button, the wheel, a drag, leaving the window.
    Time t = 100000;
    c.button(xw, ButtonPress, 1, 50, 50, t);
    c.button(xw, ButtonRelease, 1, 50, 50, t + 10);
    c.button(xw, ButtonPress, 1, 51, 50, t + 100);  // within 400 ms and 5 px: a double click
    c.button(xw, ButtonRelease, 1, 51, 50, t + 110);
    pumpFor(3000, [&]() -> bool { return ups >= 2; });
    ASSERT_EQ(2, lastClicks);
    c.button(xw, ButtonPress, 3, 60, 60, t + 2000);
    c.button(xw, ButtonRelease, 3, 60, 60, t + 2010);
    c.button(xw, ButtonPress, 4, 60, 60, t + 3000);  // wheel up
    c.button(xw, ButtonPress, 5, 60, 60, t + 3100);  // wheel down
    c.button(xw, ButtonPress, 6, 60, 60, t + 3200);  // horizontal scroll: ignored
    c.motion(xw, 70, 70, Button1Mask);
    c.motion(xw, 80, 80, 0);
    c.leave(xw);
    pumpFor(3000, [&]() -> bool { return wheels >= 2 && leaves >= 1 && moves >= 1; });
    ASSERT_TRUE(lastButton == haba::MouseButton::Right);
    ASSERT_EQ(2, wheels);
    ASSERT_TRUE(moves >= 1);
    ASSERT_EQ(1, leaves);

    // Resizing (ConfigureNotify), cursors, raising, closing.
    XResizeWindow(c.dpy, xw, 420, 300);
    XFlush(c.dpy);
    pumpFor(3000, [&]() -> bool { return w.width() == 420; });
    ASSERT_EQ(420, w.width());
    for (hu::Cursor cur : {hu::Cursor::IBeam, hu::Cursor::Cross, hu::Cursor::SizeWE, hu::Cursor::Hand, hu::Cursor::Arrow}) w.native()->setCursor(cur);
    w.native()->raise();
    c.close(xw);
    pumpFor(3000, [&]() -> bool { return closes > 0; });
    ASSERT_EQ(1, closes);

    // A dialog window (transient, dialog type), shown and closed.
    {
        hu::Window dialog("haba-x11-dialog", 200, 120, &w);
        dialog.show();
        pumpFor(150);
        dialog.paintNow();
        dialog.close();
    }
    pumpFor(50);
    w.canClose = nullptr;
    w.close();
    pumpFor(50);
    return true;
}

bool X11_ClipboardBothWays() {
    if (!haveDisplay()) { std::puts("  (no display: skipped)"); return true; }
    Platform& p = x11();
    // Our own selection.
    p.setClipboardText("from haba \xE2\x9C\x93");
    ASSERT_EQ(std::string("from haba \xE2\x9C\x93"), p.clipboardText());

    // Another client reads it (the backend serves TARGETS and UTF8_STRING while we pump).
    std::atomic<bool> done{false};
    std::string received;
    std::thread reader([&] {
        Display* d = XOpenDisplay(nullptr);
        ::Window win = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, 1, 1, 0, 0, 0);
        Atom clip = XInternAtom(d, "CLIPBOARD", False), utf8 = XInternAtom(d, "UTF8_STRING", False),
             prop = XInternAtom(d, "HABA_TEST", False), targets = XInternAtom(d, "TARGETS", False);
        for (Atom target : {targets, utf8}) {
            XConvertSelection(d, clip, target, prop, win, CurrentTime);
            XFlush(d);
            for (int i = 0; i < 200; ++i) {
                XEvent ev;
                if (XCheckTypedWindowEvent(d, win, SelectionNotify, &ev)) {
                    if (target == utf8 && ev.xselection.property != None) {
                        Atom type;
                        int format;
                        unsigned long items, after;
                        unsigned char* data = nullptr;
                        XGetWindowProperty(d, win, prop, 0, 1 << 20, True, AnyPropertyType, &type, &format, &items, &after, &data);
                        if (data) { received.assign(reinterpret_cast<char*>(data), items); XFree(data); }
                    }
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        XDestroyWindow(d, win);
        XCloseDisplay(d);
        done = true;
    });
    pumpFor(5000, [&]() -> bool { return done.load(); });
    reader.join();
    ASSERT_EQ(std::string("from haba \xE2\x9C\x93"), received);

    // Another client owns the clipboard: we read it from there (UTF-8 and Latin-1 offers).
    std::atomic<bool> stop{false};
    std::atomic<bool> owning{false};
    std::thread owner([&] {
        Display* d = XOpenDisplay(nullptr);
        ::Window win = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, 1, 1, 0, 0, 0);
        Atom clip = XInternAtom(d, "CLIPBOARD", False), utf8 = XInternAtom(d, "UTF8_STRING", False);
        XSetSelectionOwner(d, clip, win, CurrentTime);
        XFlush(d);
        owning = true;
        const std::string text = "other app text";
        while (!stop) {
            XEvent ev;
            if (XCheckTypedWindowEvent(d, win, SelectionRequest, &ev)) {
                const XSelectionRequestEvent& r = ev.xselectionrequest;
                XSelectionEvent reply{};
                reply.type = SelectionNotify;
                reply.requestor = r.requestor;
                reply.selection = r.selection;
                reply.target = r.target;
                reply.time = r.time;
                reply.property = None;
                if (r.target == utf8) {  // refuse XA_STRING so the UTF-8 path is used first
                    XChangeProperty(d, r.requestor, r.property, utf8, 8, PropModeReplace,
                                    reinterpret_cast<const unsigned char*>(text.data()), static_cast<int>(text.size()));
                    reply.property = r.property;
                }
                XSendEvent(d, r.requestor, False, 0, reinterpret_cast<XEvent*>(&reply));
                XFlush(d);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        XDestroyWindow(d, win);
        XCloseDisplay(d);
    });
    while (!owning) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    std::string got = p.clipboardText();
    stop = true;
    owner.join();
    ASSERT_EQ(std::string("other app text"), got);
    return true;
}

bool X11_TextRasterizer() {
    if (!haveDisplay()) { std::puts("  (no display: skipped)"); return true; }
    TextRasterizer& t = x11().text();
    FontSpec f = uiFont();
    FontMetrics m = t.metrics(f);
    ASSERT_TRUE(m.lineHeight > 0 && m.ascent > 0);
    Glyph a = t.glyph(f, 'A');
    ASSERT_TRUE(a.advance > 0);
    f.bold = true;
    ASSERT_TRUE(t.glyph(f, 'A').advance > 0);
    ASSERT_TRUE(t.glyph(uiFont(), 0x65E5).advance > 0);  // 日: a fallback font when the UI font lacks it
    ASSERT_TRUE(Painter::measure("monospace", monoFont()) > 0);
    return true;
}

struct X11TestRegistrar {
    X11TestRegistrar() {
        add_test_case("X11_WindowsInputAndDrawing", X11_WindowsInputAndDrawing);
        add_test_case("X11_ClipboardBothWays", X11_ClipboardBothWays);
        add_test_case("X11_TextRasterizer", X11_TextRasterizer);
    }
};
static X11TestRegistrar x11_registrar_instance;
