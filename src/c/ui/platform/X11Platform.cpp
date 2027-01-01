// X11Platform.cpp - Linux/BSD backend written directly against Xlib (no GUI toolkit).
//   windows ........ XCreateWindow, WM_DELETE_WINDOW, _NET_WM_NAME, WM_TRANSIENT_FOR
//   presenting ..... MIT-SHM shared images when available, XPutImage otherwise
//   input .......... core events; text through XIM/XIC (Xutf8LookupString) for dead keys and IMEs
//   clipboard ...... the CLIPBOARD selection (UTF8_STRING / STRING / TARGETS)
//   text ........... FreeType glyphs, fonts and per-character fallback chosen with fontconfig
#include "../Platform.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <X11/extensions/XShm.h>
#include <sys/ipc.h>
#include <sys/shm.h>

#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SYNTHESIS_H

#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace haba {
namespace ui {

namespace {

// ------------------------------------------------------------------ text (FreeType + fontconfig)
class FtText : public TextRasterizer {
public:
    FtText() {
        if (FT_Init_FreeType(&lib_) != 0) lib_ = nullptr;
        FcInit();
    }
    ~FtText() override {
        for (auto& f : faces_) if (f.second) FT_Done_Face(f.second);
        for (auto& s : sets_) if (s.second.fonts) FcFontSetDestroy(s.second.fonts);
        if (lib_) FT_Done_FreeType(lib_);
    }

    FontMetrics metrics(const FontSpec& f) override {
        FontMetrics m;
        FT_Face face = primary(f);
        if (!face) {
            m.ascent = f.size * 3 / 4 + 1;
            m.descent = f.size / 4 + 1;
        } else {
            FT_Set_Pixel_Sizes(face, 0, static_cast<FT_UInt>(f.size));
            m.ascent = static_cast<int>((face->size->metrics.ascender + 63) >> 6);
            m.descent = static_cast<int>((-face->size->metrics.descender + 63) >> 6);
        }
        m.lineHeight = m.ascent + m.descent + 2;
        return m;
    }

    Glyph glyph(const FontSpec& f, uint32_t cp) override {
        Glyph g;
        if (cp == '\t') cp = ' ';
        FT_Face face = faceFor(f, cp);
        if (!face) {  // no fonts at all: boxes, so layout still works
            g.advance = f.size / 2;
            return g;
        }
        FT_Set_Pixel_Sizes(face, 0, static_cast<FT_UInt>(f.size));
        FT_UInt index = FT_Get_Char_Index(face, cp);
        if (FT_Load_Glyph(face, index, FT_LOAD_DEFAULT | FT_LOAD_TARGET_LIGHT) != 0) {
            g.advance = f.size / 2;
            return g;
        }
        FT_GlyphSlot slot = face->glyph;
        // Synthesize bold when the chosen face has no bold weight.
        if (f.bold && !(face->style_flags & FT_STYLE_FLAG_BOLD)) FT_GlyphSlot_Embolden(slot);
        if (f.italic && !(face->style_flags & FT_STYLE_FLAG_ITALIC)) FT_GlyphSlot_Oblique(slot);
        if (FT_Render_Glyph(slot, FT_RENDER_MODE_NORMAL) != 0) {
            g.advance = static_cast<int>((slot->advance.x + 32) >> 6);
            return g;
        }
        const FT_Bitmap& bm = slot->bitmap;
        g.width = static_cast<int>(bm.width);
        g.height = static_cast<int>(bm.rows);
        g.left = slot->bitmap_left;
        g.top = slot->bitmap_top;
        g.advance = static_cast<int>((slot->advance.x + 32) >> 6);
        g.alpha.resize(static_cast<size_t>(g.width) * g.height);
        for (int y = 0; y < g.height; ++y) {
            const unsigned char* row = bm.buffer + static_cast<long>(y) * bm.pitch;
            for (int x = 0; x < g.width; ++x) {
                unsigned char a;
                if (bm.pixel_mode == FT_PIXEL_MODE_MONO) a = (row[x >> 3] & (0x80 >> (x & 7))) ? 255 : 0;
                else a = row[x];
                g.alpha[static_cast<size_t>(y) * g.width + x] = a;
            }
        }
        return g;
    }

