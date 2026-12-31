// GraphicsCommon.cpp - scroll panel, timeline view and the graphics workspace base class.
#include "Views.h"
#include "I18n.h"
#include "Themes.h"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace haba {
namespace ui {

namespace {
double nowSeconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

void registerClass(const wchar_t* name, WNDPROC proc, HCURSOR cursor = nullptr, UINT style = 0) {
    WNDCLASSW wc = {};
    if (GetClassInfoW(GetModuleHandleW(nullptr), name, &wc)) return;
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = name;
    wc.hCursor = cursor ? cursor : LoadCursorW(nullptr, IDC_ARROW);
    wc.style = style;
    RegisterClassW(&wc);
}

template <class T>
T* self(HWND h) { return reinterpret_cast<T*>(GetWindowLongPtrW(h, GWLP_USERDATA)); }

HWND createChild(const wchar_t* cls, HWND parent, void* owner, DWORD style = 0) {
    return CreateWindowExW(WS_EX_CONTROLPARENT, cls, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | style, 0, 0, 10, 10,
                           parent, nullptr, GetModuleHandleW(nullptr), owner);
}

void storeSelf(HWND h, UINT msg, LPARAM lp) {
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
}

// Single-line edits apply on Enter: subclass forwards VK_RETURN as EN_KILLFOCUS-like notification.
LRESULT CALLBACK EnterEditProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto old = reinterpret_cast<WNDPROC>(GetPropW(h, L"HabaOldProc"));
    if (msg == WM_KEYDOWN && wp == VK_RETURN) {
        SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), EN_KILLFOCUS), reinterpret_cast<LPARAM>(h));
        return 0;
    }
    if (msg == WM_CHAR && wp == VK_RETURN) return 0;  // no beep
    if (msg == WM_KEYDOWN && wp == 'A' && GetKeyState(VK_CONTROL) < 0) { SendMessageW(h, EM_SETSEL, 0, -1); return 0; }
    if (msg == WM_CHAR && wp == 1) return 0;  // Ctrl+A character
    if (msg == WM_GETDLGCODE) return CallWindowProcW(old, h, msg, wp, lp) | DLGC_WANTALLKEYS;
    return CallWindowProcW(old, h, msg, wp, lp);
}
}  // namespace

HWND enterEdit(HWND parent, int id) {
    HWND e = edit(parent, id);
    SetPropW(e, L"HabaOldProc", reinterpret_cast<HANDLE>(SetWindowLongPtrW(e, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(EnterEditProc))));
    return e;
}

// ------------------------------------------------------------------ context menus & overlays
void runContextMenu(HWND owner, POINT screen, const std::vector<ContextItem>& items) {
    MenuBuilder builder;  // not named "m": the i18n extractor scans m-dot-item calls for literals
    HMENU pm = builder.popup();
    for (size_t i = 0; i < items.size(); ++i) {
        const ContextItem& it = items[i];
        UINT id = static_cast<UINT>(i + 1);
        if (it.separator) { builder.separator(pm); continue; }
        if (it.radio) builder.radio(pm, id, it.english, it.checked);
        else builder.item(pm, id, it.english, it.accel, it.checked);
        if (!it.enabled) EnableMenuItem(pm, id, MF_BYCOMMAND | MF_GRAYED);
    }
    SetForegroundWindow(owner);  // so the menu closes when clicking elsewhere
    int cmd = TrackPopupMenu(pm, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_LEFTALIGN | TPM_TOPALIGN, screen.x, screen.y, 0, owner,
                             nullptr);
    DestroyMenu(pm);
    builder.clear();
    if (cmd > 0 && cmd <= static_cast<int>(items.size()) && items[cmd - 1].action) items[cmd - 1].action();
}

void drawLocationReadout(HDC dc, int viewWidth, const std::string& text) {
    if (text.empty()) return;
    std::wstring t = W(text);
    HGDIOBJ oldFont = SelectObject(dc, theme().small);
    SIZE sz;
    GetTextExtentPoint32W(dc, t.c_str(), static_cast<int>(t.size()), &sz);
    RECT r = {viewWidth - sz.cx - 20, 6, viewWidth - 6, 6 + sz.cy + 6};
    HBRUSH bg = CreateSolidBrush(RGB(34, 38, 36));
    FillRect(dc, &r, bg);
    DeleteObject(bg);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(232, 240, 232));
    DrawTextW(dc, t.c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, oldFont);
}

