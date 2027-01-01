// Win32Embedded.h - runs the portable toolkit inside a window of the Win32 editor. It has one toolkit
// window, a child window, and lives on the messages of the host's event loop instead of its own.
#pragma once
#include "../Platform.h"

struct HWND__;

namespace haba {
namespace ui {

class Win32Platform : public Platform {
public:
    // The toolkit window is created as a child of `parent`.
    static Win32Platform& install(HWND__* parent);
    // After calling into the toolkit from outside: runs what has been posted, and repaints soon.
    virtual void wake() = 0;
    virtual HWND__* child() const = 0;
};

}  // namespace ui
}  // namespace haba
