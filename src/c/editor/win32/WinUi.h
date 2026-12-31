// WinUi.h - Win32 UI toolkit for the Haba C++ editor: theming (owner-drawn buttons and
// menus, WM_CTLCOLOR*), translated strings, control factories and modal dialogs.
#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <winsock2.h>
#include <windows.h>
#include <commctrl.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace haba {
namespace ui {

// ---- strings
std::wstring W(const std::string& utf8);
std::string U(const std::wstring& wide);
std::wstring T(const char* english);  // translated, wide
std::wstring T(const std::string& english);

// ---- theme roles (match src/p/themes.py)
enum Role : int {
    RoleDefault = 0, RoleAccent, RoleKey, RoleHeading, RoleSecondary, RoleMuted, RoleStatus,
    RolePaper, RoleCanvas, RoleSkip, RoleToggle, RoleSwatch, RoleInput,
};
void setRole(HWND w, Role r);
Role role(HWND w);

struct ThemeResources {
    COLORREF c(const char* role) const;  // COLORREF for a palette role
    HBRUSH brush(const char* role);      // cached
    HFONT font = nullptr, bold = nullptr, small = nullptr, mono = nullptr, title = nullptr;
    HFONT cjk = nullptr;       // always able to show native language names (Settings)
    HFONT fallback = nullptr;  // symbols / scripts missing from the UI font
    void rebuild(const std::string& language);  // after theme or language changes
    ~ThemeResources();
private:
    std::vector<std::pair<std::string, HBRUSH>> brushes_;
};
ThemeResources& theme();

// Recolours a window tree (call after a theme change).
void refreshTheme(HWND top);
// Central handler for WM_CTLCOLOR*, WM_DRAWITEM, WM_MEASUREITEM. Call first in every WndProc.
bool handleThemeMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT& result);
// Fills the window background with the theme's bg (for container windows).
void paintBackground(HWND hwnd, HDC dc);

// ---- controls (all get the UI font)
HWND label(HWND parent, const std::wstring& text, Role r = RoleDefault, DWORD extra = 0);
HWND button(HWND parent, int id, const std::wstring& text, Role r = RoleDefault);
HWND toggle(HWND parent, int id, const std::wstring& text);  // owner-drawn push-like toggle
HWND swatch(HWND parent, int id, COLORREF color, const std::wstring& text = L"");
HWND checkbox(HWND parent, int id, const std::wstring& text);
HWND edit(HWND parent, int id, DWORD extra = 0);
HWND listbox(HWND parent, int id, DWORD extra = 0);  // extra: e.g. LBS_EXTENDEDSEL
HWND combo(HWND parent, int id, const std::vector<std::wstring>& items);
HWND trackbar(HWND parent, int id, int lo, int hi);
HWND groupbox(HWND parent, const std::wstring& text);
HWND richedit(HWND parent, int id, bool readOnly, Role r = RoleInput);

void setChecked(HWND w, bool on);      // toggles & checkboxes
bool isChecked(HWND w);
void setSwatch(HWND w, COLORREF c);
std::wstring text(HWND w);
void setText(HWND w, const std::wstring& t);
void move(HWND w, int x, int y, int cx, int cy);
void setFloat(HWND edit, float v, int decimals = 3);
std::optional<float> getFloat(HWND edit);

// ---- owner-drawn themed menus
class MenuBuilder {
public:
    struct Item {
        std::wstring text, accel;
        bool topLevel = false, separator = false, radio = false;
    };
    HMENU bar();
    HMENU popup();
    void item(HMENU m, UINT id, const std::string& english, const std::wstring& accel = L"", bool checked = false);
    void radio(HMENU m, UINT id, const std::string& english, bool checked);
    void raw(HMENU m, UINT id, const std::wstring& text, bool checked = false);  // untranslated (profile names)
    void separator(HMENU m);
    void cascade(HMENU parent, HMENU sub, const std::string& english, bool topLevel);
    void applyBackground(HMENU bar);
    void clear();  // frees item data (call after destroying the menus)
private:
    Item* add(Item it);
    std::vector<std::unique_ptr<Item>> items_;
};

// ---- dialogs
// Runs a modal loop until `dlg` is destroyed; the owner is disabled meanwhile.
void runModal(HWND dlg, HWND owner);
// Creates a themed top-level popup window whose messages go to `proc` (return true if handled).
using DialogProc = std::function<bool(HWND, UINT, WPARAM, LPARAM, LRESULT&)>;
HWND createDialogWindow(HWND owner, const std::wstring& title, int w, int h, DialogProc proc, bool resizable = false);
void centerOver(HWND w, HWND owner);

int message(HWND owner, const std::string& englishTitle, const std::wstring& body, UINT flags);
std::optional<std::string> promptText(HWND owner, const std::string& englishTitle, const std::string& englishLabel,
                                      const std::string& initial);
bool chooseColor(HWND owner, float rgb[3]);
struct FileFilter { std::string englishLabel; std::wstring pattern; };
std::optional<std::string> openFile(HWND owner, const std::vector<FileFilter>& filters);
std::optional<std::string> saveFile(HWND owner, const std::vector<FileFilter>& filters, const std::wstring& defExt,
                                    const std::string& englishTitle = "");
std::optional<std::string> browseFolder(HWND owner, const std::string& initialUtf8);

// Draws one line of text with per-run font fallback (GDI does not substitute missing glyphs).
void drawText(HDC dc, const std::wstring& text, RECT rc, UINT align /*DT_LEFT|DT_CENTER|DT_RIGHT*/);
int textWidth(HWND w);  // pixel width of a control's text in its font

// ---- pixels
void blitRgba(HDC dc, const uint8_t* rgba, int w, int h, int dstX = 0, int dstY = 0, int dstW = -1, int dstH = -1);
COLORREF toColorRef(float r, float g, float b);
void fromColorRef(COLORREF c, float rgb[3]);

}  // namespace ui
}  // namespace haba
