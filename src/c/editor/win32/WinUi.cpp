#include "WinUi.h"
#include "I18n.h"
#include "Themes.h"
#include "Unicode.h"
#include <commdlg.h>
#include <richedit.h>
#include <shlobj.h>
#include <algorithm>
#include <cwchar>

namespace haba {
namespace ui {

namespace {
const wchar_t* kRoleProp = L"HabaRole";
const wchar_t* kCheckedProp = L"HabaChecked";
const wchar_t* kSwatchProp = L"HabaSwatch";
const wchar_t* kDialogClass = L"HabaDialogWindow";

COLORREF rgb(uint32_t v) { return RGB((v >> 16) & 0xff, (v >> 8) & 0xff, v & 0xff); }

std::wstring className(HWND w) {
    wchar_t buf[64] = {0};
    GetClassNameW(w, buf, 64);
    return buf;
}

bool fontExists(const wchar_t* face) {
    HDC dc = GetDC(nullptr);
    LOGFONTW lf = {};
    lf.lfCharSet = DEFAULT_CHARSET;
    wcsncpy(lf.lfFaceName, face, LF_FACESIZE - 1);
    bool found = false;
    EnumFontFamiliesExW(dc, &lf, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM p) -> int {
        *reinterpret_cast<bool*>(p) = true;
        return 0;
    }, reinterpret_cast<LPARAM>(&found), 0);
    ReleaseDC(nullptr, dc);
    return found;
}

const wchar_t* pickFace(std::initializer_list<const wchar_t*> faces) {
    for (const wchar_t* f : faces) if (fontExists(f)) return f;
    return *faces.begin();
}

HFONT makeFont(const wchar_t* face, int points, int weight, bool fixedPitch = false) {
    HDC dc = GetDC(nullptr);
    int h = -MulDiv(points, GetDeviceCaps(dc, LOGPIXELSY), 72);
    ReleaseDC(nullptr, dc);
    return CreateFontW(h, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, fixedPitch ? FIXED_PITCH | FF_MODERN : DEFAULT_PITCH | FF_SWISS, face);
}
}  // namespace

// ------------------------------------------------------------------ strings
std::wstring W(const std::string& s) { return widen(s); }
std::string U(const std::wstring& w) { return narrow(w); }
std::wstring T(const char* english) { return widen(tr(english)); }
std::wstring T(const std::string& english) { return widen(tr(english)); }

// ------------------------------------------------------------------ theme resources
COLORREF ThemeResources::c(const char* role) const { return rgb(haba::color(role)); }

HBRUSH ThemeResources::brush(const char* role) {
    for (auto& b : brushes_) if (b.first == role) return b.second;
    HBRUSH h = CreateSolidBrush(c(role));
    brushes_.emplace_back(role, h);
    return h;
}

void ThemeResources::rebuild(const std::string& language) {
    for (auto& b : brushes_) DeleteObject(b.second);
    brushes_.clear();
    for (HFONT* f : {&font, &bold, &small, &mono, &title, &cjk, &fallback}) {
        if (*f) DeleteObject(*f);
        *f = nullptr;
    }
    // Japanese needs a font with CJK glyphs; otherwise use the standard UI face.
    const wchar_t* face = language == "ja"
        ? pickFace({L"Yu Gothic UI", L"Meiryo UI", L"MS UI Gothic", L"BIZ UDGothic", L"Noto Sans CJK JP", L"Noto Sans JP", L"Murecho"})
        : pickFace({L"Segoe UI", L"DejaVu Sans", L"Tahoma", L"Arial"});  // DejaVu has the UI symbols (Wine)
    font = makeFont(face, 9, FW_NORMAL);
    bold = makeFont(face, 9, FW_BOLD);
    small = makeFont(face, 7, FW_NORMAL);
    title = makeFont(face, 11, FW_BOLD);
    mono = makeFont(pickFace({L"Consolas", L"DejaVu Sans Mono", L"Courier New"}), 10, FW_NORMAL, true);
    cjk = makeFont(pickFace({L"Yu Gothic UI", L"Meiryo UI", L"MS UI Gothic", L"BIZ UDGothic", L"Noto Sans CJK JP", L"Murecho"}), 9, FW_NORMAL);
    fallback = makeFont(language == "ja" ? pickFace({L"Segoe UI Symbol", L"DejaVu Sans", L"Arial Unicode MS"})
                                         : pickFace({L"Yu Gothic UI", L"Meiryo UI", L"MS UI Gothic", L"BIZ UDGothic", L"Noto Sans CJK JP"}),
                        9, FW_NORMAL);
}

ThemeResources::~ThemeResources() {
    for (auto& b : brushes_) DeleteObject(b.second);
    for (HFONT f : {font, bold, small, mono, title, cjk, fallback}) if (f) DeleteObject(f);
}

ThemeResources& theme() {
    static ThemeResources t;
    return t;
}

void setRole(HWND w, Role r) { SetPropW(w, kRoleProp, reinterpret_cast<HANDLE>(static_cast<intptr_t>(r))); }
Role role(HWND w) { return static_cast<Role>(reinterpret_cast<intptr_t>(GetPropW(w, kRoleProp))); }

void paintBackground(HWND hwnd, HDC dc) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    FillRect(dc, &rc, theme().brush("bg"));
}

