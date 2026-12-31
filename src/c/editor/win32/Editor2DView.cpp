// Editor2DView.cpp - Win32 2D drawing / animation workspace.
#include "Views.h"
#include "I18n.h"
#include <algorithm>
#include <cmath>

namespace haba {
namespace ui {

HWND enterEdit(HWND parent, int id);  // GraphicsCommon.cpp

namespace {
enum {
    ID_TOOL0 = 5001, ID_FILL = 5010, ID_NOFILL, ID_STROKE, ID_NOSTROKE, ID_WIDTH, ID_OPACITY, ID_ZOOM100, ID_FIT, ID_RENDER,
    ID_LAYERS = 5030, ID_LAYERBTN0, ID_SHAPEXF0 = 5040, ID_SHAPEBTN0 = 5050, ID_CW = 5060, ID_CH, ID_CAPPLY, ID_BG,
    ID_ONION = 3500, ID_ONION_BEFORE, ID_ONION_AFTER  // timeline extra row (forwarded by the timeline)
};
const wchar_t* kViewClass = L"HabaCanvas2D";
}  // namespace

Editor2DView::Editor2DView(HWND parent, std::unique_ptr<Session> s, Host& host)
    : GraphicsView(parent, std::move(s), host, L"HabaEditor2D") {
    ctl_ = std::make_unique<Canvas2DEditor>(*session_);
    for (int i = 0; i < 6; ++i) {
        tools_[i] = toggle(hwnd_, ID_TOOL0 + i, T(Canvas2DEditor::toolNames()[i]));
        toolbar_.push_back(tools_[i]);
    }
    fillLabel_ = label(hwnd_, T("Fill"));
    fill_ = swatch(hwnd_, ID_FILL, 0);
    noFill_ = checkbox(hwnd_, ID_NOFILL, T("none"));
    strokeLabel_ = label(hwnd_, T("Stroke"));
    stroke_ = swatch(hwnd_, ID_STROKE, 0);
    noStroke_ = checkbox(hwnd_, ID_NOSTROKE, T("none"));
    width_ = enterEdit(hwnd_, ID_WIDTH);
    opacityLabel_ = label(hwnd_, T("Opacity"));
    opacity_ = trackbar(hwnd_, ID_OPACITY, 0, 100);
    zoom100_ = button(hwnd_, ID_ZOOM100, L"100%");
    fit_ = button(hwnd_, ID_FIT, T("Fit"));
    render_ = button(hwnd_, ID_RENDER, T("Render…"), RoleAccent);

    WNDCLASSW wc = {};
    if (!GetClassInfoW(GetModuleHandleW(nullptr), kViewClass, &wc)) {
        wc.lpfnWndProc = ViewProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kViewClass;
        wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
        wc.style = CS_DBLCLKS;
        RegisterClassW(&wc);
    }
    view_ = CreateWindowExW(0, kViewClass, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 10, 10, hwnd_, nullptr,
                            GetModuleHandleW(nullptr), this);
    setRole(view_, RoleSkip);

    side_ = std::make_unique<ScrollPanel>(hwnd_, [this](int y0, int w) { return layoutSide(y0, w); });
    HWND p = side_->hwnd();
    layersBox_ = groupbox(p, T("Layers (top first)"));
    layers_ = listbox(p, ID_LAYERS);
    const wchar_t* lb[4] = {L"+", L"−", nullptr, nullptr};
    std::wstring showHide = T("Show/Hide"), lock = T("Lock");
    for (int i = 0; i < 4; ++i) layerBtns_[i] = button(p, ID_LAYERBTN0 + i, lb[i] ? lb[i] : (i == 2 ? showHide : lock));
    shapeBox_ = groupbox(p, T("Shape"));
    shapeLabel_ = label(p, T("No selection"), RoleSecondary);
    const char* rows[5] = {"Offset X", "Offset Y", "Rotation°", "Scale X", "Scale Y"};
    for (int i = 0; i < 5; ++i) {
        xfLabels_[i] = label(p, T(rows[i]));
        xf_[i] = enterEdit(p, ID_SHAPEXF0 + i);
    }
    const char* sb[4] = {"Raise", "Lower", "Duplicate", "Delete"};
    for (int i = 0; i < 4; ++i) shapeBtns_[i] = button(p, ID_SHAPEBTN0 + i, T(sb[i]));
    canvasBox_ = groupbox(p, T("Canvas"));
    canvasW_ = enterEdit(p, ID_CW);
    canvasX_ = label(p, L"×");
    canvasH_ = enterEdit(p, ID_CH);
    canvasApply_ = button(p, ID_CAPPLY, T("Apply"));
    bg_ = swatch(p, ID_BG, RGB(255, 255, 255), T("BG"));
    hint_ = label(p, T("Wheel zoom · MMB/RMB/Shift drag pan\nArrows nudge · Del delete · Ctrl+D duplicate"), RoleMuted);

    if (session_->animated()) {
        TimelineView::Callbacks cb;
        cb.onFrame = [this](int f) { session_->frame = static_cast<float>(f); onFrameChanged(); };
        cb.onKey = [this](float f) { ctl_->keyInterp = timeline_->interpolation(); apply(ctl_->keySelected(f)); };
        cb.onDeleteKey = [this](float f) { apply(ctl_->deleteKey(f)); };
        cb.keyFrames = [this] { return ctl_->keyFrames(); };
        cb.onRangeChanged = [this] { host_.documentStateChanged(); };
        timeline_ = std::make_unique<TimelineView>(hwnd_, *session_, cb, std::vector<std::pair<std::wstring, std::function<void()>>>{}, 30);
        HWND t = timeline_->hwnd();
        onion_ = checkbox(t, ID_ONION, T("Onion skin"));
        setChecked(onion_, ctl_->onion);
        onionBefore_ = enterEdit(t, ID_ONION_BEFORE);
        onionBeforeLabel_ = label(t, T("before"));
        onionAfter_ = enterEdit(t, ID_ONION_AFTER);
        onionAfterLabel_ = label(t, T("after"));
        setText(onionBefore_, std::to_wstring(ctl_->onionBefore));
        setText(onionAfter_, std::to_wstring(ctl_->onionAfter));
        timeline_->layoutExtraRow = [this](int x, int y, int) {
            move(onion_, x, y, 130, 22);
            move(onionBefore_, x + 136, y, 36, 22);
            move(onionBeforeLabel_, x + 176, y + 3, 70, 20);
            move(onionAfter_, x + 250, y, 36, 22);
            move(onionAfterLabel_, x + 290, y + 3, 70, 20);
        };
    }
    syncToolbar();
    refreshPanels();
    apply(ctl_->setTool(ctl_->tool));
    attach();
}

void Editor2DView::syncToolbar() {
    for (int i = 0; i < 6; ++i) setChecked(tools_[i], static_cast<int>(ctl_->tool) == i);
    setSwatch(fill_, toColorRef(ctl_->fill.r, ctl_->fill.g, ctl_->fill.b));
    setSwatch(stroke_, toColorRef(ctl_->stroke.r, ctl_->stroke.g, ctl_->stroke.b));
    setChecked(noFill_, ctl_->noFill);
    setChecked(noStroke_, ctl_->noStroke);
    setFloat(width_, ctl_->strokeWidth, 2);
    SendMessageW(opacity_, TBM_SETPOS, TRUE, static_cast<int>(std::lround(ctl_->opacity * 100)));
}

void Editor2DView::readToolbarStyle() {
    ctl_->noFill = isChecked(noFill_);
    ctl_->noStroke = isChecked(noStroke_);
    if (auto w = getFloat(width_)) ctl_->strokeWidth = std::max(0.0f, std::min(200.0f, *w));
    ctl_->opacity = SendMessageW(opacity_, TBM_GETPOS, 0, 0) / 100.0f;
}

void Editor2DView::layout(int w, int h) {
    int x = 6, y = 6, bh = 28;
    // Widths follow the (translated) text so no language gets clipped or wrapped.
    for (int i = 0; i < 6; ++i) { int tw = std::max(64, textWidth(tools_[i]) + 24); move(tools_[i], x, y, tw, bh); x += tw + 2; }
    x += 10;
    auto place = [&](HWND w, int extra, int yOff, int h) { int tw = textWidth(w) + extra; move(w, x, y + yOff, tw, h); x += tw + 4; };
    place(fillLabel_, 4, 6, 20);
    move(fill_, x, y, 36, bh); x += 40;
    place(noFill_, 24, 5, 20);
    place(strokeLabel_, 4, 6, 20);
    move(stroke_, x, y, 36, bh); x += 40;
    place(noStroke_, 24, 5, 20);
    move(width_, x, y + 2, 46, 24); x += 52;
    place(opacityLabel_, 4, 6, 20);
    move(opacity_, x, y + 1, 100, 26);
    move(render_, w - 120, y, 114, bh);
    move(fit_, w - 206, y, 80, bh);
    move(zoom100_, w - 266, y, 56, bh);
    int statusH = 22, tlH = timeline_ ? timeline_->height() : 0;
    move(status_, 0, h - statusH, w, statusH);
    if (timeline_) timeline_->place(4, h - statusH - tlH - 2, w - 8);
    int top = y + bh + 6, sideW = 276;
    int bottom = h - statusH - tlH - 6;
    move(view_, 4, top, w - sideW - 12, bottom - top);
    side_->place(w - sideW - 4, top, sideW, bottom - top);
    RECT rc;
    GetClientRect(view_, &rc);
    ctl_->resize(rc.right, rc.bottom);
    if (!fitted_ && rc.right > 50) { ctl_->fit(); fitted_ = true; }
    requestRender();
}

int Editor2DView::layoutSide(int y0, int w) {
    int x = 8, cw = w - 16, y = y0 + 4;
    move(layersBox_, 2, y, w - 4, 178); y += 20;
    move(layers_, x, y, cw, 110); y += 116;
    int bw = (cw - 12) / 4;
    move(layerBtns_[0], x, y, 30, 26);
    move(layerBtns_[1], x + 34, y, 30, 26);
    move(layerBtns_[2], x + 68, y, (cw - 72) / 2, 26);
    move(layerBtns_[3], x + 72 + (cw - 72) / 2, y, (cw - 72) / 2, 26);
    (void)bw;
    y += 44;
    move(shapeBox_, 2, y, w - 4, 250); y += 22;
    move(shapeLabel_, x, y, cw, 20); y += 24;
    for (int i = 0; i < 5; ++i) {
        move(xfLabels_[i], x, y + 4, 110, 20);
        move(xf_[i], x + 114, y, cw - 114, 24);
        y += 28;
    }
    int hw = (cw - 4) / 2;
    for (int i = 0; i < 4; ++i) move(shapeBtns_[i], x + (i % 2) * (hw + 4), y + (i / 2) * 30, hw, 26);
    y += 76;
    move(canvasBox_, 2, y, w - 4, 62); y += 22;
    move(canvasW_, x, y, 62, 24);
    move(canvasX_, x + 66, y + 4, 14, 20);
    move(canvasH_, x + 82, y, 62, 24);
    move(canvasApply_, x + 148, y, cw - 148 - 44, 26);
    move(bg_, x + cw - 40, y, 40, 26);
    y += 46;
    move(hint_, x, y, cw, 34);
    y += 40;
    return y - y0;
}

void Editor2DView::refreshPanels() {
    auto ls = ctl_->layers();
    bool activeOk = std::any_of(ls.begin(), ls.end(), [&](const Canvas2DEditor::Layer& l) { return l.id == ctl_->activeLayer; });
    if (!activeOk && !ls.empty()) ctl_->activeLayer = ls.back().id;
    SendMessageW(layers_, WM_SETREDRAW, FALSE, 0);
    SendMessageW(layers_, LB_RESETCONTENT, 0, 0);
    layerIds_.clear();
    for (auto it = ls.rbegin(); it != ls.rend(); ++it) {  // top first
        std::wstring name = W(it->name);
        if (!it->visible) name += L"  " + T("(hidden)");
        if (it->locked) name += L" \U0001F512";
        SendMessageW(layers_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str()));
        if (it->id == ctl_->activeLayer) SendMessageW(layers_, LB_SETCURSEL, layerIds_.size(), 0);
        layerIds_.push_back(it->id);
    }
    SendMessageW(layers_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(layers_, nullptr, TRUE);
    int info[3];
    if (ctl_->selected && hg2_shape_get_info(session_->doc(), ctl_->selected, info) < 0) ctl_->selected = 0;
    setText(shapeLabel_, W(ctl_->selectionLabel()));
    bool sel = ctl_->selected != 0;
    if (sel) {
        auto t = ctl_->displayedTransform();
        for (int i = 0; i < 5; ++i) setFloat(xf_[i], t[i], 2);
        ctl_->syncStyleFromSelection();
        syncToolbar();
    } else {
        for (auto e : xf_) setText(e, L"");
    }
    for (auto e : xf_) EnableWindow(e, sel);
    for (auto b : shapeBtns_) EnableWindow(b, sel);
    auto c = ctl_->canvasInfo();
    setText(canvasW_, std::to_wstring(static_cast<int>(c[0])));
    setText(canvasH_, std::to_wstring(static_cast<int>(c[1])));
    setSwatch(bg_, toColorRef(c[2], c[3], c[4]));
    if (timeline_) timeline_->redraw();
}

void Editor2DView::onFrameChanged() {
    ctl_->playing = timeline_ && timeline_->playing();
    refreshPanels();
    requestRender();
}

void Editor2DView::command(int id, int code, HWND) {
    switch (id) {
        case ID_FILL:
        case ID_STROKE: {
            auto& c = id == ID_FILL ? ctl_->fill : ctl_->stroke;
            float rgb[3] = {c.r, c.g, c.b};
            if (!chooseColor(host_.mainWindow(), rgb)) break;
            c = {rgb[0], rgb[1], rgb[2], 1.0f};
            setChecked(id == ID_FILL ? noFill_ : noStroke_, false);
            readToolbarStyle();
            syncToolbar();
            apply(ctl_->applyStyleToSelection());
            break;
        }
        case ID_NOFILL:
        case ID_NOSTROKE:
            readToolbarStyle();
            apply(ctl_->applyStyleToSelection());
            break;
        case ID_WIDTH:
            if (code == EN_KILLFOCUS) { readToolbarStyle(); apply(ctl_->applyStyleToSelection()); }
            break;
        case ID_ZOOM100: {
            RECT rc; GetClientRect(view_, &rc);
            apply(ctl_->setZoom(1.0f, rc.right / 2.0f, rc.bottom / 2.0f));
            break;
        }
        case ID_FIT: ctl_->fit(); requestRender(); break;
        case ID_RENDER: renderImage(); break;
        case ID_LAYERS: {
            int i = static_cast<int>(SendMessageW(layers_, LB_GETCURSEL, 0, 0));
            if (i >= 0 && i < static_cast<int>(layerIds_.size())) ctl_->activeLayer = layerIds_[i];
            if (code == LBN_DBLCLK) {
                if (auto name = promptText(host_.mainWindow(), "Rename Layer", "Layer name:", ctl_->layerName(ctl_->activeLayer)))
                    apply(ctl_->renameLayer(*name));
            }
            break;
        }
        case ID_LAYERBTN0: apply(ctl_->addLayer()); break;
        case ID_LAYERBTN0 + 1:
            if (message(host_.mainWindow(), "Delete Layer", T("Delete the layer and all of its shapes?"), MB_YESNO | MB_ICONQUESTION) == IDYES) {
                Feedback fb = ctl_->deleteLayer();
                apply(fb);
                if (!fb.dirty && !fb.status.empty()) message(host_.mainWindow(), "Delete Layer", W(fb.status), MB_OK | MB_ICONINFORMATION);
            }
            break;
        case ID_LAYERBTN0 + 2: apply(ctl_->toggleLayerVisible()); break;
        case ID_LAYERBTN0 + 3: apply(ctl_->toggleLayerLock()); break;
        case ID_SHAPEBTN0: apply(ctl_->reorder(1)); break;
        case ID_SHAPEBTN0 + 1: apply(ctl_->reorder(-1)); break;
        case ID_SHAPEBTN0 + 2: apply(ctl_->duplicate()); break;
        case ID_SHAPEBTN0 + 3: apply(ctl_->deleteSelected()); break;
        case ID_CW:
        case ID_CH:
        case ID_CAPPLY:
            if (id == ID_CAPPLY || code == EN_KILLFOCUS) {
                auto cw = getFloat(canvasW_), ch = getFloat(canvasH_);
                if (cw && ch) apply(ctl_->setCanvasSize(static_cast<int>(*cw), static_cast<int>(*ch)));
            }
            break;
        case ID_BG: {
            auto c = ctl_->canvasInfo();
            float rgb[3] = {c[2], c[3], c[4]};
            if (chooseColor(host_.mainWindow(), rgb)) apply(ctl_->setBackground(rgb[0], rgb[1], rgb[2]));
            break;
        }
        case ID_ONION: ctl_->onion = isChecked(onion_); requestRender(); break;
        case ID_ONION_BEFORE:
        case ID_ONION_AFTER:
            if (code == EN_KILLFOCUS) {
                if (auto b = getFloat(onionBefore_)) ctl_->onionBefore = std::max(0, std::min(8, static_cast<int>(*b)));
                if (auto a = getFloat(onionAfter_)) ctl_->onionAfter = std::max(0, std::min(8, static_cast<int>(*a)));
                setText(onionBefore_, std::to_wstring(ctl_->onionBefore));
                setText(onionAfter_, std::to_wstring(ctl_->onionAfter));
                requestRender();
            }
            break;
        default:
            if (id >= ID_TOOL0 && id < ID_TOOL0 + 6) {
                apply(ctl_->setTool(static_cast<Canvas2DEditor::Tool>(id - ID_TOOL0)));
                syncToolbar();
            }
            if (id >= ID_SHAPEXF0 && id < ID_SHAPEXF0 + 5 && code == EN_KILLFOCUS && ctl_->selected) {
                auto t = ctl_->displayedTransform();
                for (int i = 0; i < 5; ++i) if (auto v = getFloat(xf_[i])) t[i] = *v;
                if (timeline_) ctl_->keyInterp = timeline_->interpolation();
                apply(ctl_->applyTransform(t));
            }
    }
}

void Editor2DView::showContextMenu(POINT screen) {
    using CI = ContextItem;
    auto item = [](const char* english, std::function<void()> fn, const wchar_t* accel = L"", bool enabled = true) {
        CI c;
        c.english = english;
        c.action = std::move(fn);
        c.accel = accel;
        c.enabled = enabled;
        return c;
    };
    std::vector<CI> items;
    if (!ctl_->selection().empty()) {
        items.push_back(item(N_("Duplicate"), [this] { apply(ctl_->duplicate()); }, L"Ctrl+D"));
        items.push_back(item(N_("Delete"), [this] { apply(ctl_->deleteSelected()); }, L"Del"));
        items.push_back(CI::sep());
        items.push_back(item(N_("Raise"), [this] { apply(ctl_->reorder(1)); }));
        items.push_back(item(N_("Lower"), [this] { apply(ctl_->reorder(-1)); }));
        items.push_back(CI::sep());
        items.push_back(item(N_("Fill Colour..."), [this] { command(ID_FILL, 0, nullptr); }));
        items.push_back(item(N_("Stroke Colour..."), [this] { command(ID_STROKE, 0, nullptr); }));
        if (session_->animated()) {
            items.push_back(CI::sep());
            items.push_back(item(N_("Key Selection"), [this] {
                if (timeline_) ctl_->keyInterp = timeline_->interpolation();
                apply(ctl_->keySelected(session_->frame));
            }));
            items.push_back(item(N_("Delete Keys Here"), [this] { apply(ctl_->deleteKey(session_->frame)); }));
        }
        items.push_back(CI::sep());
        items.push_back(item(N_("Select All"), [this] { apply(ctl_->selectAll()); }, L"Ctrl+A"));
        items.push_back(item(N_("Select None"), [this] { apply(ctl_->select(0)); }));
    } else {
        items.push_back(item(N_("Select All"), [this] { apply(ctl_->selectAll()); }, L"Ctrl+A"));
        items.push_back(CI::sep());
        items.push_back(item(N_("Fit"), [this] { ctl_->fit(); requestRender(); }));
        items.push_back(item(N_("Actual Size (100%)"), [this] { command(ID_ZOOM100, 0, nullptr); }));
        items.push_back(item(N_("Background colour..."), [this] { command(ID_BG, 0, nullptr); }));
    }
    runContextMenu(hwnd_, screen, items);
}

void Editor2DView::showLayerMenu(POINT screen) {
    using CI = ContextItem;
    auto item = [](const char* english, std::function<void()> fn, bool enabled = true) {
        CI c;
        c.english = english;
        c.action = std::move(fn);
        c.enabled = enabled;
        return c;
    };
    bool has = ctl_->activeLayer != 0;
    std::vector<CI> items;
    items.push_back(item(N_("Rename Layer"), [this] { command(ID_LAYERS, LBN_DBLCLK, nullptr); }, has));
    items.push_back(item(N_("Show/Hide"), [this] { apply(ctl_->toggleLayerVisible()); }, has));
    items.push_back(item(N_("Lock"), [this] { apply(ctl_->toggleLayerLock()); }, has));
    items.push_back(CI::sep());
    items.push_back(item(N_("Add Layer"), [this] { apply(ctl_->addLayer()); }));
    items.push_back(item(N_("Delete Layer"), [this] { command(ID_LAYERBTN0 + 1, 0, nullptr); }, has));
    runContextMenu(hwnd_, screen, items);
}

bool Editor2DView::handle(UINT msg, WPARAM wp, LPARAM lp, LRESULT& result) {
    switch (msg) {
        case WM_CONTEXTMENU:
            if (reinterpret_cast<HWND>(wp) == layers_) {
                POINT pt = {static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
                if (lp == -1) GetCursorPos(&pt);
                int row = listRowAt(layers_, pt);
                if (row >= 0 && row < static_cast<int>(layerIds_.size())) {  // right click picks the layer
                    SendMessageW(layers_, LB_SETCURSEL, row, 0);
                    ctl_->activeLayer = layerIds_[row];
                }
                showLayerMenu(pt);
                result = 0;
                return true;
            }
            return false;
        case WM_COMMAND:
            command(LOWORD(wp), HIWORD(wp), reinterpret_cast<HWND>(lp));
            result = 0;
            return true;
        case WM_HSCROLL:
            if (reinterpret_cast<HWND>(lp) == opacity_ && (LOWORD(wp) == TB_ENDTRACK || LOWORD(wp) == TB_THUMBPOSITION)) {
                readToolbarStyle();
                apply(ctl_->applyStyleToSelection());
            }
            result = 0;
            return true;
    }
    return false;
}

LRESULT CALLBACK Editor2DView::ViewProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    auto* v = reinterpret_cast<Editor2DView*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    // Only once CreateWindowEx has returned (viewMessage uses view_, which is null before that).
    if (v && v->ctl_ && v->view_ == h) return v->viewMessage(msg, wp, lp);
    return DefWindowProcW(h, msg, wp, lp);
}

LRESULT Editor2DView::viewMessage(UINT msg, WPARAM wp, LPARAM lp) {
    int x = static_cast<short>(LOWORD(lp)), y = static_cast<short>(HIWORD(lp));
    switch (msg) {
        case WM_ERASEBKGND: return 1;
        case WM_SIZE:
            ctl_->resize(LOWORD(lp), HIWORD(lp));
            if (!fitted_ && LOWORD(lp) > 50) { ctl_->fit(); fitted_ = true; }
            InvalidateRect(view_, nullptr, FALSE);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(view_, &ps);
            RECT rc;
            GetClientRect(view_, &rc);
            ctl_->resize(rc.right, rc.bottom);
            ctl_->playing = timeline_ && timeline_->playing();
            if (needsRender(ctl_->width(), ctl_->height())) {
                ctl_->render(pixels_);
                rendered(ctl_->width(), ctl_->height());
            }
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
            HGDIOBJ old = SelectObject(mem, bmp);
            blitRgba(mem, pixels_.data(), ctl_->width(), ctl_->height());
            const COLORREF orange = RGB(255, 140, 26);
            HGDIOBJ ob = SelectObject(mem, GetStockObject(HOLLOW_BRUSH));
            float box[4];
            if (ctl_->selectionBox(box)) {
                HPEN dash = CreatePen(PS_DOT, 1, orange);
                HGDIOBJ op = SelectObject(mem, dash);
                SetBkMode(mem, TRANSPARENT);
                Rectangle(mem, static_cast<int>(box[0]) - 3, static_cast<int>(box[1]) - 3, static_cast<int>(box[2]) + 4, static_cast<int>(box[3]) + 4);
                SelectObject(mem, op);
                DeleteObject(dash);
                HBRUSH hb = CreateSolidBrush(orange);
                for (int k = 0; k < 4; ++k) {
                    int hx = static_cast<int>(k % 2 ? box[2] : box[0]), hy = static_cast<int>(k / 2 ? box[3] : box[1]);
                    RECT r = {hx - 6, hy - 6, hx, hy};
                    FillRect(mem, &r, hb);
                }
                DeleteObject(hb);
            }
            const auto& pv = ctl_->preview();
            if (pv.kind != Canvas2DEditor::Preview::None && !pv.points.empty()) {
                bool pen = pv.kind == Canvas2DEditor::Preview::Polyline;
                HPEN p = pen ? CreatePen(PS_SOLID, std::max(1, static_cast<int>(ctl_->strokeWidth * ctl_->zoom)),
                                         toColorRef(ctl_->stroke.r, ctl_->stroke.g, ctl_->stroke.b))
                             : CreatePen(pv.kind == Canvas2DEditor::Preview::Line || pv.kind == Canvas2DEditor::Preview::PolygonInProgress ? PS_SOLID : PS_DOT,
                                         pv.kind == Canvas2DEditor::Preview::Line ? 2 : 1, orange);
                HGDIOBJ op = SelectObject(mem, p);
                auto P = [](const std::pair<float, float>& q) { return POINT{static_cast<LONG>(q.first), static_cast<LONG>(q.second)}; };
                if (pv.kind == Canvas2DEditor::Preview::Rect) {
                    POINT a = P(pv.points[0]), b = P(pv.points[1]);
                    Rectangle(mem, std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y));
                } else if (pv.kind == Canvas2DEditor::Preview::Ellipse) {
                    POINT a = P(pv.points[0]), b = P(pv.points[1]);
                    Ellipse(mem, std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y));
                } else {
                    std::vector<POINT> pts;
                    for (auto& q : pv.points) pts.push_back(P(q));
                    if (pts.size() > 1) Polyline(mem, pts.data(), static_cast<int>(pts.size()));
                    if (pv.kind == Canvas2DEditor::Preview::PolygonInProgress) {
                        HBRUSH hb = CreateSolidBrush(orange);
                        for (auto& q : pts) { RECT r = {q.x - 3, q.y - 3, q.x + 3, q.y + 3}; FillRect(mem, &r, hb); }
                        DeleteObject(hb);
                        if (pv.rubber) {
                            HPEN rp = CreatePen(PS_DOT, 1, orange);
                            SelectObject(mem, rp);
                            MoveToEx(mem, pts.back().x, pts.back().y, nullptr);
                            LineTo(mem, static_cast<int>(pv.rubberX), static_cast<int>(pv.rubberY));
                            SelectObject(mem, p);
                            DeleteObject(rp);
                        }
                    }
                }
                SelectObject(mem, op);
                DeleteObject(p);
            }
            SelectObject(mem, ob);
            drawLocationReadout(mem, rc.right, ctl_->locationText());
            int rb[4];
            if (ctl_->boxRect(rb)) drawSelectionBox(mem, rb);
            BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(view_, &ps);
            return 0;
        }
        case WM_LBUTTONDOWN:
        case WM_MBUTTONDOWN:
        case WM_RBUTTONDOWN: {
            SetFocus(view_);
            SetCapture(view_);
            Mods m;
            m.shift = GetKeyState(VK_SHIFT) < 0;
            m.ctrl = GetKeyState(VK_CONTROL) < 0;
            MouseButton b = msg == WM_LBUTTONDOWN ? MouseButton::Left : msg == WM_MBUTTONDOWN ? MouseButton::Middle : MouseButton::Right;
            apply(ctl_->mouseDown(b, x, y, m));
            return 0;
        }
        case WM_LBUTTONDBLCLK: apply(ctl_->doubleClick()); return 0;
        case WM_MOUSELEAVE: apply(ctl_->mouseLeave()); return 0;
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, view_, 0};
            TrackMouseEvent(&tme);
            bool down = (wp & (MK_LBUTTON | MK_MBUTTON | MK_RBUTTON)) != 0;
            Feedback fb = ctl_->mouseMove(x, y, down);
            if (down) fb.panels = false;
            apply(fb);
            return 0;
        }
        case WM_LBUTTONUP:
        case WM_MBUTTONUP:
        case WM_RBUTTONUP: {
            ReleaseCapture();
            Feedback fb = ctl_->mouseUp(x, y);
            apply(fb);
            if (fb.contextMenu) {
                POINT pt = {fb.menuX, fb.menuY};
                ClientToScreen(view_, &pt);
                showContextMenu(pt);
            }
            return 0;
        }
        case WM_CONTEXTMENU: {  // menu key / Shift+F10
            POINT pt = {ctl_->width() / 2, ctl_->height() / 2};
            ClientToScreen(view_, &pt);
            showContextMenu(pt);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT pt = {x, y};
            ScreenToClient(view_, &pt);
            apply(ctl_->wheel(pt.x, pt.y, GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1));
            return 0;
        }
        case WM_GETDLGCODE: return DLGC_WANTALLKEYS;
        case WM_KEYDOWN: {
            bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
            float step = shift ? 10.0f : 1.0f;
            switch (wp) {
                case VK_RETURN: apply(ctl_->finishPolygon()); break;
                case VK_ESCAPE: apply(ctl_->cancelPolygon()); break;
                case VK_DELETE: apply(ctl_->deleteSelected()); break;
                case 'D': if (ctrl) apply(ctl_->duplicate()); break;
                case 'A': if (ctrl) apply(ctl_->selectAll()); else return DefWindowProcW(view_, msg, wp, lp); break;
                case VK_LEFT: apply(ctl_->nudge(-1, 0, step)); break;
                case VK_RIGHT: apply(ctl_->nudge(1, 0, step)); break;
                case VK_UP: apply(ctl_->nudge(0, -1, step)); break;
                case VK_DOWN: apply(ctl_->nudge(0, 1, step)); break;
                default: return DefWindowProcW(view_, msg, wp, lp);
            }
            return 0;
        }
    }
    return DefWindowProcW(view_, msg, wp, lp);
}

}  // namespace ui
}  // namespace haba
