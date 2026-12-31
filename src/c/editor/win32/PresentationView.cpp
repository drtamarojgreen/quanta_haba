// PresentationView.cpp - the .haba presentation workspace (raw text, live WYSIWYG preview,
// symbol outline, TODO explorer, console, actionable tasks, script layer).
#include "Views.h"
#include "HabaParser.h"
#include "I18n.h"
#include "ScriptAnalyzer.h"
#include <commdlg.h>
#include <richedit.h>
#include <algorithm>
#include <regex>
#include <sstream>

namespace haba {
namespace ui {

namespace {
enum { ID_RAW = 6001, ID_TABS, ID_SCRIPT, ID_UPDATE, ID_DEMO, TIMER_PREVIEW = 11, TIMER_ANALYSIS = 12 };
const char* kTabs[] = {N_("WYSIWYG Preview"), N_("Symbol Outline"), N_("TODO Explorer"), N_("Console Output"), N_("Actionable Tasks")};

std::wstring toCrlf(const std::wstring& s) {
    std::wstring o;
    o.reserve(s.size() + s.size() / 16);
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\n' && (i == 0 || s[i - 1] != L'\r')) o += L'\r';
        o += s[i];
    }
    return o;
}

std::string fromEditor(HWND w) {
    std::wstring t = text(w);
    std::wstring o;
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i] == L'\r') { o += L'\n'; if (i + 1 < t.size() && t[i + 1] == L'\n') ++i; }
        else o += t[i];
    }
    return U(o);
}

void appendStyled(HWND re, const std::wstring& line, COLORREF color, int sizePx, bool hasColor, bool hasSize) {
    int end = GetWindowTextLengthW(re);
    SendMessageW(re, EM_SETSEL, end, end);
    CHARFORMAT2W cf = {};
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_COLOR | CFM_SIZE;
    cf.crTextColor = hasColor ? color : RGB(0, 0, 0);
    cf.yHeight = (hasSize ? sizePx : 13) * 15;  // twips at 96 dpi
    SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&cf));
    std::wstring withNl = line + L"\r\n";
    SendMessageW(re, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(withNl.c_str()));
}
}  // namespace

PresentationView::PresentationView(HWND parent, Host& host) : host_(host) {
    WNDCLASSW wc = {};
    if (!GetClassInfoW(GetModuleHandleW(nullptr), L"HabaPresentation", &wc)) {
        wc.lpfnWndProc = Proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"HabaPresentation";
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
    }
    hwnd_ = CreateWindowExW(WS_EX_CONTROLPARENT, L"HabaPresentation", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 10, 10,
                            parent, nullptr, GetModuleHandleW(nullptr), this);
    rawLabel_ = label(hwnd_, T("Raw .haba Text"));
    raw_ = richedit(hwnd_, ID_RAW, false);
    rawOld_ = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(raw_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(RawProc)));
    SetPropW(raw_, L"HabaPresentation", this);
    tabs_ = CreateWindowExW(0, WC_TABCONTROLW, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | TCS_OWNERDRAWFIXED, 0, 0, 10, 10,
                            hwnd_, reinterpret_cast<HMENU>(ID_TABS), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(tabs_, WM_SETFONT, reinterpret_cast<WPARAM>(theme().font), TRUE);
    for (int i = 0; i < 5; ++i) {
        std::wstring t = T(kTabs[i]);
        TCITEMW item = {};
        item.mask = TCIF_TEXT;
        item.pszText = &t[0];
        SendMessageW(tabs_, TCM_INSERTITEMW, i, reinterpret_cast<LPARAM>(&item));
    }
    preview_ = richedit(hwnd_, 0, true, RolePaper);
    SendMessageW(preview_, EM_SETTEXTMODE, TM_RICHTEXT, 0);
    symbols_ = listbox(hwnd_, 0);
    todos_ = listbox(hwnd_, 0);
    console_ = richedit(hwnd_, 0, true);
    tasks_ = listbox(hwnd_, 0);
    scriptLabel_ = label(hwnd_, T("Script Layer (.js)"));
    script_ = richedit(hwnd_, ID_SCRIPT, false);
    updateBtn_ = button(hwnd_, ID_UPDATE, T("Update Preview"));
    demoBtn_ = button(hwnd_, ID_DEMO, T("Run Model Demo"));
    showPage(0);
}

PresentationView::~PresentationView() {
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    DestroyWindow(hwnd_);
}

