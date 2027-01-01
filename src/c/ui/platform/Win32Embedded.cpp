#include "Win32Embedded.h"
#include "../Toolkit.h"
#include "Unicode.h"
#include <windows.h>
#include <windowsx.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>

namespace haba {
namespace ui {

namespace {

const wchar_t* kClass = L"HabaEmbeddedToolkit";

Mods currentMods() {
    Mods m;
    m.shift = GetKeyState(VK_SHIFT) < 0;
    m.ctrl = GetKeyState(VK_CONTROL) < 0;
    m.alt = GetKeyState(VK_MENU) < 0;
    if (m.ctrl && m.alt) m.ctrl = m.alt = false;  // AltGr: types characters
    return m;
}

int mapKey(WPARAM vk) {
    switch (vk) {
        case VK_LEFT: return KeyLeft;
        case VK_RIGHT: return KeyRight;
        case VK_UP: return KeyUp;
        case VK_DOWN: return KeyDown;
        case VK_HOME: return KeyHome;
        case VK_END: return KeyEnd;
        case VK_PRIOR: return KeyPageUp;
        case VK_NEXT: return KeyPageDown;
        case VK_BACK: return KeyBackspace;
        case VK_DELETE: return KeyDelete;
        case VK_INSERT: return KeyInsert;
        case VK_RETURN: return KeyReturn;
        case VK_ESCAPE: return KeyEscape;
        case VK_TAB: return KeyTab;
        case VK_SPACE: return ' ';
    }
    if (vk >= VK_F1 && vk <= VK_F12) return KeyF1 + static_cast<int>(vk - VK_F1);
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return static_cast<int>(vk);
    UINT c = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_CHAR) & 0xFFFF;
    return c >= 0x20 && c < 0x7F ? static_cast<int>(c) : KeyNone;
}

// ------------------------------------------------------------------ text
class GdiText : public TextRasterizer {
public:
    GdiText() : dc_(CreateCompatibleDC(nullptr)) {}
    ~GdiText() override {
        for (auto& f : fonts_) DeleteObject(f.second);
        DeleteDC(dc_);
    }

    FontMetrics metrics(const FontSpec& spec) override {
        SelectObject(dc_, font(spec, faces(spec)[0]));
        TEXTMETRICW tm;
        GetTextMetricsW(dc_, &tm);
        FontMetrics m;
        m.ascent = tm.tmAscent;
        m.descent = tm.tmDescent;
        m.lineHeight = tm.tmHeight + std::max<int>(1, tm.tmExternalLeading);
        return m;
    }

    Glyph glyph(const FontSpec& spec, uint32_t cp) override {
        Glyph g;
        // GDI has no glyph lookup for characters beyond U+FFFF: they are shown as a box.
        wchar_t c = cp < 0x10000 ? static_cast<wchar_t>(cp) : L'\x25A1';
        HFONT chosen = nullptr;
        for (const auto& face : faces(spec)) {
            HFONT f = font(spec, face);
            SelectObject(dc_, f);
            WORD index = 0xFFFF;
            if (GetGlyphIndicesW(dc_, &c, 1, &index, GGI_MARK_NONEXISTING_GLYPHS) != GDI_ERROR && index != 0xFFFF) { chosen = f; break; }
        }
        if (!chosen) SelectObject(dc_, font(spec, faces(spec)[0]));
        const MAT2 identity = {{0, 1}, {0, 0}, {0, 0}, {0, 1}};
        GLYPHMETRICS gm = {};
        DWORD size = GetGlyphOutlineW(dc_, c, GGO_GRAY8_BITMAP, &gm, 0, nullptr, &identity);
        if (size == GDI_ERROR) {
            SIZE s = {};
            GetTextExtentPoint32W(dc_, &c, 1, &s);
            g.advance = s.cx;
            return g;
        }
        g.advance = gm.gmCellIncX;
        if (size == 0) return g;  // a space
        std::vector<uint8_t> bits(size);
        GetGlyphOutlineW(dc_, c, GGO_GRAY8_BITMAP, &gm, size, bits.data(), &identity);
        g.width = static_cast<int>(gm.gmBlackBoxX);
        g.height = static_cast<int>(gm.gmBlackBoxY);
        g.left = gm.gmptGlyphOrigin.x;
        g.top = gm.gmptGlyphOrigin.y;
        g.alpha.resize(static_cast<size_t>(g.width) * static_cast<size_t>(g.height));
        size_t pitch = (static_cast<size_t>(g.width) + 3) & ~size_t(3);  // rows are DWORD aligned, values 0..64
        for (int y = 0; y < g.height; ++y)
            for (int x = 0; x < g.width; ++x)
                g.alpha[static_cast<size_t>(y) * static_cast<size_t>(g.width) + static_cast<size_t>(x)] =
                    static_cast<uint8_t>(std::min(255, bits[static_cast<size_t>(y) * pitch + static_cast<size_t>(x)] * 255 / 64));
        return g;
    }