void drawSelectionBox(HDC dc, const int r[4]) {
    HPEN pen = CreatePen(PS_DOT, 1, RGB(255, 140, 26));
    HGDIOBJ op = SelectObject(dc, pen);
    HGDIOBJ ob = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
    SetBkMode(dc, TRANSPARENT);
    Rectangle(dc, r[0], r[1], r[2] + 1, r[3] + 1);
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(pen);
}

int listRowAt(HWND list, POINT screen) {
    POINT pt = screen;
    ScreenToClient(list, &pt);
    LRESULT r = SendMessageW(list, LB_ITEMFROMPOINT, 0, MAKELPARAM(pt.x, pt.y));
    if (HIWORD(r) != 0) return -1;  // outside the items
    int row = LOWORD(r);
    return row < static_cast<int>(SendMessageW(list, LB_GETCOUNT, 0, 0)) ? row : -1;
}

// ------------------------------------------------------------------ ScrollPanel
ScrollPanel::ScrollPanel(HWND parent, std::function<int(int, int)> layout) : layout_(std::move(layout)) {
    registerClass(L"HabaScrollPanel", Proc);
    hwnd_ = createChild(L"HabaScrollPanel", parent, this, WS_VSCROLL);
    // Group boxes do not paint their interior: the panel must paint its background beneath
    // them, so it cannot clip its children (otherwise the boxes show uninitialised black).
    SetWindowLongPtrW(hwnd_, GWL_STYLE, GetWindowLongPtrW(hwnd_, GWL_STYLE) & ~static_cast<LONG_PTR>(WS_CLIPCHILDREN));
}

void ScrollPanel::place(int x, int y, int w, int h) {
    move(hwnd_, x, y, w, h);
    relayout();
}

void ScrollPanel::relayout() {
    RECT rc;
    GetClientRect(hwnd_, &rc);
    int h = rc.bottom;
    content_ = layout_(-scroll_, rc.right);
    int maxScroll = std::max(0, content_ - h);
    if (scroll_ > maxScroll) {
        scroll_ = maxScroll;
        content_ = layout_(-scroll_, rc.right);
    }
    SCROLLINFO si = {sizeof(si), SIF_RANGE | SIF_PAGE | SIF_POS, 0, std::max(0, content_ - 1), static_cast<UINT>(h), scroll_, 0};
    SetScrollInfo(hwnd_, SB_VERT, &si, TRUE);
}

