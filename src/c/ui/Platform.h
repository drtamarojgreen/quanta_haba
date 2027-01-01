// Platform.h - the only interface a native backend must implement (X11, Cocoa, or the
// headless test backend). Everything else in the UI toolkit is portable C++ that draws
// into a software framebuffer.
#pragma once
#include "Session.h"  // haba::Mods, haba::MouseButton
#include <cstdint>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace haba {
namespace ui {

// Special keys; printable keys use their upper-case ASCII code ('A', '1', '[', ',', ...).
enum Key : int {
    KeyNone = 0,
    KeyLeft = 0x10000, KeyRight, KeyUp, KeyDown, KeyHome, KeyEnd, KeyPageUp, KeyPageDown,
    KeyBackspace, KeyDelete, KeyReturn, KeyEscape, KeyTab, KeyF1, KeyF2, KeyF3, KeyF4, KeyF5,
    KeyF6, KeyF7, KeyF8, KeyF9, KeyF10, KeyF11, KeyF12, KeyInsert,
};

enum class Cursor { Arrow, IBeam, Cross, SizeWE, Hand };

struct FontSpec {
    int size = 13;  // pixels
    bool bold = false;
    bool mono = false;
    bool italic = false;
    uint16_t family = 0;  // fontFamily("DejaVu Serif"); 0: the font of the interface
    bool operator<(const FontSpec& o) const {
        return std::tie(size, bold, mono, italic, family) < std::tie(o.size, o.bold, o.mono, o.italic, o.family);
    }
};
// Numbers for font names, so that a FontSpec stays small.
uint16_t fontFamily(const std::string& name);
const std::string& fontFamilyName(uint16_t family);

struct Glyph {
    int width = 0, height = 0;  // bitmap size
    int left = 0, top = 0;      // bearing: bitmap origin relative to pen (top = pixels above baseline)
    int advance = 0;
    std::vector<uint8_t> alpha; // width*height coverage
};

struct FontMetrics {
    int ascent = 10, descent = 3, lineHeight = 16;
};

// Rasterizes text for the toolkit (with font fallback for missing glyphs, e.g. CJK).
class TextRasterizer {
public:
    virtual ~TextRasterizer() = default;
    virtual FontMetrics metrics(const FontSpec& f) = 0;
    virtual Glyph glyph(const FontSpec& f, uint32_t codepoint) = 0;
    virtual std::vector<std::string> families() { return {}; }  // installed fonts, sorted
};

class WindowEvents {
public:
    virtual ~WindowEvents() = default;
    virtual void onResize(int w, int h) = 0;
    virtual void onExpose() = 0;
    virtual void onMouseDown(MouseButton b, int x, int y, Mods m, int clicks) = 0;
    virtual void onMouseMove(int x, int y, Mods m, bool anyButtonDown) = 0;
    virtual void onMouseUp(MouseButton b, int x, int y, Mods m) = 0;
    virtual void onMouseLeave() = 0;
    virtual void onWheel(int steps, int x, int y, Mods m) = 0;  // >0 = away from the user
    virtual void onKey(int key, Mods m) = 0;  // m.ctrl = platform shortcut modifier (Cmd on macOS)
    virtual void onText(const std::string& utf8) = 0;
    virtual void onCloseRequest() = 0;
};

class PlatformWindow {
public:
    virtual ~PlatformWindow() = default;
    virtual void setTitle(const std::string& utf8) = 0;
    // Pixels are 0x00RRGGBB, row-major, top row first.
    virtual void present(const uint32_t* pixels, int w, int h) = 0;
    virtual void show() = 0;
    virtual void setCursor(Cursor c) = 0;
    virtual void setMinimumSize(int w, int h) = 0;
    virtual void raise() = 0;
};

class Platform {
public:
    virtual ~Platform() = default;
    static Platform& instance();  // the backend chosen by createDefault() or install()
    static void install(std::unique_ptr<Platform> p);
    static std::unique_ptr<Platform> createDefault();  // X11 / Cocoa for this build

    // owner != null: the window is a dialog placed over its owner.
    virtual PlatformWindow* createWindow(WindowEvents* events, const std::string& title, int w, int h,
                                         PlatformWindow* owner) = 0;
    virtual void destroyWindow(PlatformWindow* w) = 0;
    // Dispatches pending events, waiting at most timeoutMs (<0: forever). False when the app must quit.
    virtual bool pump(int timeoutMs) = 0;
    virtual std::string clipboardText() = 0;
    virtual void setClipboardText(const std::string& utf8) = 0;
    virtual TextRasterizer& text() = 0;
};

}  // namespace ui
}  // namespace haba
