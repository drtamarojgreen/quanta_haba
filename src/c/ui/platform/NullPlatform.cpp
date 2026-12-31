#include "NullPlatform.h"
#include <algorithm>
#include <chrono>
#include <thread>

namespace haba {
namespace ui {

FontMetrics NullText::metrics(const FontSpec& f) {
    FontMetrics m;
    m.ascent = f.size * 3 / 4 + 1;
    m.descent = f.size / 4 + 1;
    m.lineHeight = m.ascent + m.descent + 2;
    return m;
}

Glyph NullText::glyph(const FontSpec& f, uint32_t cp) {
    Glyph g;
    bool wide = cp >= 0x2E80;  // CJK and other wide scripts
    g.advance = wide ? f.size : (f.mono ? f.size * 6 / 10 : f.size / 2 + (f.bold ? 1 : 0));
    if (cp == ' ' || cp == '\t') return g;
    g.width = std::max(1, g.advance - 2);
    g.height = f.size * 3 / 4;
    g.left = 1;
    g.top = g.height;
    g.alpha.assign(static_cast<size_t>(g.width) * g.height, 255);
    return g;
}

PlatformWindow* NullPlatform::createWindow(WindowEvents* e, const std::string& title, int w, int h, PlatformWindow*) {
    auto* win = new NullWindow(e, title, w, h);
    windows.push_back(win);
    return win;
}

void NullPlatform::destroyWindow(PlatformWindow* w) {
    windows.erase(std::remove(windows.begin(), windows.end(), w), windows.end());
    delete w;
}

bool NullPlatform::pump(int timeoutMs) {
    if (!script.empty()) {
        auto f = std::move(script.front());
        script.pop_front();
        f();
        return true;
    }
    if (quitWhenIdle) return false;
    // Nothing scripted: behave like an idle event loop instead of spinning.
    if (timeoutMs != 0) std::this_thread::sleep_for(std::chrono::milliseconds(timeoutMs < 0 ? 50 : std::min(timeoutMs, 50)));
    return true;
}

}  // namespace ui
}  // namespace haba