LRESULT CALLBACK ScrollPanel::Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    storeSelf(h, msg, lp);
    auto* p = self<ScrollPanel>(h);
    LRESULT r = 0;
    if (handleThemeMessage(h, msg, wp, lp, r)) return r;
    switch (msg) {
        case WM_ERASEBKGND: paintBackground(h, reinterpret_cast<HDC>(wp)); return 1;
        case WM_VSCROLL: {
            if (!p) break;
            SCROLLINFO si = {sizeof(si), SIF_ALL};
            GetScrollInfo(h, SB_VERT, &si);
            int pos = p->scroll_;
            switch (LOWORD(wp)) {
                case SB_LINEUP: pos -= 24; break;
                case SB_LINEDOWN: pos += 24; break;
                case SB_PAGEUP: pos -= static_cast<int>(si.nPage); break;
                case SB_PAGEDOWN: pos += static_cast<int>(si.nPage); break;
                case SB_THUMBTRACK: pos = si.nTrackPos; break;
            }
            p->scroll_ = std::max(0, std::min(pos, std::max(0, p->content_ - static_cast<int>(si.nPage))));
            p->relayout();
            InvalidateRect(h, nullptr, TRUE);
            return 0;
        }
        case WM_MOUSEWHEEL:
            if (!p) break;
            SendMessageW(h, WM_VSCROLL, GET_WHEEL_DELTA_WPARAM(wp) > 0 ? SB_LINEUP : SB_LINEDOWN, 0);
            SendMessageW(h, WM_VSCROLL, GET_WHEEL_DELTA_WPARAM(wp) > 0 ? SB_LINEUP : SB_LINEDOWN, 0);
            return 0;
        case WM_COMMAND:
        case WM_HSCROLL:
        case WM_NOTIFY:
        case WM_CONTEXTMENU:
            return SendMessageW(GetParent(h), msg, wp, lp);  // the editor handles panel controls
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ------------------------------------------------------------------ TimelineView
enum {
    TL_START = 3001, TL_PREVKEY, TL_PREV, TL_PLAY, TL_NEXT, TL_NEXTKEY, TL_END, TL_LOOP, TL_FRAME, TL_KEY, TL_DELKEY,
    TL_INTERP, TL_RSTART, TL_REND, TL_FPS, TL_EXTRA = 3100, TL_TIMER = 77
};

TimelineView::TimelineView(HWND parent, Session& s, Callbacks cb,
                           std::vector<std::pair<std::wstring, std::function<void()>>> extraButtons, int extraRowHeight)
    : s_(s), model_(s), cb_(std::move(cb)), extraRow_(extraRowHeight) {
    registerClass(L"HabaTimeline", Proc);
    registerClass(L"HabaTimelineStrip", StripProc, LoadCursorW(nullptr, IDC_SIZEWE));
    hwnd_ = createChild(L"HabaTimeline", parent, this);
    const wchar_t* glyphs[] = {L"|<", L"<◆", L"<", L"▶", L">", L"◆>", L">|"};
    for (int i = 0; i < 7; ++i) {
        HWND b = button(hwnd_, TL_START + i, glyphs[i], i == 3 ? RoleAccent : RoleDefault);
        buttons_.push_back(b);
        if (i == 3) playBtn_ = b;
    }
    loop_ = checkbox(hwnd_, TL_LOOP, T("Loop"));
    setChecked(loop_, true);
    labels_.push_back(label(hwnd_, T("Frame")));
    frameEdit_ = enterEdit(hwnd_, TL_FRAME);
    keyBtn_ = button(hwnd_, TL_KEY, T("◆ Key"), RoleKey);
    delKeyBtn_ = button(hwnd_, TL_DELKEY, T("✕ Key"));
    std::vector<std::wstring> interps;
    for (auto n : TimelineModel::interpolationNames()) interps.push_back(T(n));
    interp_ = combo(hwnd_, TL_INTERP, interps);
    SendMessageW(interp_, CB_SETCURSEL, HG_INTERP_EASE, 0);
    for (size_t i = 0; i < extraButtons.size(); ++i) {
        extra_.push_back(button(hwnd_, TL_EXTRA + static_cast<int>(i), extraButtons[i].first));
        extraFns_.push_back(extraButtons[i].second);
    }
    labels_.push_back(label(hwnd_, T("Start")));
    startEdit_ = enterEdit(hwnd_, TL_RSTART);
    labels_.push_back(label(hwnd_, T("End")));
    endEdit_ = enterEdit(hwnd_, TL_REND);
    labels_.push_back(label(hwnd_, T("FPS")));
    fpsEdit_ = enterEdit(hwnd_, TL_FPS);
    strip_ = CreateWindowExW(0, L"HabaTimelineStrip", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, hwnd_, nullptr,
                             GetModuleHandleW(nullptr), this);
    setRole(strip_, RoleCanvas);
    setText(startEdit_, std::to_wstring(model_.start()));
    setText(endEdit_, std::to_wstring(model_.end()));
    setFloat(fpsEdit_, model_.fps(), 2);
    setText(frameEdit_, std::to_wstring(model_.frame()));
}

int TimelineView::interpolation() const {
    int i = static_cast<int>(SendMessageW(interp_, CB_GETCURSEL, 0, 0));
    return i < 0 ? HG_INTERP_EASE : i;
}

void TimelineView::place(int x, int y, int w) {
    move(hwnd_, x, y, w, height());
    int bx = 6, by = 6, bh = 26;
    for (int i = 0; i < 7; ++i) { move(buttons_[i], bx, by, i == 3 ? 44 : 34, bh); bx += (i == 3 ? 46 : 36); }
    move(loop_, bx + 6, by + 3, 70, 20); bx += 80;
    move(labels_[0], bx, by + 5, 50, 18); bx += 52;
    move(frameEdit_, bx, by + 1, 56, 24); bx += 64;
    move(keyBtn_, bx, by, 76, bh); bx += 80;
    move(delKeyBtn_, bx, by, 76, bh); bx += 80;
    move(interp_, bx, by + 1, 110, 200); bx += 116;
    for (auto e : extra_) { move(e, bx, by, 96, bh); bx += 100; }
    int rx = w - 6;
    rx -= 52; move(fpsEdit_, rx, by + 1, 52, 24); rx -= 36; move(labels_[3], rx, by + 5, 34, 18);
    rx -= 58; move(endEdit_, rx, by + 1, 54, 24); rx -= 42; move(labels_[2], rx, by + 5, 40, 18);
    rx -= 58; move(startEdit_, rx, by + 1, 54, 24); rx -= 48; move(labels_[1], rx, by + 5, 46, 18);
    move(strip_, 6, 38, w - 12, 34);
    if (layoutExtraRow) layoutExtraRow(6, 76, w - 12);
    redraw();
}

void TimelineView::redraw() {
    InvalidateRect(strip_, nullptr, FALSE);
    setText(frameEdit_, std::to_wstring(model_.frame()));
    setText(playBtn_, model_.playing() ? L"❚❚" : L"▶");
}

void TimelineView::setFrame(int f, bool notify) {
    model_.setFrame(f);
    redraw();
    if (notify && cb_.onFrame) cb_.onFrame(f);
}

void TimelineView::stop() {
    model_.stop();
    KillTimer(hwnd_, TL_TIMER);
    redraw();
}

void TimelineView::applyRange() {
    auto st = getFloat(startEdit_), en = getFloat(endEdit_), fp = getFloat(fpsEdit_);
    int s0 = model_.start(), e0 = model_.end();
    float f0 = model_.fps();
    int s = st ? static_cast<int>(*st) : s0;
    int e = en ? static_cast<int>(*en) : e0;
    float f = fp ? std::max(1.0f, std::min(240.0f, *fp)) : f0;
    if (e < s) e = s;
    if (model_.setRange(f, s, e) && cb_.onRangeChanged) cb_.onRangeChanged();
    setText(startEdit_, std::to_wstring(model_.start()));
    setText(endEdit_, std::to_wstring(model_.end()));
    setFloat(fpsEdit_, model_.fps(), 2);
    redraw();
}

void TimelineView::command(int id, int code) {
    std::vector<float> keys = cb_.keyFrames ? cb_.keyFrames() : std::vector<float>();
    switch (id) {
        case TL_START: setFrame(model_.start()); break;
        case TL_END: setFrame(model_.end()); break;
        case TL_PREV: setFrame(model_.frame() - 1); break;
        case TL_NEXT: setFrame(model_.frame() + 1); break;
        case TL_PREVKEY: { int k = model_.prevKey(keys); if (k != -1) setFrame(k); break; }
        case TL_NEXTKEY: { int k = model_.nextKey(keys); if (k != -1) setFrame(k); break; }
        case TL_PLAY:
            model_.togglePlay(nowSeconds());
            if (model_.playing()) SetTimer(hwnd_, TL_TIMER, static_cast<UINT>(model_.intervalMs()), nullptr);
            else KillTimer(hwnd_, TL_TIMER);
            if (cb_.onFrame) cb_.onFrame(model_.frame());  // onion skins hide/show with playback
            redraw();
            break;
        case TL_LOOP: model_.loop = isChecked(loop_); break;
        case TL_FRAME:
            if (code == EN_KILLFOCUS) { if (auto v = getFloat(frameEdit_)) setFrame(static_cast<int>(*v)); }
            break;
        case TL_KEY: if (cb_.onKey) cb_.onKey(static_cast<float>(model_.frame())); redraw(); break;
        case TL_DELKEY: if (cb_.onDeleteKey) cb_.onDeleteKey(static_cast<float>(model_.frame())); redraw(); break;
        case TL_RSTART: case TL_REND: case TL_FPS:
            if (code == EN_KILLFOCUS) applyRange();
            break;
        default:
            if (id >= TL_EXTRA && id < TL_EXTRA + static_cast<int>(extraFns_.size())) extraFns_[id - TL_EXTRA]();
    }
}

void TimelineView::paintStrip(HDC dc, const RECT& rc) {
    ThemeResources& t = theme();
    FillRect(dc, &rc, t.brush("canvas_bg"));
    int w = rc.right;
    int step = model_.tickStep(w);
    HPEN tick = CreatePen(PS_SOLID, 1, t.c("tick"));
    HGDIOBJ oldPen = SelectObject(dc, tick);
    SelectObject(dc, t.small);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, t.c("tick_label"));
    int s = model_.start(), e = model_.end();
    for (int f = s - (((s % step) + step) % step); f <= e; f += step) {
        if (f < s) continue;
        int x = static_cast<int>(model_.xForFrame(static_cast<float>(f), w));
        bool major = f % (step * 5) == 0;
        MoveToEx(dc, x, 0, nullptr);
        LineTo(dc, x, major ? 10 : 6);
        if (major) {
            std::wstring n = std::to_wstring(f);
            TextOutW(dc, x + 2, 10, n.c_str(), static_cast<int>(n.size()));
        }
    }
    SelectObject(dc, oldPen);
    DeleteObject(tick);
    HBRUSH mk = CreateSolidBrush(t.c("marker"));
    HPEN mko = CreatePen(PS_SOLID, 1, t.c("marker_outline"));
    SelectObject(dc, mk);
    SelectObject(dc, mko);
    for (float kf : cb_.keyFrames ? cb_.keyFrames() : std::vector<float>()) {
        int x = static_cast<int>(model_.xForFrame(kf, w));
        POINT pts[4] = {{x, 18}, {x + 5, 24}, {x, 30}, {x - 5, 24}};
        Polygon(dc, pts, 4);
    }
    DeleteObject(mk);
    DeleteObject(mko);
    HPEN ph = CreatePen(PS_SOLID, 2, t.c("playhead"));
    SelectObject(dc, ph);
    int x = static_cast<int>(model_.xForFrame(static_cast<float>(model_.frame()), w));
    MoveToEx(dc, x, 0, nullptr);
    LineTo(dc, x, rc.bottom);
    SelectObject(dc, GetStockObject(BLACK_PEN));
    DeleteObject(ph);
}

