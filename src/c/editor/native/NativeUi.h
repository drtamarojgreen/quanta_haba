// NativeUi.h - helpers and standard dialogs of the native (X11 / Cocoa) Haba editor, built on
// the portable toolkit in src/c/ui: translated strings, number fields, message boxes, text
// prompts, a colour picker and file / folder browsers (no third-party GUI library).
#pragma once
#include "I18n.h"
#include "Widgets.h"
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace haba {
namespace ui {

inline std::string T(const char* english) { return tr(english); }
inline std::string T(const std::string& english) { return tr(english); }

inline void move(Widget* w, int x, int y, int cw, int ch) { w->setGeometry(x, y, cw, ch); }
int textWidth(const std::string& utf8, bool bold = false);

std::string fmtFloat(float v, int decimals = 3);  // trailing zeros trimmed
std::optional<float> parseFloat(const std::string& s);

Color toColor(float r, float g, float b);
void fromColor(Color c, float rgb[3]);

// Single-line field that applies on Enter or when focus leaves it.
LineEdit* enterEdit(Widget* parent, std::function<void()> apply);

// A modal (or modeless) dialog window over `owner`: Escape closes it.
class Dialog : public Window {
public:
    Dialog(Window* owner, const std::string& title, int w, int h);
    Widget* body() { return root(); }
    // Enter anywhere (except in multi-line text) triggers `fn` (the default button).
    void setDefault(std::function<void()> fn);
    std::function<void()> onEscape;  // default: close()
};

enum class Buttons { Ok, YesNo, YesNoCancel };
enum class Icon { Info, Warning, Error, Question };
enum class Answer { Ok, Yes, No, Cancel };

Answer message(Window* owner, const std::string& englishTitle, const std::string& body, Buttons b = Buttons::Ok,
               Icon icon = Icon::Info);
std::optional<std::string> promptText(Window* owner, const std::string& englishTitle, const std::string& englishLabel,
                                      const std::string& initial);
bool chooseColor(Window* owner, float rgb[3]);

struct FileFilter {
    std::string englishLabel;
    std::string patterns;  // "*.haba;*.habab"
};
std::optional<std::string> openFile(Window* owner, const std::vector<FileFilter>& filters);
std::optional<std::string> saveFile(Window* owner, const std::vector<FileFilter>& filters, const std::string& defExt,
                                    const std::string& englishTitle = "");
std::optional<std::string> browseFolder(Window* owner, const std::string& initial);

// Viewport overlays shared by the 3D and 2D editors.
void drawLocationReadout(Painter& p, int viewWidth, const std::string& text);  // top-right corner
void drawSelectionBox(Painter& p, const int r[4]);                              // rubber band

// Modeless windows (image viewer) stay alive until closed; freed at exit.
void keepModeless(Window* w);
void destroyModelessWindows();

}  // namespace ui
}  // namespace haba