static void applyRichEditColors(HWND w) {
    Role r = role(w);
    const char* bg = r == RolePaper ? "paper_bg" : "input_bg";
    const char* fg = r == RolePaper ? "paper_fg" : "input_fg";
    SendMessageW(w, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(theme().c(bg)));
    if (r == RolePaper) return;  // the preview keeps its per-line document colours
    CHARFORMAT2W cf = {};
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_COLOR;
    cf.crTextColor = theme().c(fg);
    SendMessageW(w, EM_SETCHARFORMAT, SCF_ALL, reinterpret_cast<LPARAM>(&cf));
    SendMessageW(w, EM_SETCHARFORMAT, SCF_DEFAULT, reinterpret_cast<LPARAM>(&cf));
}

void refreshTheme(HWND top) {
    EnumChildWindows(top, [](HWND w, LPARAM) -> BOOL {
        std::wstring cls = className(w);
        if (cls.rfind(L"RICHEDIT", 0) == 0 || cls.rfind(L"RichEdit", 0) == 0) applyRichEditColors(w);
        return TRUE;
    }, 0);
    RedrawWindow(top, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME);
    if (GetMenu(top)) DrawMenuBar(top);
}

// ------------------------------------------------------------------ text with fallback
void drawText(HDC dc, const std::wstring& text, RECT rc, UINT align) {
    HFONT primary = reinterpret_cast<HFONT>(GetCurrentObject(dc, OBJ_FONT));
    HFONT alt = theme().fallback;
    // Split into runs by whether the primary font has the glyphs.
    std::vector<WORD> idx(text.size() + 1);
    GetGlyphIndicesW(dc, text.c_str(), static_cast<int>(text.size()), idx.data(), GGI_MARK_NONEXISTING_GLYPHS);
    struct Run { std::wstring s; bool alt; int w; };
    std::vector<Run> runs;
    for (size_t i = 0; i < text.size(); ++i) {
        bool missing = idx[i] == 0xFFFF && text[i] > 0x20;
        if (runs.empty() || runs.back().alt != missing) runs.push_back({L"", missing, 0});
        runs.back().s += text[i];
    }
    int total = 0, height = 0;
    for (auto& r : runs) {
        SelectObject(dc, r.alt ? alt : primary);
        SIZE sz;
        GetTextExtentPoint32W(dc, r.s.c_str(), static_cast<int>(r.s.size()), &sz);
        r.w = sz.cx;
        total += sz.cx;
        height = std::max<int>(height, sz.cy);
    }
    int x = rc.left;
    if (align & DT_CENTER) x = rc.left + (rc.right - rc.left - total) / 2;
    else if (align & DT_RIGHT) x = rc.right - total;
    int y = rc.top + (rc.bottom - rc.top - height) / 2;
    for (auto& r : runs) {
        SelectObject(dc, r.alt ? alt : primary);
        RECT clip = {x, rc.top, x + r.w, rc.bottom};
        ExtTextOutW(dc, x, y, 0, &clip, r.s.c_str(), static_cast<UINT>(r.s.size()), nullptr);
        x += r.w;
    }
    SelectObject(dc, primary);
}

int textWidth(HWND w) {
    HDC dc = GetDC(w);
    HGDIOBJ old = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(w, WM_GETFONT, 0, 0)));
    std::wstring t = text(w);
    SIZE sz = {0, 0};
    GetTextExtentPoint32W(dc, t.c_str(), static_cast<int>(t.size()), &sz);
    SelectObject(dc, old);
    ReleaseDC(w, dc);
    return sz.cx;
}