    std::vector<std::string> families() override {
        std::vector<std::string> out;
        LOGFONTW lf = {};
        lf.lfCharSet = DEFAULT_CHARSET;
        EnumFontFamiliesExW(dc_, &lf, [](const LOGFONTW* f, const TEXTMETRICW*, DWORD type, LPARAM p) -> int {
            // '@': for vertical text. Raster fonts have no outlines to draw.
            if (f->lfFaceName[0] != L'@' && type != RASTER_FONTTYPE) reinterpret_cast<std::vector<std::string>*>(p)->push_back(narrow(f->lfFaceName));
            return 1;
        }, reinterpret_cast<LPARAM>(&out), 0);
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

private:
    static bool exists(const std::wstring& face) {
        HDC dc = GetDC(nullptr);
        LOGFONTW lf = {};
        lf.lfCharSet = DEFAULT_CHARSET;
        lstrcpynW(lf.lfFaceName, face.c_str(), LF_FACESIZE);
        bool found = false;
        EnumFontFamiliesExW(dc, &lf, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM p) -> int {
            *reinterpret_cast<bool*>(p) = true;
            return 0;
        }, reinterpret_cast<LPARAM>(&found), 0);
        ReleaseDC(nullptr, dc);
        return found;
    }

    // Installed faces, the first for normal text and the others for characters it lacks.
    const std::vector<std::wstring>& faces(const FontSpec& spec) {
        bool mono = spec.mono;
        std::vector<std::wstring>& list = faces_[{mono, spec.family}];
        if (list.empty()) {
            if (spec.family && exists(widen(fontFamilyName(spec.family)))) list.push_back(widen(fontFamilyName(spec.family)));
            for (const wchar_t* f : mono ? std::vector<const wchar_t*>{L"Consolas", L"DejaVu Sans Mono", L"Courier New"}
                                         : std::vector<const wchar_t*>{L"Segoe UI", L"DejaVu Sans", L"Tahoma", L"Arial"})
                if (exists(f)) { list.push_back(f); break; }
            if (list.empty()) list.push_back(L"");  // the system chooses
            for (const wchar_t* f : {L"Segoe UI", L"Segoe UI Symbol", L"Yu Gothic UI", L"Meiryo UI", L"MS UI Gothic", L"Microsoft YaHei UI", L"Malgun Gothic",
                                     L"Arial Unicode MS", L"DejaVu Sans", L"Noto Sans CJK JP", L"Murecho", L"Tahoma"})
                if (exists(f)) list.push_back(f);
        }
        return list;
    }

    HFONT font(const FontSpec& s, const std::wstring& face) {
        HFONT& f = fonts_[{s, face}];
        if (!f)
            f = CreateFontW(-s.size, 0, 0, 0, s.bold ? FW_BOLD : FW_NORMAL, s.italic, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                            CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, s.mono ? FIXED_PITCH | FF_MODERN : DEFAULT_PITCH | FF_SWISS, face.c_str());
        return f;
    }

    HDC dc_;
    std::map<std::pair<FontSpec, std::wstring>, HFONT> fonts_;
    std::map<std::pair<bool, uint16_t>, std::vector<std::wstring>> faces_;
};

// ------------------------------------------------------------------ window
class EmbeddedWindow : public PlatformWindow {
public:
    EmbeddedWindow(HWND parent, WindowEvents* e, int w, int h) : events(e) {
        static const bool registered = [] {
            WNDCLASSW wc = {};
            wc.lpfnWndProc = Proc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpszClassName = kClass;
            return RegisterClassW(&wc) != 0;
        }();
        (void)registered;
        hwnd = CreateWindowExW(0, kClass, L"", WS_CHILD | WS_TABSTOP | WS_CLIPSIBLINGS, 0, 0, w, h, parent, nullptr, GetModuleHandleW(nullptr), this);
    }
    ~EmbeddedWindow() override {
        events = nullptr;
        if (hwnd) DestroyWindow(hwnd);
    }