LRESULT CALLBACK TimelineView::Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    storeSelf(h, msg, lp);
    auto* tl = self<TimelineView>(h);
    LRESULT r = 0;
    if (handleThemeMessage(h, msg, wp, lp, r)) return r;
    switch (msg) {
        case WM_ERASEBKGND: paintBackground(h, reinterpret_cast<HDC>(wp)); return 1;
        case WM_COMMAND:
            if (tl) {
                int id = LOWORD(wp), code = HIWORD(wp);
                if (id == TL_INTERP && code != CBN_SELCHANGE) return 0;
                tl->command(id, code);
                if (id >= 3500) SendMessageW(GetParent(h), msg, wp, lp);  // caller-owned extra-row controls
            }
            return 0;
        case WM_TIMER:
            if (tl && wp == TL_TIMER) {
                if (tl->model_.tick(nowSeconds()) && tl->cb_.onFrame) tl->cb_.onFrame(tl->model_.frame());
                if (!tl->model_.playing()) KillTimer(h, TL_TIMER);
                tl->redraw();
            }
            return 0;
        case WM_DESTROY: KillTimer(h, TL_TIMER); break;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

LRESULT CALLBACK TimelineView::StripProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    storeSelf(h, msg, lp);
    auto* tl = self<TimelineView>(h);
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT rc;
            GetClientRect(h, &rc);
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
            HGDIOBJ old = SelectObject(mem, bmp);
            if (tl) tl->paintStrip(mem, rc);
            BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_LBUTTONDOWN:
            SetCapture(h);
            [[fallthrough]];
        case WM_MOUSEMOVE:
            if (tl && (msg == WM_LBUTTONDOWN || (wp & MK_LBUTTON))) {
                RECT rc;
                GetClientRect(h, &rc);
                int f = tl->model_.frameForX(static_cast<float>(static_cast<short>(LOWORD(lp))), rc.right);
                if (f != tl->model_.frame()) tl->setFrame(f);
            }
            return 0;
        case WM_LBUTTONUP: ReleaseCapture(); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ------------------------------------------------------------------ GraphicsView
GraphicsView::GraphicsView(HWND parent, std::unique_ptr<Session> session, Host& host, const wchar_t* cls)
    : session_(std::move(session)), host_(host) {
    registerClass(cls, Proc);
    // No `this` yet: messages sent during CreateWindowEx must not reach the virtual
    // handlers of a half-constructed object. Derived constructors call attach() last.
    hwnd_ = createChild(cls, parent, nullptr);
    status_ = label(hwnd_, L"", RoleStatus);
}

void GraphicsView::attach() {
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    RECT rc;
    GetClientRect(hwnd_, &rc);
    layout(rc.right, rc.bottom);
}

GraphicsView::~GraphicsView() {
    if (timeline_) timeline_->stop();
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    DestroyWindow(hwnd_);
}

LRESULT CALLBACK GraphicsView::Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto* v = self<GraphicsView>(h);  // set by attach() once fully constructed
    LRESULT r = 0;
    if (handleThemeMessage(h, msg, wp, lp, r)) return r;
    if (v && v->handle(msg, wp, lp, r)) return r;
    switch (msg) {
        case WM_ERASEBKGND: paintBackground(h, reinterpret_cast<HDC>(wp)); return 1;
        case WM_SIZE:
            if (v) v->layout(LOWORD(lp), HIWORD(lp));
            return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void GraphicsView::requestRender() {
    renderPending_ = true;
    if (HWND vp = viewport()) InvalidateRect(vp, nullptr, FALSE);
}

void GraphicsView::onThemeChanged() {
    if (timeline_) timeline_->redraw();
    requestRender();
}

void GraphicsView::setStatus(const std::string& s) { setText(status_, L" " + W(s)); }

void GraphicsView::apply(const Feedback& fb) {
    if (!fb.status.empty()) setStatus(fb.status);
    if (fb.dirty) session_->dirty = true;
    if (fb.dirty || fb.panels) host_.documentStateChanged();
    if (fb.panels) refreshPanels();
    if (fb.render) requestRender();
    else if (fb.overlay) { if (HWND vp = viewport()) InvalidateRect(vp, nullptr, FALSE); }  // over the cached frame
}

bool GraphicsView::saveAs() {
    auto path = saveFile(host_.mainWindow(), {{"Haba Graphics", L"*.habab"}, {"All Files", L"*.*"}}, L"habab",
                         format(tr("Save {kind} Document"), {{"kind", tr(session_->is3D() ? "3D" : "2D")}}));
    if (!path) return false;
    std::string err;
    if (!session_->save(*path, err)) {
        message(host_.mainWindow(), "Save Failed", W(err), MB_OK | MB_ICONERROR);
        return false;
    }
    host_.log(format(tr("Saved {name}"), {{"name", *path}}));
    setStatus(format(tr("Saved {name}"), {{"name", session_->displayName()}}));
    host_.documentStateChanged();
    return true;
}

bool GraphicsView::save() {
    if (session_->path.empty()) return saveAs();
    std::string err;
    if (!session_->save(session_->path, err)) {
        message(host_.mainWindow(), "Save Failed", W(err), MB_OK | MB_ICONERROR);
        return false;
    }
    host_.log(format(tr("Saved {name}"), {{"name", session_->path}}));
    setStatus(format(tr("Saved {name}"), {{"name", session_->displayName()}}));
    host_.documentStateChanged();
    return true;
}

bool GraphicsView::confirmClose() {
    if (!session_->dirty) return true;
    std::string name = session_->displayName();
    if (!name.empty() && name[0] == '*') name.erase(0, 1);
    int answer = message(host_.mainWindow(), "Unsaved Changes", W(format(tr("Save changes to {name}?"), {{"name", name}})),
                         MB_YESNOCANCEL | MB_ICONQUESTION);
    if (answer == IDCANCEL) return false;
    if (answer == IDYES) return save();
    return true;
}

void GraphicsView::undo() {
    if (session_->undo()) {
        Feedback fb;
        fb.render = fb.panels = fb.dirty = true;
        fb.status = tr("Undo");
        apply(fb);
    } else {
        setStatus(tr("Nothing to undo"));
    }
}

void GraphicsView::redo() {
    if (session_->redo()) {
        Feedback fb;
        fb.render = fb.panels = fb.dirty = true;
        fb.status = tr("Redo");
        apply(fb);
    } else {
        setStatus(tr("Nothing to redo"));
    }
}

void GraphicsView::importObj() {
    message(host_.mainWindow(), "Import OBJ", T("OBJ import is available in 3D documents."), MB_OK | MB_ICONINFORMATION);
}
void GraphicsView::exportObj() {
    message(host_.mainWindow(), "Export OBJ", T("OBJ export is available in 3D documents."), MB_OK | MB_ICONINFORMATION);
}
void GraphicsView::renderImage() { showRenderImageDialog(host_.mainWindow(), *session_); }
void GraphicsView::renderAnimation() { showRenderAnimationDialog(host_.mainWindow(), *session_, host_); }

}  // namespace ui
}  // namespace haba