// ------------------------------------------------------------------ owner drawing
static void drawButton(const DRAWITEMSTRUCT* d) {
    ThemeResources& t = theme();
    HWND w = d->hwndItem;
    Role r = role(w);
    bool pressed = (d->itemState & ODS_SELECTED) != 0;
    bool disabled = (d->itemState & ODS_DISABLED) != 0;
    RECT rc = d->rcItem;
    HDC dc = d->hDC;
    FillRect(dc, &rc, t.brush("bg"));
    if (r == RoleSwatch) {
        COLORREF sc = static_cast<COLORREF>(reinterpret_cast<uintptr_t>(GetPropW(w, kSwatchProp)));
        HBRUSH b = CreateSolidBrush(sc);
        RECT in = rc;
        InflateRect(&in, -2, -2);
        FillRect(dc, &in, b);
        DeleteObject(b);
        FrameRect(dc, &in, t.brush("border"));
        wchar_t txt[64] = {0};
        GetWindowTextW(w, txt, 64);
        if (*txt) {
            SetBkMode(dc, TRANSPARENT);
            int lum = (GetRValue(sc) * 299 + GetGValue(sc) * 587 + GetBValue(sc) * 114) / 1000;
            SetTextColor(dc, lum > 128 ? RGB(0, 0, 0) : RGB(255, 255, 255));
            SelectObject(dc, t.font);
            drawText(dc, txt, in, DT_CENTER);
        }
        return;
    }
    const char* bg = "button_bg";
    const char* fg = "button_fg";
    if (r == RoleAccent) { bg = "accent_bg"; fg = "accent_fg"; }
    else if (r == RoleKey) { bg = "key_bg"; fg = "key_fg"; }
    else if (r == RoleToggle && GetPropW(w, kCheckedProp)) { bg = "toggle_on"; }
    else if (pressed) { bg = "button_active"; }
    RECT face = rc;
    InflateRect(&face, -1, -1);
    FillRect(dc, &face, t.brush(bg));
    FrameRect(dc, &face, t.brush("border"));
    if (pressed) OffsetRect(&face, 1, 1);
    wchar_t txt[256] = {0};
    GetWindowTextW(w, txt, 256);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, disabled ? t.c("muted") : t.c(fg));
    // Bold only for plain text: symbol glyphs (play, key diamond) are often missing from bold faces.
    bool symbolic = false;
    for (const wchar_t* c = txt; *c; ++c) if (*c >= 0x2190) { symbolic = true; break; }
    SelectObject(dc, ((r == RoleAccent || r == RoleKey) && !symbolic) ? t.bold : t.font);
    drawText(dc, txt, face, DT_CENTER);
    if (d->itemState & ODS_FOCUS) {
        RECT f = face;
        InflateRect(&f, -3, -3);
        DrawFocusRect(dc, &f);
    }
}

static void measureMenu(MEASUREITEMSTRUCT* m) {
    auto* it = reinterpret_cast<MenuBuilder::Item*>(m->itemData);
    if (!it) return;
    if (it->separator) { m->itemWidth = 10; m->itemHeight = 7; return; }
    HDC dc = GetDC(nullptr);
    HGDIOBJ old = SelectObject(dc, theme().font);
    SIZE a = {0, 0}, b = {0, 0};
    GetTextExtentPoint32W(dc, it->text.c_str(), static_cast<int>(it->text.size()), &a);
    if (!it->accel.empty()) GetTextExtentPoint32W(dc, it->accel.c_str(), static_cast<int>(it->accel.size()), &b);
    SelectObject(dc, old);
    ReleaseDC(nullptr, dc);
    m->itemWidth = it->topLevel ? a.cx + 4 : a.cx + b.cx + 56;
    m->itemHeight = std::max<LONG>(a.cy + 8, 22);
}