    void setTitle(const std::string&) override {}
    void show() override { ShowWindow(hwnd, SW_SHOW); }
    void setMinimumSize(int, int) override {}
    void raise() override { SetFocus(hwnd); }
    void setCursor(Cursor c) override {
        cursor_ = c;
        applyCursor();
    }
    void present(const uint32_t* pixels, int w, int h) override {
        frame_.assign(pixels, pixels + static_cast<size_t>(w) * static_cast<size_t>(h));
        width_ = w;
        height_ = h;
        HDC dc = GetDC(hwnd);
        blit(dc);
        ReleaseDC(hwnd, dc);
    }

    // Due timers, posted calls and painting. The next WM_TIMER comes when something is due.
    void service() {
        if (busy_) return;  // called from within, e.g. by the message loop of a message box
        busy_ = true;
        int wait = Application::instance().process();
        busy_ = false;
        if (!hwnd) return;
        if (wait < 0) KillTimer(hwnd, 1);
        else SetTimer(hwnd, 1, static_cast<UINT>(std::max(1, wait)), nullptr);
    }
    void wake() {  // a WM_PAINT comes after all waiting input
        const RECT corner = {0, 0, 1, 1};
        if (hwnd) InvalidateRect(hwnd, &corner, FALSE);
    }

    HWND hwnd = nullptr;
    WindowEvents* events;

private:
    void blit(HDC dc) {
        if (frame_.empty()) return;
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = width_;
        bi.bmiHeader.biHeight = -height_;  // top row first
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        SetDIBitsToDevice(dc, 0, 0, static_cast<DWORD>(width_), static_cast<DWORD>(height_), 0, 0, 0, static_cast<UINT>(height_), frame_.data(), &bi,
                          DIB_RGB_COLORS);
    }

    void applyCursor() {
        LPCWSTR id = cursor_ == Cursor::IBeam ? IDC_IBEAM : cursor_ == Cursor::Cross ? IDC_CROSS : cursor_ == Cursor::SizeWE ? IDC_SIZEWE
                     : cursor_ == Cursor::Hand ? IDC_HAND : IDC_ARROW;
        SetCursor(LoadCursorW(nullptr, id));
    }

    int clicks(int x, int y) {
        DWORD now = static_cast<DWORD>(GetMessageTime());
        bool again = now - lastClick_ <= GetDoubleClickTime() && std::abs(x - lastX_) <= GetSystemMetrics(SM_CXDOUBLECLK) &&
                     std::abs(y - lastY_) <= GetSystemMetrics(SM_CYDOUBLECLK);
        clicks_ = again ? clicks_ % 3 + 1 : 1;
        lastClick_ = now;
        lastX_ = x;
        lastY_ = y;
        return clicks_;
    }

