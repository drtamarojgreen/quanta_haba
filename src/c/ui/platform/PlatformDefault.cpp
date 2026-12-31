// PlatformDefault.cpp - picks the backend compiled into this build.
#include "NullPlatform.h"
#include <cstdlib>

namespace haba {
namespace ui {

#if defined(HABA_UI_X11)
std::unique_ptr<Platform> createX11Platform();
#elif defined(HABA_UI_COCOA)
std::unique_ptr<Platform> createCocoaPlatform();
#endif

std::unique_ptr<Platform> Platform::createDefault() {
    // HABA_UI_HEADLESS=1 runs without a display (smoke tests, CI).
    const char* headless = std::getenv("HABA_UI_HEADLESS");
    if (headless && *headless && *headless != '0') return std::unique_ptr<Platform>(new NullPlatform());
#if defined(HABA_UI_X11)
    return createX11Platform();
#elif defined(HABA_UI_COCOA)
    return createCocoaPlatform();
#else
    return std::unique_ptr<Platform>(new NullPlatform());
#endif
}

}  // namespace ui
}  // namespace haba