static void drawMenu(const DRAWITEMSTRUCT* d) {
    auto* it = reinterpret_cast<MenuBuilder::Item*>(d->itemData);
    if (!it) return;
    ThemeResources& t = theme();
    HDC dc = d->hDC;
    RECT rc = d->rcItem;
    bool sel = (d->itemState & (ODS_SELECTED | ODS_HOTLIGHT)) != 0;
    bool disabled = (d->itemState & (ODS_DISABLED | ODS_GRAYED)) != 0;
    FillRect(dc, &rc, t.brush(sel && !it->separator ? "menu_active_bg" : "menu_bg"));
    if (it->separator) {
        RECT line = {rc.left + 6, (rc.top + rc.bottom) / 2, rc.right - 6, (rc.top + rc.bottom) / 2 + 1};
        FillRect(dc, &line, t.brush("border"));
        return;
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, disabled ? t.c("muted") : t.c(sel ? "menu_active_fg" : "menu_fg"));
    SelectObject(dc, t.font);
    if (it->topLevel) {
        drawText(dc, it->text, rc, DT_CENTER);
        return;
    }
    RECT tx = rc;
    tx.left += 24;
    if (d->itemState & ODS_CHECKED) {
        RECT mark = rc;
        mark.right = mark.left + 22;
        DrawTextW(dc, it->radio ? L"●" : L"✓", -1, &mark, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    drawText(dc, it->text, tx, DT_LEFT);
    if (!it->accel.empty()) {
        RECT ax = rc;
        ax.right -= 10;
        DrawTextW(dc, it->accel.c_str(), -1, &ax, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }
}

bool handleThemeMessage(HWND, UINT msg, WPARAM wp, LPARAM lp, LRESULT& result) {
    ThemeResources& t = theme();
    switch (msg) {
        case WM_CTLCOLORSTATIC: {
            HDC dc = reinterpret_cast<HDC>(wp);
            HWND c = reinterpret_cast<HWND>(lp);
            Role r = role(c);
            std::wstring cls = className(c);
            if (cls == L"Edit" || r == RoleInput) {  // read-only edits
                SetTextColor(dc, t.c("input_fg"));
                SetBkColor(dc, t.c("input_bg"));
                result = reinterpret_cast<LRESULT>(t.brush("input_bg"));
                return true;
            }
            const char* bg = r == RoleStatus ? "status_bg" : "bg";
            const char* fg = r == RoleStatus ? "status_fg" : r == RoleHeading ? "heading"
                           : r == RoleSecondary ? "secondary" : r == RoleMuted ? "muted" : "fg";
            if (cls == L"Button" && (GetWindowLongW(c, GWL_STYLE) & 0x0F) == BS_GROUPBOX) fg = "heading";
            SetTextColor(dc, t.c(fg));
            SetBkColor(dc, t.c(bg));
            SetBkMode(dc, OPAQUE);
            result = reinterpret_cast<LRESULT>(t.brush(bg));
            return true;
        }
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            HDC dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, t.c("input_fg"));
            SetBkColor(dc, t.c("input_bg"));
            result = reinterpret_cast<LRESULT>(t.brush("input_bg"));
            return true;
        }
        case WM_CTLCOLORBTN: {
            result = reinterpret_cast<LRESULT>(t.brush("bg"));
            return true;
        }
        case WM_DRAWITEM: {
            auto* d = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
            if (d->CtlType == ODT_MENU) { drawMenu(d); result = TRUE; return true; }
            if (d->CtlType == ODT_BUTTON) { drawButton(d); result = TRUE; return true; }
            return false;
        }
        case WM_MEASUREITEM: {
            auto* m = reinterpret_cast<MEASUREITEMSTRUCT*>(lp);
            if (m->CtlType == ODT_MENU) { measureMenu(m); result = TRUE; return true; }
            return false;
        }
    }
    return false;
}

// ------------------------------------------------------------------ controls
static HWND make(HWND parent, const wchar_t* cls, const std::wstring& text, DWORD style, int id, DWORD ex = 0) {
    HWND w = CreateWindowExW(ex, cls, text.c_str(), WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, parent,
                             reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(w, WM_SETFONT, reinterpret_cast<WPARAM>(theme().font), TRUE);
    return w;
}

HWND label(HWND parent, const std::wstring& text, Role r, DWORD extra) {
    HWND w = make(parent, L"STATIC", text, SS_LEFT | SS_NOPREFIX | extra, 0);
    setRole(w, r);
    if (r == RoleHeading) SendMessageW(w, WM_SETFONT, reinterpret_cast<WPARAM>(theme().title), TRUE);
    if (r == RoleMuted) SendMessageW(w, WM_SETFONT, reinterpret_cast<WPARAM>(theme().small), TRUE);
    return w;
}

HWND button(HWND parent, int id, const std::wstring& text, Role r) {
    HWND w = make(parent, L"BUTTON", text, BS_OWNERDRAW | WS_TABSTOP, id);
    setRole(w, r);
    return w;
}

HWND toggle(HWND parent, int id, const std::wstring& text) { return button(parent, id, text, RoleToggle); }

HWND swatch(HWND parent, int id, COLORREF color, const std::wstring& text) {
    HWND w = button(parent, id, text, RoleSwatch);
    setSwatch(w, color);
    return w;
}

HWND checkbox(HWND parent, int id, const std::wstring& text) {
    return make(parent, L"BUTTON", text, BS_AUTOCHECKBOX | WS_TABSTOP, id);
}

HWND edit(HWND parent, int id, DWORD extra) {
    HWND w = make(parent, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP | extra, id, WS_EX_CLIENTEDGE);
    setRole(w, RoleInput);
    return w;
}

HWND listbox(HWND parent, int id, DWORD extra) {
    return make(parent, L"LISTBOX", L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_TABSTOP | extra, id, WS_EX_CLIENTEDGE);
}

HWND combo(HWND parent, int id, const std::vector<std::wstring>& items) {
    HWND w = make(parent, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, id);
    for (const auto& s : items) SendMessageW(w, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
    return w;
}

HWND trackbar(HWND parent, int id, int lo, int hi) {
    HWND w = make(parent, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, id);
    SendMessageW(w, TBM_SETRANGE, TRUE, MAKELPARAM(lo, hi));
    return w;
}

HWND groupbox(HWND parent, const std::wstring& text) {
    HWND w = make(parent, L"BUTTON", text, BS_GROUPBOX, 0);
    setRole(w, RoleHeading);
    return w;
}

// Insert and overwrite mode of the text boxes. RichEdit has an overwrite mode of its own, but does not show it:
// here the Insert key never reaches it, and the caret is a block over the character that typing replaces.
namespace {
bool overwriting = false;

// The character after the caret; nothing when text is selected or the line ends there.
std::wstring charAtCaret(HWND w, CHARRANGE& at) {
    SendMessageW(w, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&at));
    if (at.cpMin != at.cpMax) return L"";
    wchar_t buf[3] = {0};
    TEXTRANGEW range = {{at.cpMin, at.cpMin + 2}, buf};
    SendMessageW(w, EM_GETTEXTRANGE, 0, reinterpret_cast<LPARAM>(&range));
    if (buf[0] == 0 || buf[0] == L'\r' || buf[0] == L'\n') return L"";
    return std::wstring(buf, IS_HIGH_SURROGATE(buf[0]) && IS_LOW_SURROGATE(buf[1]) ? 2 : 1);
}

void shapeCaret(HWND w) {
    if (GetFocus() != w) return;
    CHARRANGE at;
    std::wstring c = charAtCaret(w, at);
    HDC dc = GetDC(w);
    HGDIOBJ old = SelectObject(dc, theme().mono);
    TEXTMETRICW tm;
    GetTextMetricsW(dc, &tm);
    SIZE size = {tm.tmAveCharWidth, tm.tmHeight};
    if (!c.empty() && c[0] != L'\t') GetTextExtentPoint32W(dc, c.c_str(), static_cast<int>(c.size()), &size);
    SelectObject(dc, old);
    ReleaseDC(w, dc);
    POINTL p = {};
    SendMessageW(w, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&p), at.cpMax);
    CreateCaret(w, nullptr, overwriting && at.cpMin == at.cpMax ? size.cx : 1, tm.tmHeight);
    SetCaretPos(p.x, p.y);
    ShowCaret(w);
}

LRESULT CALLBACK OverwriteProc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_KEYDOWN && wp == VK_INSERT && GetKeyState(VK_SHIFT) >= 0 && GetKeyState(VK_CONTROL) >= 0) {
        overwriting = !overwriting;
        shapeCaret(w);
        return 0;
    }
    if (msg == WM_CHAR && overwriting && wp >= 0x20 && wp != 0x7F) {  // typing replaces a selection: select it
        CHARRANGE at;
        std::wstring c = charAtCaret(w, at);
        at.cpMax += static_cast<LONG>(c.size());
        if (!c.empty()) SendMessageW(w, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&at));
    }
    LRESULT result = DefSubclassProc(w, msg, wp, lp);
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(w, OverwriteProc, 1);
    else if (overwriting && (msg == WM_KEYDOWN || msg == WM_CHAR || msg == WM_SETFOCUS || msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP ||
                             msg == WM_SIZE || msg == WM_VSCROLL || msg == WM_HSCROLL || msg == WM_MOUSEWHEEL))
        shapeCaret(w);
    return result;
}
}  // namespace