    static LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            auto* created = static_cast<EmbeddedWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            created->hwnd = h;
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created));
        }
        auto* w = reinterpret_cast<EmbeddedWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (!w || !w->events) return DefWindowProcW(h, msg, wp, lp);
        if (msg == WM_NCDESTROY) {  // also when the host window is destroyed first
            SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            w->hwnd = nullptr;
            return DefWindowProcW(h, msg, wp, lp);
        }
        return w->handle(msg, wp, lp);
    }

    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp) {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        switch (msg) {
            case WM_ERASEBKGND: return 1;
            case WM_GETDLGCODE: return DLGC_WANTALLKEYS | DLGC_WANTCHARS | DLGC_WANTARROWS | DLGC_WANTTAB;
            case WM_SIZE: events->onResize(LOWORD(lp), HIWORD(lp)); wake(); return 0;
            case WM_PAINT: {
                PAINTSTRUCT ps;
                HDC dc = BeginPaint(hwnd, &ps);
                blit(dc);  // what was uncovered; service() then draws what changed
                EndPaint(hwnd, &ps);
                service();
                return 0;
            }
            case WM_TIMER: service(); return 0;
            case WM_SETFOCUS:
            case WM_KILLFOCUS: events->onExpose(); wake(); return 0;
            case WM_LBUTTONDOWN:
            case WM_LBUTTONDBLCLK:
            case WM_MBUTTONDOWN:
            case WM_RBUTTONDOWN: {
                MouseButton b = msg == WM_RBUTTONDOWN ? MouseButton::Right : msg == WM_MBUTTONDOWN ? MouseButton::Middle : MouseButton::Left;
                SetFocus(hwnd);
                SetCapture(hwnd);
                events->onMouseDown(b, x, y, currentMods(), b == MouseButton::Left ? clicks(x, y) : 1);
                wake();
                return 0;
            }
            case WM_LBUTTONUP:
            case WM_MBUTTONUP:
            case WM_RBUTTONUP:
                if (!(wp & (MK_LBUTTON | MK_MBUTTON | MK_RBUTTON))) ReleaseCapture();
                events->onMouseUp(msg == WM_RBUTTONUP ? MouseButton::Right : msg == WM_MBUTTONUP ? MouseButton::Middle : MouseButton::Left, x, y, currentMods());
                wake();
                return 0;
            case WM_MOUSEMOVE: {
                if (!tracking_) {
                    TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, hwnd, 0};
                    tracking_ = TrackMouseEvent(&t) != 0;
                }
                events->onMouseMove(x, y, currentMods(), (wp & (MK_LBUTTON | MK_MBUTTON | MK_RBUTTON)) != 0);
                wake();
                return 0;
            }
            case WM_MOUSELEAVE: tracking_ = false; events->onMouseLeave(); wake(); return 0;
            case WM_MOUSEWHEEL: {
                POINT p = {x, y};
                ScreenToClient(hwnd, &p);
                wheel_ += GET_WHEEL_DELTA_WPARAM(wp);  // touchpads send small steps
                int steps = wheel_ / WHEEL_DELTA;
                wheel_ -= steps * WHEEL_DELTA;
                if (steps) events->onWheel(steps, p.x, p.y, currentMods());
                wake();
                return 0;
            }
            case WM_SETCURSOR:
                if (LOWORD(lp) != HTCLIENT) break;
                applyCursor();
                return TRUE;
            case WM_KEYDOWN:
                if (int k = mapKey(wp)) events->onKey(k, currentMods());
                wake();
                return 0;
            case WM_CHAR: {
                wchar_t c = static_cast<wchar_t>(wp);
                if (c >= 0xD800 && c < 0xDC00) { highSurrogate_ = c; return 0; }
                std::wstring s;
                if (c >= 0xDC00 && c < 0xE000) s += highSurrogate_;
                s += c;
                if (c >= 0x20 && c != 0x7F) events->onText(narrow(s));  // the others have arrived as keys
                wake();
                return 0;
            }
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    std::vector<uint32_t> frame_;
    int width_ = 0, height_ = 0;
    Cursor cursor_ = Cursor::Arrow;
    bool busy_ = false, tracking_ = false;
    int wheel_ = 0, clicks_ = 0, lastX_ = 0, lastY_ = 0;
    DWORD lastClick_ = 0;
    wchar_t highSurrogate_ = 0;
};

// ------------------------------------------------------------------ platform
class EmbeddedPlatform : public Win32Platform {
public:
    explicit EmbeddedPlatform(HWND parent) : parent_(parent) {}
    PlatformWindow* createWindow(WindowEvents* e, const std::string&, int w, int h, PlatformWindow*) override {
        return window_ = new EmbeddedWindow(parent_, e, w, h);
    }
    void destroyWindow(PlatformWindow* w) override {
        if (w == window_) window_ = nullptr;
        delete w;
    }
    bool pump(int) override { return true; }  // the host's message loop does this
    void wake() override { if (window_) window_->wake(); }
    HWND child() const override { return window_ ? window_->hwnd : nullptr; }
    TextRasterizer& text() override { return text_; }

    std::string clipboardText() override {
        std::string out;
        if (!OpenClipboard(parent_)) return out;
        if (HANDLE h = GetClipboardData(CF_UNICODETEXT))
            if (auto* s = static_cast<const wchar_t*>(GlobalLock(h))) {
                out = narrow(s);
                GlobalUnlock(h);
            }
        CloseClipboard();
        return out;
    }
    void setClipboardText(const std::string& utf8) override {
        std::string text;  // Windows programs expect CR LF
        text.reserve(utf8.size());
        for (size_t i = 0; i < utf8.size(); ++i) {
            if (utf8[i] == '\n' && (i == 0 || utf8[i - 1] != '\r')) text += '\r';
            text += utf8[i];
        }
        std::wstring wide = widen(text);
        size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (!h) return;
        std::memcpy(GlobalLock(h), wide.c_str(), bytes);
        GlobalUnlock(h);
        if (!OpenClipboard(parent_)) { GlobalFree(h); return; }
        EmptyClipboard();
        if (!SetClipboardData(CF_UNICODETEXT, h)) GlobalFree(h);
        CloseClipboard();
    }

private:
    HWND parent_;
    EmbeddedWindow* window_ = nullptr;
    GdiText text_;
};

}  // namespace

Win32Platform& Win32Platform::install(HWND parent) {
    auto* p = new EmbeddedPlatform(parent);
    Platform::install(std::unique_ptr<Platform>(p));
    clearGlyphCache();
    return *p;
}

}  // namespace ui
}  // namespace haba