void PresentationView::layout(int w, int h) {
    int pad = 6, top = h * 55 / 100;
    int half = (w - 3 * pad) / 2;
    move(rawLabel_, pad, pad, half, 20);
    move(raw_, pad, pad + 22, half, top - pad - 22);
    move(tabs_, 2 * pad + half, pad, half, top);
    RECT page = {0, 0, half, top};
    SendMessageW(tabs_, TCM_ADJUSTRECT, FALSE, reinterpret_cast<LPARAM>(&page));
    for (HWND p : {preview_, symbols_, todos_, console_, tasks_})
        move(p, 2 * pad + half + page.left, pad + page.top, page.right - page.left, page.bottom - page.top);
    showPage(std::max(0, TabCtrl_GetCurSel(tabs_)));
    int sy = top + pad + 4;
    move(scriptLabel_, pad, sy + 6, 300, 20);
    move(demoBtn_, w - pad - 150, sy, 150, 28);
    move(updateBtn_, w - pad - 306, sy, 150, 28);
    move(script_, pad, sy + 34, w - 2 * pad, h - sy - 34 - pad);
}

void PresentationView::showPage(int i) {
    HWND pages[5] = {preview_, symbols_, todos_, console_, tasks_};
    for (int k = 0; k < 5; ++k) ShowWindow(pages[k], k == i ? SW_SHOW : SW_HIDE);
    SendMessageW(tabs_, TCM_SETCURSEL, i, 0);
    // Pages are siblings of the tab control: keep the active one above it and repaint it.
    SetWindowPos(pages[i], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    RedrawWindow(pages[i], nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

std::string PresentationView::rawText() const { return fromEditor(raw_); }
void PresentationView::setRawText(const std::string& t) {
    SetWindowTextW(raw_, toCrlf(W(t)).c_str());
    SendMessageW(raw_, EM_EMPTYUNDOBUFFER, 0, 0);
    updatePreview();
}
std::string PresentationView::scriptText() const { return fromEditor(script_); }
std::string PresentationView::consoleText() const { return fromEditor(console_); }
void PresentationView::setConsoleText(const std::string& t) { SetWindowTextW(console_, toCrlf(W(t)).c_str()); }

void PresentationView::log(const std::string& m) {
    int len = GetWindowTextLengthW(console_);
    SendMessageW(console_, EM_SETSEL, len, len);
    std::wstring line = W(m) + L"\r\n";
    SendMessageW(console_, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(line.c_str()));
    SendMessageW(console_, WM_VSCROLL, SB_BOTTOM, 0);
}

void PresentationView::updatePreview() {
    HabaParser parser;
    HabaData data;
    std::string raw = rawText();
    SendMessageW(preview_, WM_SETREDRAW, FALSE, 0);
    SendMessageW(preview_, EM_SETREADONLY, FALSE, 0);  // some RichEdit builds ignore EM_REPLACESEL when read-only
    SetWindowTextW(preview_, L"");
    try {
        data = parser.parse(raw);
        std::stringstream ss(data.content);
        std::string line;
        size_t i = 0;
        static const std::regex pair(R"(([\w-]+)\s*:\s*'([^']*)')");
        while (std::getline(ss, line)) {
            COLORREF col = RGB(0, 0, 0);
            int size = 13;
            bool hasColor = false, hasSize = false;
            if (i < data.presentation_items.size()) {
                const std::string& style = data.presentation_items[i].second;
                for (auto it = std::sregex_iterator(style.begin(), style.end(), pair); it != std::sregex_iterator(); ++it) {
                    std::string key = (*it)[1], value = (*it)[2];
                    if (key == "color" && value.size() == 7 && value[0] == '#') {
                        unsigned v = static_cast<unsigned>(std::stoul(value.substr(1), nullptr, 16));
                        col = RGB((v >> 16) & 255, (v >> 8) & 255, v & 255);
                        hasColor = true;
                    } else if (key == "font-size") {
                        std::string digits;
                        for (char c : value) if (c >= '0' && c <= '9') digits += c;
                        if (!digits.empty()) { size = std::min(200, std::stoi(digits)); hasSize = true; }
                    }
                }
            }
            appendStyled(preview_, W(line), col, size, hasColor, hasSize);
            ++i;
        }
    } catch (const std::exception& e) {
        appendStyled(preview_, T("Parse error: ") + W(e.what()), RGB(192, 0, 0), 13, true, false);
    }
    SendMessageW(preview_, EM_SETREADONLY, TRUE, 0);
    SendMessageW(preview_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(preview_, nullptr, TRUE);

    // Like the Python editor, the script panel mirrors the document's script layer.
    if (fromEditor(script_) != data.script) {
        suppress_ = true;
        SetWindowTextW(script_, toCrlf(W(data.script)).c_str());
        suppress_ = false;
    }
    updateAnalysis();
}

void PresentationView::updateAnalysis() {
    std::string script = scriptText();
    SendMessageW(symbols_, LB_RESETCONTENT, 0, 0);
    for (const auto& s : findSymbols(script)) {
        std::wstring item = W(s.name) + L" (" + W(s.type) + L", " + W(format(tr("line {line}"), {{"line", std::to_string(s.line)}})) + L")";
        SendMessageW(symbols_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.c_str()));
    }
    SendMessageW(todos_, LB_RESETCONTENT, 0, 0);
    SendMessageW(tasks_, LB_RESETCONTENT, 0, 0);
    for (const auto& t : findTodos(script)) {
        std::wstring item = W(t.text) + L" (" + W(format(tr("line {line}"), {{"line", std::to_string(t.line)}})) + L")";
        SendMessageW(todos_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.c_str()));
        std::wstring task = L"[TODO] " + W(t.text);
        SendMessageW(tasks_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(task.c_str()));
    }
}

void PresentationView::undo() {
    HWND f = GetFocus();
    HWND target = (f == script_ || f == raw_) ? f : raw_;
    SendMessageW(target, EM_UNDO, 0, 0);
}

void PresentationView::redo() {
    HWND f = GetFocus();
    HWND target = (f == script_ || f == raw_) ? f : raw_;
    SendMessageW(target, EM_REDO, 0, 0);
}

bool PresentationView::find(const std::wstring& needle) {
    if (needle.empty()) return false;
    CHARRANGE sel;
    SendMessageW(raw_, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&sel));
    FINDTEXTEXW ft = {};
    ft.chrg.cpMin = sel.cpMax;
    ft.chrg.cpMax = -1;
    ft.lpstrText = needle.c_str();
    LRESULT pos = SendMessageW(raw_, EM_FINDTEXTEXW, FR_DOWN, reinterpret_cast<LPARAM>(&ft));
    if (pos < 0) {  // wrap around
        ft.chrg.cpMin = 0;
        pos = SendMessageW(raw_, EM_FINDTEXTEXW, FR_DOWN, reinterpret_cast<LPARAM>(&ft));
    }
    if (pos < 0) return false;
    SendMessageW(raw_, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&ft.chrgText));
    SendMessageW(raw_, EM_SCROLLCARET, 0, 0);
    SetFocus(raw_);
    return true;
}