HWND richedit(HWND parent, int id, bool readOnly, Role r) {
    static bool loaded = LoadLibraryW(L"Msftedit.dll") != nullptr;
    (void)loaded;
    HWND w = make(parent, MSFTEDIT_CLASS, L"",
                  ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_HSCROLL | ES_AUTOHSCROLL | ES_NOHIDESEL |
                      (readOnly ? ES_READONLY : 0) | WS_TABSTOP, id, WS_EX_CLIENTEDGE);
    setRole(w, r);
    SendMessageW(w, EM_SETTEXTMODE, TM_PLAINTEXT | TM_MULTILEVELUNDO, 0);
    SendMessageW(w, EM_SETUNDOLIMIT, 200, 0);
    SendMessageW(w, EM_SETEVENTMASK, 0, ENM_CHANGE);
    SendMessageW(w, EM_EXLIMITTEXT, 0, 64 * 1024 * 1024);
    SendMessageW(w, WM_SETFONT, reinterpret_cast<WPARAM>(r == RolePaper ? theme().font : theme().mono), TRUE);
    applyRichEditColors(w);
    if (!readOnly) SetWindowSubclass(w, OverwriteProc, 1, 0);
    return w;
}

void setChecked(HWND w, bool on) {
    if (role(w) == RoleToggle) {
        if (on) SetPropW(w, kCheckedProp, reinterpret_cast<HANDLE>(1));
        else RemovePropW(w, kCheckedProp);
        InvalidateRect(w, nullptr, TRUE);
    } else {
        SendMessageW(w, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
    }
}

bool isChecked(HWND w) {
    if (role(w) == RoleToggle) return GetPropW(w, kCheckedProp) != nullptr;
    return SendMessageW(w, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

void setSwatch(HWND w, COLORREF c) {
    SetPropW(w, kSwatchProp, reinterpret_cast<HANDLE>(static_cast<uintptr_t>(c)));
    InvalidateRect(w, nullptr, TRUE);
}

std::wstring text(HWND w) {
    int n = GetWindowTextLengthW(w);
    std::wstring s(static_cast<size_t>(n) + 1, L'\0');
    GetWindowTextW(w, &s[0], n + 1);
    s.resize(static_cast<size_t>(n));
    return s;
}

void setText(HWND w, const std::wstring& t) {
    if (text(w) != t) SetWindowTextW(w, t.c_str());
}

void move(HWND w, int x, int y, int cx, int cy) { MoveWindow(w, x, y, std::max(0, cx), std::max(0, cy), TRUE); }

void setFloat(HWND e, float v, int decimals) {
    wchar_t buf[64];
    swprintf(buf, 64, L"%.*f", decimals, static_cast<double>(v));
    std::wstring s = buf;
    if (s.find(L'.') != std::wstring::npos) {
        while (!s.empty() && s.back() == L'0') s.pop_back();
        if (!s.empty() && s.back() == L'.') s.pop_back();
    }
    if (s == L"-0") s = L"0";
    setText(e, s);  // panels refresh only after apply / frame / selection changes
}

std::optional<float> getFloat(HWND e) {
    std::wstring s = text(e);
    wchar_t* end = nullptr;
    double v = wcstod(s.c_str(), &end);
    if (end == s.c_str()) return std::nullopt;
    return static_cast<float>(v);
}

// ------------------------------------------------------------------ menus
MenuBuilder::Item* MenuBuilder::add(Item it) {
    items_.push_back(std::make_unique<Item>(std::move(it)));
    return items_.back().get();
}

HMENU MenuBuilder::bar() { return CreateMenu(); }
HMENU MenuBuilder::popup() { return CreatePopupMenu(); }

void MenuBuilder::item(HMENU m, UINT id, const std::string& english, const std::wstring& accel, bool checked) {
    Item* it = add(Item{T(english), accel});
    AppendMenuW(m, MF_OWNERDRAW | (checked ? MF_CHECKED : 0), id, reinterpret_cast<LPCWSTR>(it));
}

void MenuBuilder::radio(HMENU m, UINT id, const std::string& english, bool checked) {
    Item i{T(english), L""};
    i.radio = true;
    Item* it = add(i);
    AppendMenuW(m, MF_OWNERDRAW | (checked ? MF_CHECKED : 0), id, reinterpret_cast<LPCWSTR>(it));
}

void MenuBuilder::raw(HMENU m, UINT id, const std::wstring& textW, bool checked) {
    Item i{textW, L""};
    i.radio = true;
    Item* it = add(i);
    AppendMenuW(m, MF_OWNERDRAW | (checked ? MF_CHECKED : 0), id, reinterpret_cast<LPCWSTR>(it));
}

void MenuBuilder::separator(HMENU m) {
    Item i;
    i.separator = true;
    Item* it = add(i);
    AppendMenuW(m, MF_OWNERDRAW | MF_DISABLED, 0, reinterpret_cast<LPCWSTR>(it));
}

void MenuBuilder::cascade(HMENU parent, HMENU sub, const std::string& english, bool topLevel) {
    Item i{T(english), L""};
    i.topLevel = topLevel;
    Item* it = add(i);
    AppendMenuW(parent, MF_POPUP | MF_OWNERDRAW, reinterpret_cast<UINT_PTR>(sub), reinterpret_cast<LPCWSTR>(it));
    MENUINFO mi = {};
    mi.cbSize = sizeof(mi);
    mi.fMask = MIM_BACKGROUND;
    mi.hbrBack = theme().brush("menu_bg");
    SetMenuInfo(sub, &mi);
}

void MenuBuilder::applyBackground(HMENU barMenu) {
    MENUINFO mi = {};
    mi.cbSize = sizeof(mi);
    mi.fMask = MIM_BACKGROUND | MIM_APPLYTOSUBMENUS;
    mi.hbrBack = theme().brush("menu_bg");
    SetMenuInfo(barMenu, &mi);
}

void MenuBuilder::clear() { items_.clear(); }

// ------------------------------------------------------------------ dialogs
namespace {
// The callback may destroy its own window (e.g. OK -> DestroyWindow -> apply settings), so it
// is only freed once the outermost invocation has returned.
struct DialogState {
    DialogProc fn;
    int depth = 0;
    bool dead = false;
};

LRESULT CALLBACK DialogWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* st = reinterpret_cast<DialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    LRESULT result = 0;
    if (st && !st->dead && msg != WM_NCDESTROY) {
        ++st->depth;
        bool handled = st->fn(hwnd, msg, wp, lp, result);
        --st->depth;
        if (st->dead && st->depth == 0) delete st;
        if (handled) return result;
        if (!IsWindow(hwnd)) return result;
    }
    if (handleThemeMessage(hwnd, msg, wp, lp, result)) return result;
    switch (msg) {
        case WM_ERASEBKGND: paintBackground(hwnd, reinterpret_cast<HDC>(wp)); return 1;
        case WM_CLOSE: DestroyWindow(hwnd); return 0;
        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            if (st) {
                if (st->depth > 0) st->dead = true;  // freed when the running callback returns
                else delete st;
            }
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
}  // namespace

HWND createDialogWindow(HWND owner, const std::wstring& title, int w, int h, DialogProc proc, bool resizable) {
    static bool registered = [] {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = DialogWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kDialogClass;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        return RegisterClassW(&wc) != 0;
    }();
    (void)registered;
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | (resizable ? WS_THICKFRAME | WS_MAXIMIZEBOX : 0);
    RECT rc = {0, 0, w, h};
    AdjustWindowRectEx(&rc, style, FALSE, WS_EX_DLGMODALFRAME);
    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, kDialogClass, title.c_str(), style,
                               CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top, owner, nullptr,
                               GetModuleHandleW(nullptr), new DialogState{std::move(proc)});
    centerOver(dlg, owner);
    return dlg;
}

void centerOver(HWND w, HWND owner) {
    RECT o, r;
    if (owner) GetWindowRect(owner, &o);
    else SystemParametersInfoW(SPI_GETWORKAREA, 0, &o, 0);
    GetWindowRect(w, &r);
    int x = o.left + ((o.right - o.left) - (r.right - r.left)) / 2;
    int y = o.top + ((o.bottom - o.top) - (r.bottom - r.top)) / 3;
    SetWindowPos(w, nullptr, std::max(0, x), std::max(0, y), 0, 0, SWP_NOSIZE | SWP_NOZORDER);
}

void runModal(HWND dlg, HWND owner) {
    if (owner) EnableWindow(owner, FALSE);
    ShowWindow(dlg, SW_SHOW);
    SetForegroundWindow(dlg);
    MSG m;
    bool quit = false;
    int quitCode = 0;
    while (IsWindow(dlg)) {
        if (GetMessageW(&m, nullptr, 0, 0) <= 0) { quit = true; quitCode = static_cast<int>(m.wParam); break; }
        if (!IsDialogMessageW(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    if (owner) {
        EnableWindow(owner, TRUE);
        SetActiveWindow(owner);
    }
    if (quit) PostQuitMessage(quitCode);
}

int message(HWND owner, const std::string& englishTitle, const std::wstring& body, UINT flags) {
    return MessageBoxW(owner, body.c_str(), T(englishTitle).c_str(), flags);
}

std::optional<std::string> promptText(HWND owner, const std::string& englishTitle, const std::string& englishLabel,
                                      const std::string& initial) {
    std::optional<std::string> result;
    HWND editW = nullptr;
    HWND dlg = createDialogWindow(owner, T(englishTitle), 340, 120,
        [&](HWND h, UINT msg, WPARAM wp, LPARAM, LRESULT&) -> bool {
            if (msg == WM_COMMAND && LOWORD(wp) == IDOK) { result = U(text(editW)); DestroyWindow(h); return true; }
            if (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL) { DestroyWindow(h); return true; }
            return false;
        });
    move(label(dlg, T(englishLabel)), 14, 12, 312, 20);
    editW = edit(dlg, 100);
    move(editW, 14, 36, 312, 24);
    setText(editW, W(initial));
    HWND ok = button(dlg, IDOK, T("OK"), RoleAccent);
    move(ok, 152, 78, 84, 28);
    move(button(dlg, IDCANCEL, T("Cancel")), 242, 78, 84, 28);
    SetFocus(editW);
    SendMessageW(editW, EM_SETSEL, 0, -1);
    runModal(dlg, owner);
    return result;
}

bool chooseColor(HWND owner, float rgbIn[3]) {
    static COLORREF custom[16] = {0};
    CHOOSECOLORW cc = {};
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = owner;
    cc.rgbResult = toColorRef(rgbIn[0], rgbIn[1], rgbIn[2]);
    cc.lpCustColors = custom;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (!ChooseColorW(&cc)) return false;
    fromColorRef(cc.rgbResult, rgbIn);
    return true;
}

static std::wstring filterString(const std::vector<FileFilter>& filters) {
    std::wstring f;
    for (const auto& x : filters) {
        f += T(x.englishLabel);
        f.push_back(L'\0');
        f += x.pattern;
        f.push_back(L'\0');
    }
    f.push_back(L'\0');
    return f;
}

std::optional<std::string> openFile(HWND owner, const std::vector<FileFilter>& filters) {
    wchar_t file[MAX_PATH * 4] = {0};
    std::wstring filter = filterString(filters);
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH * 4;
    ofn.lpstrFilter = filter.c_str();
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_EXPLORER;
    if (!GetOpenFileNameW(&ofn)) return std::nullopt;
    return U(file);
}

std::optional<std::string> saveFile(HWND owner, const std::vector<FileFilter>& filters, const std::wstring& defExt,
                                    const std::string& englishTitle) {
    wchar_t file[MAX_PATH * 4] = {0};
    std::wstring filter = filterString(filters);
    std::wstring titleW = englishTitle.empty() ? L"" : T(englishTitle);
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH * 4;
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrDefExt = defExt.c_str();
    ofn.lpstrTitle = titleW.empty() ? nullptr : titleW.c_str();
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_EXPLORER;
    if (!GetSaveFileNameW(&ofn)) return std::nullopt;
    return U(file);
}

std::optional<std::string> browseFolder(HWND owner, const std::string& initial) {
    std::wstring init = W(initial);
    BROWSEINFOW bi = {};
    bi.hwndOwner = owner;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    bi.lParam = reinterpret_cast<LPARAM>(init.c_str());
    bi.lpfn = [](HWND h, UINT msg, LPARAM, LPARAM data) -> int {
        if (msg == BFFM_INITIALIZED) SendMessageW(h, BFFM_SETSELECTIONW, TRUE, data);
        return 0;
    };
    LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return std::nullopt;
    wchar_t path[MAX_PATH] = {0};
    bool ok = SHGetPathFromIDListW(pidl, path) != FALSE;
    CoTaskMemFree(pidl);
    if (!ok) return std::nullopt;
    return U(path);
}

// ------------------------------------------------------------------ pixels
void blitRgba(HDC dc, const uint8_t* rgba, int w, int h, int dx, int dy, int dw, int dh) {
    if (!rgba || w <= 0 || h <= 0) return;
    static thread_local std::vector<uint8_t> bgra;
    bgra.resize(static_cast<size_t>(w) * h * 4);
    for (size_t i = 0, n = static_cast<size_t>(w) * h; i < n; ++i) {
        bgra[4 * i] = rgba[4 * i + 2];
        bgra[4 * i + 1] = rgba[4 * i + 1];
        bgra[4 * i + 2] = rgba[4 * i];
        bgra[4 * i + 3] = 255;
    }
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;  // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    if (dw < 0 || dh < 0 || (dw == w && dh == h)) {
        SetDIBitsToDevice(dc, dx, dy, w, h, 0, 0, 0, h, bgra.data(), &bi, DIB_RGB_COLORS);
    } else {
        SetStretchBltMode(dc, HALFTONE);
        StretchDIBits(dc, dx, dy, dw, dh, 0, 0, w, h, bgra.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
    }
}

COLORREF toColorRef(float r, float g, float b) {
    auto ch = [](float v) { return static_cast<BYTE>(std::max(0.0f, std::min(1.0f, v)) * 255.0f + 0.5f); };
    return RGB(ch(r), ch(g), ch(b));
}

void fromColorRef(COLORREF c, float rgbOut[3]) {
    rgbOut[0] = GetRValue(c) / 255.0f;
    rgbOut[1] = GetGValue(c) / 255.0f;
    rgbOut[2] = GetBValue(c) / 255.0f;
}

}  // namespace ui
}  // namespace haba
