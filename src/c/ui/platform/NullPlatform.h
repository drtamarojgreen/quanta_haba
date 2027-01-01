// NullPlatform.h - headless backend: windows are plain objects, text uses fixed-size boxes.
// Used by the unit tests and as the fallback when no display is available.
#pragma once
#include "../Platform.h"
#include <deque>
#include <functional>

namespace haba {
namespace ui {

class NullWindow : public PlatformWindow {
public:
    NullWindow(WindowEvents* e, const std::string& t, int w, int h) : events(e), title(t), width(w), height(h) {}
    void setTitle(const std::string& t) override { title = t; }
    void present(const uint32_t* px, int w, int h) override {
        frame.assign(px, px + static_cast<size_t>(w) * h);
        width = w;
        height = h;
        ++presents;
    }
    void show() override { shown = true; }
    void setCursor(Cursor c) override { cursor = c; }
    void setMinimumSize(int, int) override {}
    void raise() override {}
    uint32_t pixel(int x, int y) const { return frame[static_cast<size_t>(y) * width + x]; }

    WindowEvents* events;
    std::string title;
    int width, height;
    std::vector<uint32_t> frame;
    int presents = 0;
    bool shown = false;
    Cursor cursor = Cursor::Arrow;
};

class NullText : public TextRasterizer {
public:
    FontMetrics metrics(const FontSpec& f) override;
    Glyph glyph(const FontSpec& f, uint32_t cp) override;
    std::vector<std::string> families() override { return {"Test Sans", "Test Serif"}; }
};

class NullPlatform : public Platform {
public:
    PlatformWindow* createWindow(WindowEvents* e, const std::string& title, int w, int h, PlatformWindow*) override;
    void destroyWindow(PlatformWindow* w) override;
    bool pump(int timeoutMs) override;
    std::string clipboardText() override { return clipboard; }
    void setClipboardText(const std::string& t) override { clipboard = t; }
    TextRasterizer& text() override { return text_; }

    std::vector<NullWindow*> windows;       // open windows, creation order
    std::deque<std::function<void()>> script;  // each pump() runs one scripted action (tests)
    std::string clipboard;
    bool quitWhenIdle = false;              // pump() returns false when the script is empty

private:
    NullText text_;
};

}  // namespace ui
}  // namespace haba