LRESULT CALLBACK PresentationView::RawProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto* p = reinterpret_cast<PresentationView*>(GetPropW(h, L"HabaPresentation"));
    if (msg == WM_CHAR && p && p->recording && wp >= 8) p->macro.push_back(static_cast<wchar_t>(wp));
    return CallWindowProcW(p ? p->rawOld_ : DefWindowProcW, h, msg, wp, lp);
}

LRESULT CALLBACK PresentationView::Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    auto* p = reinterpret_cast<PresentationView*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    LRESULT r = 0;
    if (msg == WM_DRAWITEM && reinterpret_cast<DRAWITEMSTRUCT*>(lp)->CtlType == ODT_TAB) {
        auto* d = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        bool sel = static_cast<int>(d->itemID) == TabCtrl_GetCurSel(d->hwndItem);
        FillRect(d->hDC, &d->rcItem, theme().brush(sel ? "input_bg" : "button_bg"));
        wchar_t buf[128] = {0};
        TCITEMW item = {};
        item.mask = TCIF_TEXT;
        item.pszText = buf;
        item.cchTextMax = 128;
        SendMessageW(d->hwndItem, TCM_GETITEMW, d->itemID, reinterpret_cast<LPARAM>(&item));
        SetBkMode(d->hDC, TRANSPARENT);
        SetTextColor(d->hDC, theme().c(sel ? "input_fg" : "button_fg"));
        SelectObject(d->hDC, sel ? theme().bold : theme().font);
        DrawTextW(d->hDC, buf, -1, &d->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return TRUE;
    }
    if (handleThemeMessage(h, msg, wp, lp, r)) return r;
    switch (msg) {
        case WM_ERASEBKGND: paintBackground(h, reinterpret_cast<HDC>(wp)); return 1;
        case WM_SIZE: if (p) p->layout(LOWORD(lp), HIWORD(lp)); return 0;
        case WM_NOTIFY:
            if (p && reinterpret_cast<NMHDR*>(lp)->hwndFrom == p->tabs_ && reinterpret_cast<NMHDR*>(lp)->code == TCN_SELCHANGE)
                p->showPage(TabCtrl_GetCurSel(p->tabs_));
            return 0;
        case WM_COMMAND:
            if (!p) return 0;
            if (LOWORD(wp) == ID_RAW && HIWORD(wp) == EN_CHANGE) SetTimer(h, TIMER_PREVIEW, 250, nullptr);  // live preview
            if (LOWORD(wp) == ID_SCRIPT && HIWORD(wp) == EN_CHANGE && !p->suppress_) SetTimer(h, TIMER_ANALYSIS, 250, nullptr);
            if (LOWORD(wp) == ID_UPDATE) p->updatePreview();
            if (LOWORD(wp) == ID_DEMO && p->onModelDemo) p->onModelDemo();
            return 0;
        case WM_TIMER:
            KillTimer(h, wp);
            if (p && wp == TIMER_PREVIEW) p->updatePreview();
            if (p && wp == TIMER_ANALYSIS) p->updateAnalysis();
            return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

}  // namespace ui
}  // namespace haba