    std::vector<std::string> families() override {
        std::vector<std::string> out;
        FcPattern* all = FcPatternCreate();
        FcPatternAddBool(all, FC_SCALABLE, FcTrue);
        FcObjectSet* wanted = FcObjectSetBuild(FC_FAMILY, static_cast<char*>(nullptr));
        FcFontSet* fonts = FcFontList(nullptr, all, wanted);
        for (int i = 0; fonts && i < fonts->nfont; ++i) {
            FcChar8* name = nullptr;
            if (FcPatternGetString(fonts->fonts[i], FC_FAMILY, 0, &name) == FcResultMatch && name[0] != '.') out.push_back(reinterpret_cast<const char*>(name));
        }
        if (fonts) FcFontSetDestroy(fonts);
        FcObjectSetDestroy(wanted);
        FcPatternDestroy(all);
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

private:
    struct FontSet {
        FcFontSet* fonts = nullptr;      // sorted by preference (fontconfig)
        FcPattern* pattern = nullptr;    // the configured request (kept for FcFontRenderPrepare)
        FT_Face primary = nullptr;
        std::map<uint32_t, FT_Face> byChar;  // fallback cache
    };

    FontSet& set(const FontSpec& f) {
        FontSpec key = f;
        key.size = 0;  // faces are shared across sizes
        auto it = sets_.find(key);
        if (it != sets_.end()) return it->second;
        FontSet& s = sets_[key];
        if (!lib_) return s;
        FcPattern* p = FcPatternCreate();
        if (f.family) FcPatternAddString(p, FC_FAMILY, reinterpret_cast<const FcChar8*>(fontFamilyName(f.family).c_str()));
        // Prefer widely available families (DejaVu/Noto) so glyph coverage is predictable.
        if (f.mono) {
            for (const char* fam : {"DejaVu Sans Mono", "Noto Sans Mono", "Liberation Mono", "monospace"})
                FcPatternAddString(p, FC_FAMILY, reinterpret_cast<const FcChar8*>(fam));
            FcPatternAddInteger(p, FC_SPACING, FC_MONO);
        } else {
            for (const char* fam : {"Noto Sans", "DejaVu Sans", "Liberation Sans", "sans-serif"})
                FcPatternAddString(p, FC_FAMILY, reinterpret_cast<const FcChar8*>(fam));
        }
        FcPatternAddInteger(p, FC_WEIGHT, f.bold ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR);
        FcPatternAddInteger(p, FC_SLANT, f.italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
        FcConfigSubstitute(nullptr, p, FcMatchPattern);
        FcDefaultSubstitute(p);
        FcResult r;
        s.fonts = FcFontSort(nullptr, p, FcTrue, nullptr, &r);
        s.pattern = p;
        if (s.fonts && s.fonts->nfont > 0) s.primary = open(s.fonts->fonts[0]);
        return s;
    }

    FT_Face primary(const FontSpec& f) { return set(f).primary; }

    FT_Face faceFor(const FontSpec& f, uint32_t cp) {
        FontSet& s = set(f);
        if (!s.primary) return nullptr;
        if (cp < 0x80 || FT_Get_Char_Index(s.primary, cp) != 0) return s.primary;
        auto it = s.byChar.find(cp);
        if (it != s.byChar.end()) return it->second;
        FT_Face found = s.primary;  // tofu from the primary font if nothing covers it
        for (int i = 1; s.fonts && i < s.fonts->nfont; ++i) {
            FcCharSet* cs = nullptr;
            if (FcPatternGetCharSet(s.fonts->fonts[i], FC_CHARSET, 0, &cs) != FcResultMatch || !FcCharSetHasChar(cs, cp))
                continue;
            FT_Face face = open(s.fonts->fonts[i]);
            if (face && FT_Get_Char_Index(face, cp) != 0) { found = face; break; }
        }
        s.byChar[cp] = found;
        return found;
    }

    FT_Face open(FcPattern* font) {
        FcChar8* file = nullptr;
        int index = 0;
        if (FcPatternGetString(font, FC_FILE, 0, &file) != FcResultMatch) return nullptr;
        FcPatternGetInteger(font, FC_INDEX, 0, &index);
        std::string key = std::string(reinterpret_cast<const char*>(file)) + "#" + std::to_string(index);
        auto it = faces_.find(key);
        if (it != faces_.end()) return it->second;
        FT_Face face = nullptr;
        if (FT_New_Face(lib_, reinterpret_cast<const char*>(file), index, &face) != 0) face = nullptr;
        if (face && !FT_IS_SCALABLE(face) && face->num_fixed_sizes == 0) { FT_Done_Face(face); face = nullptr; }
        faces_[key] = face;
        return face;
    }

    FT_Library lib_ = nullptr;
    std::map<FontSpec, FontSet> sets_;
    std::map<std::string, FT_Face> faces_;
};

// ------------------------------------------------------------------ windows
class X11Platform;

class X11Window : public PlatformWindow {
public:
    X11Window(X11Platform* p, WindowEvents* e, ::Window w) : plat(p), events(e), xwin(w) {}
    ~X11Window() override;
    void setTitle(const std::string& utf8) override;
    void present(const uint32_t* pixels, int w, int h) override;
    void show() override;
    void setCursor(Cursor c) override;
    void setMinimumSize(int w, int h) override;
    void raise() override;

    void releaseImage();
    bool ensureImage(int w, int h);

    X11Platform* plat;
    WindowEvents* events;
    ::Window xwin;
    XIC xic = nullptr;
    GC gc = nullptr;
    XImage* image = nullptr;
    XShmSegmentInfo shm{};
    bool usingShm = false;
    std::vector<uint32_t> staging;  // XPutImage path, or when the visual needs conversion
    int width = 0, height = 0;
    bool mapped = false;
    bool focusTaken = false;
    // double-click detection
    Time lastClickTime = 0;
    int lastClickX = -100, lastClickY = -100, clickCount = 0;
    unsigned lastClickButton = 0;
};

bool gShmError = false;
int shmErrorHandler(Display*, XErrorEvent*) {
    gShmError = true;
    return 0;
}

// Xlib's default handler exits the process on any protocol error (for example focusing a
// window the window manager has just unmapped). Report and continue instead.
int nonFatalErrorHandler(Display* d, XErrorEvent* e) {
    char text[256];
    XGetErrorText(d, e->error_code, text, sizeof(text));
    std::fprintf(stderr, "haba-editor: X11 error ignored: %s (request %d)\n", text, e->request_code);
    return 0;
}

class X11Platform : public Platform {
public:
    X11Platform() {
        XInitThreads();
        dpy = XOpenDisplay(nullptr);
        if (!dpy) throw std::runtime_error("cannot open the X display (is DISPLAY set?)");
        XSetErrorHandler(nonFatalErrorHandler);
        screen = DefaultScreen(dpy);
        visual = DefaultVisual(dpy, screen);
        depth = DefaultDepth(dpy, screen);
        directPixels = depth >= 24 && visual->red_mask == 0xff0000 && visual->green_mask == 0x00ff00 &&
                       visual->blue_mask == 0x0000ff && ImageByteOrder(dpy) == LSBFirst;
        int major, minor;
        Bool pixmaps;
        shmAvailable = XShmQueryVersion(dpy, &major, &minor, &pixmaps) && std::getenv("HABA_NO_SHM") == nullptr;
        // Remote displays cannot share memory with us.
        const char* d = std::getenv("DISPLAY");
        if (d && d[0] != ':' && std::strncmp(d, "unix:", 5) != 0) shmAvailable = false;

        auto atom = [this](const char* n) { return XInternAtom(dpy, n, False); };
        WM_PROTOCOLS = atom("WM_PROTOCOLS");
        WM_DELETE_WINDOW = atom("WM_DELETE_WINDOW");
        NET_WM_NAME = atom("_NET_WM_NAME");
        UTF8_STRING = atom("UTF8_STRING");
        CLIPBOARD = atom("CLIPBOARD");
        TARGETS = atom("TARGETS");
        HABA_SELECTION = atom("HABA_SELECTION");
        NET_WM_WINDOW_TYPE = atom("_NET_WM_WINDOW_TYPE");
        NET_WM_WINDOW_TYPE_DIALOG = atom("_NET_WM_WINDOW_TYPE_DIALOG");
        INCR = atom("INCR");

        XSetLocaleModifiers("");
        xim = XOpenIM(dpy, nullptr, nullptr, nullptr);
        if (!xim) {
            XSetLocaleModifiers("@im=none");
            xim = XOpenIM(dpy, nullptr, nullptr, nullptr);
        }
        helper = XCreateSimpleWindow(dpy, RootWindow(dpy, screen), 0, 0, 1, 1, 0, 0, 0);
        XSelectInput(dpy, helper, PropertyChangeMask);

        cursors[static_cast<int>(Cursor::Arrow)] = XCreateFontCursor(dpy, XC_left_ptr);
        cursors[static_cast<int>(Cursor::IBeam)] = XCreateFontCursor(dpy, XC_xterm);
        cursors[static_cast<int>(Cursor::Cross)] = XCreateFontCursor(dpy, XC_crosshair);
        cursors[static_cast<int>(Cursor::SizeWE)] = XCreateFontCursor(dpy, XC_sb_h_double_arrow);
        cursors[static_cast<int>(Cursor::Hand)] = XCreateFontCursor(dpy, XC_hand2);
    }

    ~X11Platform() override {
        for (X11Window* w : std::vector<X11Window*>(windows)) destroyWindow(w);
        for (::Cursor c : cursors) if (c) XFreeCursor(dpy, c);
        XDestroyWindow(dpy, helper);
        if (xim) XCloseIM(xim);
        XCloseDisplay(dpy);
    }

    PlatformWindow* createWindow(WindowEvents* events, const std::string& title, int w, int h, PlatformWindow* owner) override {
        XSetWindowAttributes a{};
        a.background_pixel = WhitePixel(dpy, screen);
        a.bit_gravity = NorthWestGravity;
        a.event_mask = ExposureMask | StructureNotifyMask | KeyPressMask | KeyReleaseMask | ButtonPressMask |
                       ButtonReleaseMask | PointerMotionMask | LeaveWindowMask | FocusChangeMask;
        int x = 0, y = 0;
        auto* ow = static_cast<X11Window*>(owner);
        if (ow) {  // centre dialogs over their owner
            ::Window child;
            int ox = 0, oy = 0;
            XTranslateCoordinates(dpy, ow->xwin, RootWindow(dpy, screen), 0, 0, &ox, &oy, &child);
            x = std::max(0, ox + (ow->width - w) / 2);
            y = std::max(0, oy + (ow->height - h) / 3);
        }
        ::Window xw = XCreateWindow(dpy, RootWindow(dpy, screen), x, y, static_cast<unsigned>(w), static_cast<unsigned>(h), 0,
                                    CopyFromParent, InputOutput, CopyFromParent, CWBackPixel | CWBitGravity | CWEventMask, &a);
        auto* win = new X11Window(this, events, xw);
        win->width = w;
        win->height = h;
        XSetWMProtocols(dpy, xw, &WM_DELETE_WINDOW, 1);
        long pid = static_cast<long>(getpid());  // lets desktops (and tools) map windows to the process
        XChangeProperty(dpy, xw, XInternAtom(dpy, "_NET_WM_PID", False), XA_CARDINAL, 32, PropModeReplace,
                        reinterpret_cast<unsigned char*>(&pid), 1);
        XClassHint* ch = XAllocClassHint();
        ch->res_name = const_cast<char*>("haba-editor");
        ch->res_class = const_cast<char*>("HabaEditor");
        XSetClassHint(dpy, xw, ch);
        XFree(ch);
        if (ow) {
            XSetTransientForHint(dpy, xw, ow->xwin);
            XChangeProperty(dpy, xw, NET_WM_WINDOW_TYPE, XA_ATOM, 32, PropModeReplace,
                            reinterpret_cast<unsigned char*>(&NET_WM_WINDOW_TYPE_DIALOG), 1);
            XSizeHints* sh = XAllocSizeHints();
            sh->flags = PPosition;
            sh->x = x;
            sh->y = y;
            XSetWMNormalHints(dpy, xw, sh);
            XFree(sh);
        }
        win->setTitle(title);
        win->gc = XCreateGC(dpy, xw, 0, nullptr);
        if (xim) {
            win->xic = XCreateIC(xim, XNInputStyle, XIMPreeditNothing | XIMStatusNothing, XNClientWindow, xw, XNFocusWindow, xw,
                                 nullptr);
            if (win->xic) {
                long mask = 0;
                XGetICValues(win->xic, XNFilterEvents, &mask, nullptr);
                XSelectInput(dpy, xw, a.event_mask | mask);
            }
        }
        windows.push_back(win);
        return win;
    }

    void destroyWindow(PlatformWindow* pw) override {
        auto* w = static_cast<X11Window*>(pw);
        windows.erase(std::remove(windows.begin(), windows.end(), w), windows.end());
        delete w;
        XFlush(dpy);
    }

    X11Window* find(::Window xw) {
        for (X11Window* w : windows) if (w->xwin == xw) return w;
        return nullptr;
    }

    bool pump(int timeoutMs) override {
        XFlush(dpy);
        if (XPending(dpy) == 0 && timeoutMs != 0) {
            pollfd pfd{ConnectionNumber(dpy), POLLIN, 0};
            poll(&pfd, 1, timeoutMs < 0 ? -1 : timeoutMs);
        }
        while (XPending(dpy) > 0) {
            XEvent ev;
            XNextEvent(dpy, &ev);
            if (XFilterEvent(&ev, None)) continue;
            dispatch(ev);
        }
        return true;
    }

    std::string clipboardText() override {
        ::Window owner = XGetSelectionOwner(dpy, CLIPBOARD);
        if (owner == None) return std::string();
        if (owner == helper) return clipboard;
        for (Atom target : {UTF8_STRING, static_cast<Atom>(XA_STRING)}) {
            XDeleteProperty(dpy, helper, HABA_SELECTION);
            XConvertSelection(dpy, CLIPBOARD, target, HABA_SELECTION, helper, CurrentTime);
            XFlush(dpy);
            XEvent ev;
            if (!waitFor(SelectionNotify, helper, ev, 1000)) return std::string();
            if (ev.xselection.property == None) continue;  // target refused: try the next
            return readProperty(HABA_SELECTION);
        }
        return std::string();
    }

    void setClipboardText(const std::string& utf8) override {
        clipboard = utf8;
        XSetSelectionOwner(dpy, CLIPBOARD, helper, CurrentTime);
        XFlush(dpy);
    }

    TextRasterizer& text() override { return text_; }

    Display* dpy = nullptr;
    int screen = 0;
    Visual* visual = nullptr;
    int depth = 24;
    bool directPixels = true;
    bool shmAvailable = false;
    XIM xim = nullptr;

private:
    // Waits for a specific event on `w` (other events keep being dispatched).
    bool waitFor(int type, ::Window w, XEvent& out, int timeoutMs) {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        for (;;) {
            if (XCheckTypedWindowEvent(dpy, w, type, &out)) return true;
            // Keep serving our own selection while waiting (copy+paste within the app).
            XEvent other;
            while (XCheckTypedEvent(dpy, SelectionRequest, &other)) dispatch(other);
            auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
            if (left <= 0) return false;
            pollfd pfd{ConnectionNumber(dpy), POLLIN, 0};
            poll(&pfd, 1, static_cast<int>(std::min<long long>(left, 50)));
            XPending(dpy);  // read into the queue
        }
    }

    std::string readProperty(Atom prop) {
        std::string out;
        Atom type;
        int format;
        unsigned long items, after;
        unsigned char* data = nullptr;
        if (XGetWindowProperty(dpy, helper, prop, 0, 0x7fffffff, True, AnyPropertyType, &type, &format, &items, &after, &data) !=
            Success)
            return out;
        if (type == INCR) {  // large transfer in chunks
            if (data) XFree(data);
            for (;;) {
                XEvent ev;
                if (!waitFor(PropertyNotify, helper, ev, 2000)) break;
                if (ev.xproperty.state != PropertyNewValue || ev.xproperty.atom != prop) continue;
                data = nullptr;
                if (XGetWindowProperty(dpy, helper, prop, 0, 0x7fffffff, True, AnyPropertyType, &type, &format, &items, &after,
                                       &data) != Success)
                    break;
                if (items == 0) { if (data) XFree(data); break; }
                out.append(reinterpret_cast<char*>(data), items * static_cast<unsigned long>(format / 8));
                XFree(data);
            }
            return out;
        }
        if (data) {
            if (type == XA_STRING) {  // Latin-1 -> UTF-8
                for (unsigned long i = 0; i < items; ++i) {
                    unsigned char c = data[i];
                    if (c < 0x80) out += static_cast<char>(c);
                    else { out += static_cast<char>(0xC0 | (c >> 6)); out += static_cast<char>(0x80 | (c & 0x3F)); }
                }
            } else {
                out.assign(reinterpret_cast<char*>(data), items * static_cast<unsigned long>(format / 8));
            }
            XFree(data);
        }
        return out;
    }

    void serveSelection(const XSelectionRequestEvent& r) {
        XSelectionEvent reply{};
        reply.type = SelectionNotify;
        reply.requestor = r.requestor;
        reply.selection = r.selection;
        reply.target = r.target;
        reply.time = r.time;
        reply.property = r.property == None ? r.target : r.property;
        if (r.target == TARGETS) {
            Atom targets[] = {TARGETS, UTF8_STRING, XA_STRING};
            XChangeProperty(dpy, r.requestor, reply.property, XA_ATOM, 32, PropModeReplace,
                            reinterpret_cast<unsigned char*>(targets), 3);
        } else if (r.target == UTF8_STRING || r.target == XA_STRING) {
            XChangeProperty(dpy, r.requestor, reply.property, r.target, 8, PropModeReplace,
                            reinterpret_cast<const unsigned char*>(clipboard.data()), static_cast<int>(clipboard.size()));
        } else {
            reply.property = None;
        }
        XSendEvent(dpy, r.requestor, False, 0, reinterpret_cast<XEvent*>(&reply));
        XFlush(dpy);
    }

    static Mods mods(unsigned state) {
        Mods m;
        m.shift = (state & ShiftMask) != 0;
        m.ctrl = (state & ControlMask) != 0;
        m.alt = (state & Mod1Mask) != 0;
        return m;
    }

    static int translateKey(KeySym ks) {
        switch (ks) {
            case XK_Left: case XK_KP_Left: return KeyLeft;
            case XK_Right: case XK_KP_Right: return KeyRight;
            case XK_Up: case XK_KP_Up: return KeyUp;
            case XK_Down: case XK_KP_Down: return KeyDown;
            case XK_Home: case XK_KP_Home: return KeyHome;
            case XK_End: case XK_KP_End: return KeyEnd;
            case XK_Page_Up: case XK_KP_Page_Up: return KeyPageUp;
            case XK_Page_Down: case XK_KP_Page_Down: return KeyPageDown;
            case XK_BackSpace: return KeyBackspace;
            case XK_Delete: case XK_KP_Delete: return KeyDelete;
            case XK_Insert: case XK_KP_Insert: return KeyInsert;
            case XK_Return: case XK_KP_Enter: return KeyReturn;
            case XK_Escape: return KeyEscape;
            case XK_Tab: case XK_ISO_Left_Tab: return KeyTab;
            case XK_F1: return KeyF1;
            case XK_F2: return KeyF2;
            case XK_F3: return KeyF3;
            case XK_F4: return KeyF4;
            case XK_F5: return KeyF5;
            case XK_F6: return KeyF6;
            case XK_F7: return KeyF7;
            case XK_F8: return KeyF8;
            case XK_F9: return KeyF9;
            case XK_F10: return KeyF10;
            case XK_F11: return KeyF11;
            case XK_F12: return KeyF12;
            default: break;
        }
        if (ks >= 0x20 && ks < 0x7f) {
            int c = static_cast<int>(ks);
            if (c >= 'a' && c <= 'z') c -= 32;
            return c;
        }
        return KeyNone;
    }

    void dispatch(XEvent& ev) {
        if (ev.type == SelectionRequest) { serveSelection(ev.xselectionrequest); return; }
        if (ev.type == SelectionClear) { if (ev.xselectionclear.window == helper) clipboard.clear(); return; }
        X11Window* w = find(ev.xany.window);
        if (!w) return;
        WindowEvents* e = w->events;
        switch (ev.type) {
            case Expose:
                if (ev.xexpose.count == 0) e->onExpose();
                break;
            case ConfigureNotify: {
                // Only the latest size matters.
                XEvent next;
                while (XCheckTypedWindowEvent(dpy, w->xwin, ConfigureNotify, &next)) ev = next;
                if (ev.xconfigure.width != w->width || ev.xconfigure.height != w->height) {
                    w->width = ev.xconfigure.width;
                    w->height = ev.xconfigure.height;
                    e->onResize(w->width, w->height);
                }
                break;
            }
            case MapNotify:
                w->mapped = true;
                // Without a window manager (or with focus-follows-mouse) new windows would
                // not get the keyboard; take it once when mapped, like a WM would.
                if (!w->focusTaken) {
                    w->focusTaken = true;
                    XSetInputFocus(dpy, w->xwin, RevertToParent, CurrentTime);
                }
                e->onExpose();
                break;
            case UnmapNotify: w->mapped = false; break;
            case FocusIn: if (w->xic) XSetICFocus(w->xic); break;
            case FocusOut: if (w->xic) XUnsetICFocus(w->xic); break;
            case ClientMessage:
                if (static_cast<Atom>(ev.xclient.message_type) == WM_PROTOCOLS &&
                    static_cast<Atom>(ev.xclient.data.l[0]) == WM_DELETE_WINDOW)
                    e->onCloseRequest();
                break;
            case ButtonPress: {
                const XButtonEvent& b = ev.xbutton;
                Mods m = mods(b.state);
                if (b.button == 4 || b.button == 5) { e->onWheel(b.button == 4 ? 1 : -1, b.x, b.y, m); break; }
                if (b.button > 5) break;  // horizontal scrolling / extra buttons
                MouseButton mb = b.button == 1 ? MouseButton::Left : b.button == 2 ? MouseButton::Middle : MouseButton::Right;
                bool again = b.button == w->lastClickButton && b.time - w->lastClickTime < 400 &&
                             std::abs(b.x - w->lastClickX) < 5 && std::abs(b.y - w->lastClickY) < 5;
                w->clickCount = again ? w->clickCount + 1 : 1;
                w->lastClickTime = b.time;
                w->lastClickX = b.x;
                w->lastClickY = b.y;
                w->lastClickButton = b.button;
                e->onMouseDown(mb, b.x, b.y, m, w->clickCount);
                break;
            }
            case ButtonRelease: {
                const XButtonEvent& b = ev.xbutton;
                if (b.button < 1 || b.button > 3) break;
                MouseButton mb = b.button == 1 ? MouseButton::Left : b.button == 2 ? MouseButton::Middle : MouseButton::Right;
                e->onMouseUp(mb, b.x, b.y, mods(b.state));
                break;
            }
            case MotionNotify: {
                XEvent next;  // compress motion
                while (XCheckTypedWindowEvent(dpy, w->xwin, MotionNotify, &next)) ev = next;
                const XMotionEvent& mo = ev.xmotion;
                bool down = (mo.state & (Button1Mask | Button2Mask | Button3Mask)) != 0;
                e->onMouseMove(mo.x, mo.y, mods(mo.state), down);
                break;
            }
            case LeaveNotify:
                if (ev.xcrossing.mode == NotifyNormal) e->onMouseLeave();
                break;
            case KeyPress: {
                XKeyEvent& k = ev.xkey;
                Mods m = mods(k.state);
                char buf[64];
                KeySym ks = NoSymbol;
                int n = 0;
                Status st = 0;
                if (w->xic) n = Xutf8LookupString(w->xic, &k, buf, sizeof(buf) - 1, &ks, &st);
                else n = XLookupString(&k, buf, sizeof(buf) - 1, &ks, nullptr);
                if (n < 0) n = 0;
                buf[n] = 0;
                // Shortcuts use the unshifted key of the first group (Ctrl+Z with any layout state).
                KeySym base = XLookupKeysym(&k, 0);
                int key = translateKey(ks != NoSymbol ? ks : base);
                if (m.ctrl || key == KeyNone) {
                    int alt = translateKey(base);
                    if (alt != KeyNone && (m.ctrl || key == KeyNone)) key = alt;
                }
                if (key != KeyNone) e->onKey(key, m);
                // Text: printable characters without Ctrl/Alt.
                if (n > 0 && !m.ctrl && !m.alt && static_cast<unsigned char>(buf[0]) >= 0x20 && buf[0] != 0x7f) {
                    // The key handler may have closed the window.
                    if (find(k.window)) e->onText(std::string(buf, static_cast<size_t>(n)));
                }
                break;
            }
            default:
                break;
        }
    }

public:
    ::Window helper = 0;
    std::vector<X11Window*> windows;
    ::Cursor cursors[5] = {};
    Atom WM_PROTOCOLS, WM_DELETE_WINDOW, NET_WM_NAME, UTF8_STRING, CLIPBOARD, TARGETS, HABA_SELECTION, NET_WM_WINDOW_TYPE,
        NET_WM_WINDOW_TYPE_DIALOG, INCR;

private:
    std::string clipboard;
    FtText text_;
};

// ------------------------------------------------------------------ X11Window
X11Window::~X11Window() {
    releaseImage();
    if (xic) XDestroyIC(xic);
    if (gc) XFreeGC(plat->dpy, gc);
    XDestroyWindow(plat->dpy, xwin);
}

void X11Window::setTitle(const std::string& utf8) {
    XChangeProperty(plat->dpy, xwin, plat->NET_WM_NAME, plat->UTF8_STRING, 8, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(utf8.data()), static_cast<int>(utf8.size()));
    // Legacy WM_NAME (ASCII only is safe there).
    std::string ascii;
    for (unsigned char c : utf8) ascii += c < 0x80 ? static_cast<char>(c) : '?';
    XStoreName(plat->dpy, xwin, ascii.c_str());
}

void X11Window::releaseImage() {
    if (!image) return;
    Display* d = plat->dpy;
    if (usingShm) {
        XShmDetach(d, &shm);
        XSync(d, False);
        image->data = nullptr;
        XDestroyImage(image);
        shmdt(shm.shmaddr);
        shmctl(shm.shmid, IPC_RMID, nullptr);
    } else {
        image->data = nullptr;  // the staging vector owns the pixels
        XDestroyImage(image);
    }
    image = nullptr;
    usingShm = false;
}

bool X11Window::ensureImage(int w, int h) {
    if (image && image->width == w && image->height == h) return true;
    releaseImage();
    Display* d = plat->dpy;
    if (plat->shmAvailable) {
        image = XShmCreateImage(d, plat->visual, static_cast<unsigned>(plat->depth), ZPixmap, nullptr, &shm,
                                static_cast<unsigned>(w), static_cast<unsigned>(h));
        if (image) {
            shm.shmid = shmget(IPC_PRIVATE, static_cast<size_t>(image->bytes_per_line) * h, IPC_CREAT | 0600);
            if (shm.shmid >= 0) {
                shm.shmaddr = image->data = static_cast<char*>(shmat(shm.shmid, nullptr, 0));
                shm.readOnly = False;
                gShmError = false;
                XErrorHandler old = XSetErrorHandler(shmErrorHandler);
                XShmAttach(d, &shm);
                XSync(d, False);
                XSetErrorHandler(old);
                if (!gShmError && shm.shmaddr != reinterpret_cast<char*>(-1)) {
                    usingShm = true;
                    return true;
                }
                if (shm.shmaddr != reinterpret_cast<char*>(-1)) shmdt(shm.shmaddr);
                shmctl(shm.shmid, IPC_RMID, nullptr);
            }
            image->data = nullptr;
            XDestroyImage(image);
            image = nullptr;
        }
        plat->shmAvailable = false;  // e.g. a sandboxed or remote server: use XPutImage from now on
    }
    staging.assign(static_cast<size_t>(w) * h, 0);
    image = XCreateImage(d, plat->visual, static_cast<unsigned>(plat->depth), ZPixmap, 0, reinterpret_cast<char*>(staging.data()),
                         static_cast<unsigned>(w), static_cast<unsigned>(h), 32, w * 4);
    return image != nullptr;
}

void X11Window::present(const uint32_t* pixels, int w, int h) {
    if (w <= 0 || h <= 0 || !ensureImage(w, h)) return;
    Display* d = plat->dpy;
    if (plat->directPixels && image->bits_per_pixel == 32) {
        for (int y = 0; y < h; ++y)
            std::memcpy(image->data + static_cast<size_t>(y) * image->bytes_per_line, pixels + static_cast<size_t>(y) * w,
                        static_cast<size_t>(w) * 4);
    } else {  // unusual visuals (16-bit, BGR): convert pixel by pixel
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                uint32_t p = pixels[static_cast<size_t>(y) * w + x];
                unsigned long v = 0;
                auto put = [&](unsigned long mask, uint32_t c8) {
                    if (!mask) return;
                    int shift = 0, bits = 0;
                    while (!((mask >> shift) & 1)) ++shift;
                    while ((mask >> (shift + bits)) & 1) ++bits;
                    v |= (static_cast<unsigned long>(c8 >> (8 - std::min(bits, 8))) << shift) & mask;
                };
                put(plat->visual->red_mask, (p >> 16) & 255);
                put(plat->visual->green_mask, (p >> 8) & 255);
                put(plat->visual->blue_mask, p & 255);
                XPutPixel(image, x, y, v);
            }
    }
    if (usingShm) XShmPutImage(d, xwin, gc, image, 0, 0, 0, 0, static_cast<unsigned>(w), static_cast<unsigned>(h), False);
    else XPutImage(d, xwin, gc, image, 0, 0, 0, 0, static_cast<unsigned>(w), static_cast<unsigned>(h));
    if (usingShm) XSync(d, False);  // the buffer is reused next frame
    else XFlush(d);
}

void X11Window::show() {
    XMapRaised(plat->dpy, xwin);
    XFlush(plat->dpy);
}

void X11Window::setCursor(Cursor c) {
    XDefineCursor(plat->dpy, xwin, plat->cursors[static_cast<int>(c)]);
    XFlush(plat->dpy);
}

void X11Window::setMinimumSize(int w, int h) {
    XSizeHints* sh = XAllocSizeHints();
    long supplied = 0;
    XGetWMNormalHints(plat->dpy, xwin, sh, &supplied);
    sh->flags |= PMinSize;
    sh->min_width = w;
    sh->min_height = h;
    XSetWMNormalHints(plat->dpy, xwin, sh);
    XFree(sh);
}

void X11Window::raise() {
    if (!mapped) return;
    XRaiseWindow(plat->dpy, xwin);
    XSetInputFocus(plat->dpy, xwin, RevertToParent, CurrentTime);
    XFlush(plat->dpy);
}

}  // namespace

std::unique_ptr<Platform> createX11Platform() { return std::unique_ptr<Platform>(new X11Platform()); }

}  // namespace ui
}  // namespace haba
