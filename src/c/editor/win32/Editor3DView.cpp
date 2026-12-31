// Editor3DView.cpp - Win32 3D modeling / sculpting / animation workspace.
#include "Views.h"
#include "I18n.h"
#include <algorithm>
#include <cmath>

namespace haba {
namespace ui {

HWND enterEdit(HWND parent, int id);  // GraphicsCommon.cpp

namespace {
enum {
    ID_OBJECT = 4001, ID_SCULPT, ID_ADD, ID_DUP, ID_DEL, ID_SUBDIV, ID_SMOOTH, ID_FRAME, ID_SHADING, ID_WIRE, ID_GRID, ID_RENDER,
    ID_OUTLINER, ID_SHOWHIDE, ID_RENAME, ID_XF0 = 4050, ID_COLOR = 4070, ID_MAT0 = 4071, ID_BRUSH0 = 4080, ID_RADIUS = 4090,
    ID_STRENGTH, ID_INVERT, ID_SYM, ID_ADDPRIM0 = 4200, ID_IMPORT = 4220
};
const wchar_t* kViewClass = L"HabaViewport3D";
const float kMatMax[3] = {1.0f, 1.0f, 4.0f};

Mods currentMods() {
    Mods m;
    m.shift = GetKeyState(VK_SHIFT) < 0;
    m.ctrl = GetKeyState(VK_CONTROL) < 0;
    m.alt = GetKeyState(VK_MENU) < 0;
    return m;
}
}  // namespace

Editor3DView::Editor3DView(HWND parent, std::unique_ptr<Session> s, Host& host)
    : GraphicsView(parent, std::move(s), host, L"HabaEditor3D") {
    ctl_ = std::make_unique<Viewport3D>(*session_);
    // ---- toolbar
    modeObj_ = toggle(hwnd_, ID_OBJECT, T("Object"));
    modeSculpt_ = toggle(hwnd_, ID_SCULPT, T("Sculpt"));
    toolbar_ = {modeObj_, modeSculpt_, button(hwnd_, ID_ADD, T("Add ▾")), button(hwnd_, ID_DUP, T("Duplicate")),
                button(hwnd_, ID_DEL, T("Delete")), button(hwnd_, ID_SUBDIV, T("Subdivide")), button(hwnd_, ID_SMOOTH, T("Smooth")),
                button(hwnd_, ID_FRAME, T("Frame")), label(hwnd_, T("Shading"))};
    std::vector<std::wstring> shading;
    for (auto n : Viewport3D::shadingNames()) shading.push_back(T(n));
    shadingCombo_ = combo(hwnd_, ID_SHADING, shading);
    wire_ = checkbox(hwnd_, ID_WIRE, T("Wire"));
    grid_ = checkbox(hwnd_, ID_GRID, T("Grid"));
    render_ = button(hwnd_, ID_RENDER, T("Render…"), RoleAccent);
    // ---- viewport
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
    // ---- side panel
    side_ = std::make_unique<ScrollPanel>(hwnd_, [this](int y0, int w) { return layoutSide(y0, w); });
    HWND p = side_->hwnd();
    outlinerBox_ = groupbox(p, T("Outliner"));
    outliner_ = listbox(p, ID_OUTLINER, LBS_EXTENDEDSEL);  // Ctrl+click / Shift+click select several objects
    showHide_ = button(p, ID_SHOWHIDE, T("Show/Hide"));
    rename_ = button(p, ID_RENAME, T("Rename"));
    stats_ = label(p, L"", RoleSecondary);
    xfBox_ = groupbox(p, T("Transform"));
    const char* rows[3] = {"Location", "Rotation", "Scale"};
    for (int i = 0; i < 3; ++i) xfLabels_[i] = label(p, T(rows[i]));
    for (int i = 0; i < 9; ++i) xf_[i] = enterEdit(p, ID_XF0 + i);
    xfHint_ = label(p, T("X / Y / Z — Enter applies"), RoleMuted);
    matBox_ = groupbox(p, T("Material"));
    colorLabel_ = label(p, T("Base colour"));
    color_ = swatch(p, ID_COLOR, RGB(204, 204, 204));
    const char* mats[3] = {"Roughness", "Metallic", "Emission"};
    for (int i = 0; i < 3; ++i) {
        matLabels_[i] = label(p, T(mats[i]));
        mat_[i] = trackbar(p, ID_MAT0 + i, 0, 100);
        matValues_[i] = label(p, L"0");
    }
    brushBox_ = groupbox(p, T("Sculpt Brush"));
    for (int i = 0; i < 7; ++i) brushes_[i] = toggle(p, ID_BRUSH0 + i, T(Viewport3D::brushNames()[i]));
    radiusLabel_ = label(p, T("Radius px"));
    radius_ = trackbar(p, ID_RADIUS, 4, 300);
    radiusValue_ = label(p, L"");
    strengthLabel_ = label(p, T("Strength"));
    strength_ = trackbar(p, ID_STRENGTH, 1, 100);
    strengthValue_ = label(p, L"");
    invert_ = checkbox(p, ID_INVERT, T("Invert (Ctrl)"));
    symmetry_ = checkbox(p, ID_SYM, T("X Symmetry"));
    hint_ = label(p, T("MMB/RMB orbit · Shift pan · wheel zoom\nF frame · Tab mode · [ ] brush size"), RoleMuted);
    // ---- timeline
    if (session_->animated()) {
        TimelineView::Callbacks cb;
        cb.onFrame = [this](int f) { session_->frame = static_cast<float>(f); onFrameChanged(); };
        cb.onKey = [this](float f) { ctl_->keyInterp = timeline_->interpolation(); apply(ctl_->keySelected(f)); };
        cb.onDeleteKey = [this](float f) { apply(ctl_->deleteKey(f)); };
        cb.keyFrames = [this] { return ctl_->keyFrames(); };
        cb.onRangeChanged = [this] { host_.documentStateChanged(); };
        timeline_ = std::make_unique<TimelineView>(
            hwnd_, *session_, cb,
            std::vector<std::pair<std::wstring, std::function<void()>>>{
                {T("◆ Camera"), [this] {
                     ctl_->keyInterp = timeline_->interpolation();
                     apply(ctl_->keyCamera(static_cast<float>(timeline_->frame())));
                 }}});
    }
    syncToolbar();
    refreshPanels();
    apply(ctl_->setMode(Viewport3D::Mode::Object));
    attach();
}

void Editor3DView::syncToolbar() {
    setChecked(modeObj_, ctl_->mode == Viewport3D::Mode::Object);
    setChecked(modeSculpt_, ctl_->mode == Viewport3D::Mode::Sculpt);
    SendMessageW(shadingCombo_, CB_SETCURSEL, ctl_->shading, 0);
    setChecked(wire_, ctl_->wireframe);
    setChecked(grid_, ctl_->grid);
    for (int i = 0; i < 7; ++i) setChecked(brushes_[i], ctl_->brush == i);
    SendMessageW(radius_, TBM_SETPOS, TRUE, ctl_->brushRadiusPx);
    SendMessageW(strength_, TBM_SETPOS, TRUE, static_cast<int>(std::lround(ctl_->brushStrength * 100)));
    setText(radiusValue_, std::to_wstring(ctl_->brushRadiusPx));
    wchar_t b[16];
    swprintf(b, 16, L"%.2f", static_cast<double>(ctl_->brushStrength));
    setText(strengthValue_, b);
    setChecked(invert_, ctl_->brushInvert);
    setChecked(symmetry_, ctl_->symmetry);
}

void Editor3DView::layout(int w, int h) {
    int x = 6, y = 6, bh = 28;
    // Widths follow the (translated) text so no language gets clipped or wrapped.
    for (size_t i = 0; i < toolbar_.size(); ++i) {
        bool isLabel = i == toolbar_.size() - 1;
        int wdt = textWidth(toolbar_[i]) + (isLabel ? 6 : 26);
        if (!isLabel) wdt = std::max(wdt, 64);
        move(toolbar_[i], x, isLabel ? y + 6 : y, wdt, isLabel ? 20 : bh);
        x += wdt + (i == 1 || i == 2 || i == 7 ? 10 : 2);
    }
    move(shadingCombo_, x, y + 2, 110, 200); x += 118;
    int cw = textWidth(wire_) + 26;
    move(wire_, x, y + 5, cw, 20); x += cw + 6;
    move(grid_, x, y + 5, textWidth(grid_) + 26, 20);
    move(render_, w - 120, y, 114, bh);
    int statusH = 22, tlH = timeline_ ? timeline_->height() : 0;
    move(status_, 0, h - statusH, w, statusH);
    if (timeline_) timeline_->place(4, h - statusH - tlH - 2, w - 8);
    int top = y + bh + 6, sideW = 296;
    int bottom = h - statusH - tlH - 6;
    move(view_, 4, top, w - sideW - 12, bottom - top);
    side_->place(w - sideW - 4, top, sideW, bottom - top);
    RECT rc;
    GetClientRect(view_, &rc);
    ctl_->resize(rc.right, rc.bottom);
    requestRender();
}

int Editor3DView::layoutSide(int y0, int w) {
    int x = 8, cw = w - 16, y = y0 + 4;
    // Outliner
    move(outlinerBox_, 2, y, w - 4, 220); y += 20;
    move(outliner_, x, y, cw, 124); y += 130;
    move(showHide_, x, y, (cw - 6) / 2, 26);
    move(rename_, x + (cw + 6) / 2, y, (cw - 6) / 2, 26); y += 32;
    move(stats_, x, y, cw, 20); y += 34;
    // Transform
    move(xfBox_, 2, y, w - 4, 132); y += 22;
    int lw = 78, ew = (cw - lw - 8) / 3;
    for (int r = 0; r < 3; ++r) {
        move(xfLabels_[r], x, y + 4, lw, 20);
        for (int k = 0; k < 3; ++k) move(xf_[r * 3 + k], x + lw + k * (ew + 4), y, ew, 24);
        y += 28;
    }
    move(xfHint_, x + lw, y, cw - lw, 18); y += 32;
    // Material
    move(matBox_, 2, y, w - 4, 150); y += 22;
    move(colorLabel_, x, y + 6, 110, 20);
    move(color_, x + 114, y, 70, 28); y += 34;
    for (int i = 0; i < 3; ++i) {
        move(matLabels_[i], x, y + 4, 90, 20);
        move(mat_[i], x + 92, y, cw - 92 - 42, 26);
        move(matValues_[i], x + cw - 40, y + 4, 40, 20);
        y += 28;
    }
    y += 14;
    // Brush
    move(brushBox_, 2, y, w - 4, 220); y += 22;
    int bw = (cw - 8) / 3;
    for (int i = 0; i < 7; ++i) move(brushes_[i], x + (i % 3) * (bw + 4), y + (i / 3) * 30, bw, 26);
    y += 92;
    move(radiusLabel_, x, y + 4, 90, 20);
    move(radius_, x + 92, y, cw - 92 - 42, 26);
    move(radiusValue_, x + cw - 40, y + 4, 40, 20); y += 28;
    move(strengthLabel_, x, y + 4, 90, 20);
    move(strength_, x + 92, y, cw - 92 - 42, 26);
    move(strengthValue_, x + cw - 40, y + 4, 40, 20); y += 30;
    move(invert_, x, y, cw / 2, 22);
    move(symmetry_, x + cw / 2, y, cw / 2, 22); y += 36;
    move(hint_, x, y, cw, 34); y += 40;
    return y - y0;
}

void Editor3DView::refreshPanels() {
    auto ids = ctl_->nodeIds();
    if (std::find(ids.begin(), ids.end(), ctl_->selected) == ids.end()) ctl_->selected = 0;
    SendMessageW(outliner_, WM_SETREDRAW, FALSE, 0);
    SendMessageW(outliner_, LB_RESETCONTENT, 0, 0);
    outlinerIds_ = ids;
    for (size_t i = 0; i < ids.size(); ++i) {
        std::wstring name = W(ctl_->nodeName(ids[i]));
        if (!ctl_->nodeVisible(ids[i])) name += L"  " + T("(hidden)");
        SendMessageW(outliner_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str()));
        if (ctl_->isSelected(ids[i])) SendMessageW(outliner_, LB_SETSEL, TRUE, static_cast<LPARAM>(i));
        if (ids[i] == ctl_->selected) SendMessageW(outliner_, LB_SETCARETINDEX, i, FALSE);
    }
    SendMessageW(outliner_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(outliner_, nullptr, TRUE);
    bool sel = ctl_->selected != 0;
    if (sel) {
        auto xf = ctl_->displayedTransform();
        for (int i = 0; i < 9; ++i) setFloat(xf_[i], xf[i]);
        auto m = ctl_->material();
        setSwatch(color_, toColorRef(m[0], m[1], m[2]));
        for (int i = 0; i < 3; ++i) {
            SendMessageW(mat_[i], TBM_SETPOS, TRUE, static_cast<int>(std::lround(m[4 + i] / kMatMax[i] * 100)));
            wchar_t b[16];
            swprintf(b, 16, L"%.2f", static_cast<double>(m[4 + i]));
            setText(matValues_[i], b);
        }
        auto st = ctl_->meshStats();
        auto fmtN = [](int v) {
            std::string s = std::to_string(v), o;
            for (size_t i = 0; i < s.size(); ++i) { if (i && (s.size() - i) % 3 == 0) o += ','; o += s[i]; }
            return o;
        };
        size_t count = ctl_->selection().size();
        if (count > 1) setText(stats_, W(format(tr("{count} objects selected"), {{"count", std::to_string(count)}})));
        else setText(stats_, W(format(tr("{vertices} vertices · {triangles} triangles"),
                                      {{"vertices", fmtN(st.first)}, {"triangles", fmtN(st.second)}})));
    } else {
        for (auto e : xf_) setText(e, L"");
        setSwatch(color_, RGB(204, 204, 204));
        setText(stats_, W(format(tr("{count} object(s)"), {{"count", std::to_string(ids.size())}})));
    }
    for (auto e : xf_) EnableWindow(e, sel);
    EnableWindow(color_, sel);
    for (auto t : mat_) EnableWindow(t, sel);
    if (timeline_) timeline_->redraw();
}

void Editor3DView::onFrameChanged() {
    refreshPanels();
    requestRender();
}

void Editor3DView::setMode(Viewport3D::Mode m) {
    apply(ctl_->setMode(m));
    syncToolbar();
}

void Editor3DView::applyTransformFromFields() {
    if (!ctl_->selected) return;
    auto cur = ctl_->displayedTransform();
    std::array<float, 9> nv = cur;
    for (int i = 0; i < 9; ++i)
        if (auto v = getFloat(xf_[i])) nv[i] = *v;
    if (timeline_) ctl_->keyInterp = timeline_->interpolation();
    apply(ctl_->applyTransform(nv));
}

void Editor3DView::importObj() {
    auto path = openFile(host_.mainWindow(), {{"Wavefront OBJ", L"*.obj"}, {"All Files", L"*.*"}});
    if (!path) return;
    Feedback fb = ctl_->importObj(*path);
    apply(fb);
    if (fb.dirty) host_.log(format(tr("Imported {name}"), {{"name", *path}}));
    else if (!fb.status.empty()) message(host_.mainWindow(), "Import OBJ", W(fb.status), MB_OK | MB_ICONERROR);
}

void Editor3DView::exportObj() {
    auto path = saveFile(host_.mainWindow(), {{"Wavefront OBJ", L"*.obj"}, {"All Files", L"*.*"}}, L"obj");
    if (!path) return;
    Feedback fb = ctl_->exportObj(*path);
    apply(fb);
    host_.log(fb.status);
}

void Editor3DView::command(int id, int code, HWND) {
    switch (id) {
        case ID_OBJECT: setMode(Viewport3D::Mode::Object); break;
        case ID_SCULPT: setMode(Viewport3D::Mode::Sculpt); break;
        case ID_ADD: {
            HMENU m = CreatePopupMenu();
            for (int i = 0; i < 7; ++i) AppendMenuW(m, MF_STRING, ID_ADDPRIM0 + i, T(Viewport3D::primitiveNames()[i]).c_str());
            AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(m, MF_STRING, ID_IMPORT, T("Import OBJ...").c_str());
            RECT rc;
            GetWindowRect(toolbar_[2], &rc);
            int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, rc.left, rc.bottom, 0, hwnd_, nullptr);
            DestroyMenu(m);
            if (cmd >= ID_ADDPRIM0 && cmd < ID_ADDPRIM0 + 7) {
                Feedback fb = ctl_->addPrimitive(cmd - ID_ADDPRIM0);
                apply(fb);
                host_.log(format(tr("3D: added {kind} ({name})"),
                                 {{"kind", tr(Viewport3D::primitiveNames()[cmd - ID_ADDPRIM0])}, {"name", ctl_->nodeName(ctl_->selected)}}));
            } else if (cmd == ID_IMPORT) {
                importObj();
            }
            break;
        }
        case ID_DUP: apply(ctl_->duplicate()); break;
        case ID_DEL: apply(ctl_->deleteSelected()); break;
        case ID_SUBDIV: {
            int tris = ctl_->subdivideResultTriangles();
            if (ctl_->selected && tris > 1500000) {
                std::string n = std::to_string(tris);
                if (message(host_.mainWindow(), "Subdivide",
                            W(format(tr("This produces {count} triangles and may slow the viewport. Continue?"), {{"count", n}})),
                            MB_YESNO | MB_ICONQUESTION) != IDYES)
                    break;
            }
            apply(ctl_->subdivide());
            break;
        }
        case ID_SMOOTH: apply(ctl_->smooth()); break;
        case ID_FRAME: apply(ctl_->frameSelected()); break;
        case ID_SHADING:
            if (code == CBN_SELCHANGE) {
                ctl_->shading = static_cast<int>(SendMessageW(shadingCombo_, CB_GETCURSEL, 0, 0));
                requestRender();
            }
            break;
        case ID_WIRE: ctl_->wireframe = isChecked(wire_); requestRender(); break;
        case ID_GRID: ctl_->grid = isChecked(grid_); requestRender(); break;
        case ID_RENDER: renderImage(); break;
        case ID_OUTLINER:
            if (code == LBN_SELCHANGE) {
                int n = static_cast<int>(SendMessageW(outliner_, LB_GETSELCOUNT, 0, 0));
                std::vector<int> rows(n > 0 ? static_cast<size_t>(n) : 0);
                if (n > 0) SendMessageW(outliner_, LB_GETSELITEMS, n, reinterpret_cast<LPARAM>(rows.data()));
                std::vector<int> ids;
                for (int r : rows) if (r >= 0 && r < static_cast<int>(outlinerIds_.size())) ids.push_back(outlinerIds_[r]);
                int caret = static_cast<int>(SendMessageW(outliner_, LB_GETCARETINDEX, 0, 0));
                int active = caret >= 0 && caret < static_cast<int>(outlinerIds_.size()) ? outlinerIds_[caret] : 0;
                apply(ctl_->setSelection(ids, active));
            } else if (code == LBN_DBLCLK) {
                command(ID_RENAME, 0, nullptr);
            }
            break;
        case ID_SHOWHIDE: apply(ctl_->toggleVisible()); break;
        case ID_RENAME:
            if (ctl_->selected) {
                if (auto name = promptText(host_.mainWindow(), "Rename", "Object name:", ctl_->nodeName(ctl_->selected)))
                    apply(ctl_->rename(*name));
            } else {
                setStatus(tr("Select an object first"));
            }
            break;
        case ID_COLOR:
            if (ctl_->selected) {
                auto m = ctl_->material();
                float rgb[3] = {m[0], m[1], m[2]};
                if (chooseColor(host_.mainWindow(), rgb)) apply(ctl_->setMaterialColor(rgb[0], rgb[1], rgb[2]));
            }
            break;
        case ID_INVERT: ctl_->brushInvert = isChecked(invert_); break;
        case ID_SYM: ctl_->symmetry = isChecked(symmetry_); break;
        default:
            if (id >= ID_XF0 && id < ID_XF0 + 9 && code == EN_KILLFOCUS) applyTransformFromFields();
            if (id >= ID_BRUSH0 && id < ID_BRUSH0 + 7) {
                ctl_->brush = id - ID_BRUSH0;
                setMode(Viewport3D::Mode::Sculpt);
            }
    }
    if (ctl_->shading != static_cast<int>(SendMessageW(shadingCombo_, CB_GETCURSEL, 0, 0)))
        SendMessageW(shadingCombo_, CB_SETCURSEL, ctl_->shading, 0);
}

void Editor3DView::showContextMenu(POINT screen) {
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
    if (ctl_->mode == Viewport3D::Mode::Sculpt) {
        for (int i = 0; i < 7; ++i) {
            CI c = item(Viewport3D::brushNames()[i], [this, i] { ctl_->brush = i; syncToolbar(); requestRender(); });
            c.radio = true;
            c.checked = ctl_->brush == i;
            items.push_back(c);
        }
        items.push_back(CI::sep());
        CI inv = item(N_("Invert (Ctrl)"), [this] { ctl_->brushInvert = !ctl_->brushInvert; syncToolbar(); });
        inv.checked = ctl_->brushInvert;
        items.push_back(inv);
        CI sym = item(N_("X Symmetry"), [this] { ctl_->symmetry = !ctl_->symmetry; syncToolbar(); });
        sym.checked = ctl_->symmetry;
        items.push_back(sym);
        items.push_back(CI::sep());
        items.push_back(item(N_("Object Mode"), [this] { setMode(Viewport3D::Mode::Object); }, L"Tab"));
    } else if (!ctl_->selection().empty()) {
        size_t count = ctl_->selection().size();
        items.push_back(item(N_("Duplicate"), [this] { apply(ctl_->duplicate()); }, L"Ctrl+D"));
        items.push_back(item(N_("Delete"), [this] { apply(ctl_->deleteSelected()); }, L"Del"));
        items.push_back(CI::sep());
        items.push_back(item(N_("Show/Hide"), [this] { apply(ctl_->toggleVisible()); }));
        items.push_back(item(N_("Rename..."), [this] { command(ID_RENAME, 0, nullptr); }, L"", count == 1));
        items.push_back(item(N_("Frame Selected"), [this] { apply(ctl_->frameSelected()); }, L"F"));
        items.push_back(CI::sep());
        items.push_back(item(N_("Subdivide"), [this] { command(ID_SUBDIV, 0, nullptr); }));
        items.push_back(item(N_("Smooth"), [this] { apply(ctl_->smooth()); }));
        items.push_back(item(N_("Colour..."), [this] { command(ID_COLOR, 0, nullptr); }));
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
        items.push_back(item(N_("Add Object"), nullptr, L"", false));
        for (int i = 0; i < 7; ++i)
            items.push_back(item(Viewport3D::primitiveNames()[i], [this, i] {
                apply(ctl_->addPrimitive(i));
                host_.log(format(tr("3D: added {kind} ({name})"),
                                 {{"kind", tr(Viewport3D::primitiveNames()[i])}, {"name", ctl_->nodeName(ctl_->selected)}}));
            }));
        items.push_back(item(N_("Import OBJ..."), [this] { importObj(); }));
        items.push_back(CI::sep());
        items.push_back(item(N_("Select All"), [this] { apply(ctl_->selectAll()); }, L"Ctrl+A", !ctl_->nodeIds().empty()));
        items.push_back(item(N_("Frame All"), [this] { apply(ctl_->frameAll()); }));
    }
    runContextMenu(hwnd_, screen, items);
}

bool Editor3DView::handle(UINT msg, WPARAM wp, LPARAM lp, LRESULT& result) {
    switch (msg) {
        case WM_CONTEXTMENU:
            if (reinterpret_cast<HWND>(wp) == outliner_) {
                POINT pt = {static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
                if (lp == -1) GetCursorPos(&pt);  // keyboard (Shift+F10 / menu key)
                int row = listRowAt(outliner_, pt);
                if (row >= 0 && row < static_cast<int>(outlinerIds_.size())) {
                    if (!ctl_->isSelected(outlinerIds_[row])) apply(ctl_->select(outlinerIds_[row]));
                } else if (!ctl_->selection().empty()) {
                    apply(ctl_->select(0));
                }
                showContextMenu(pt);
                result = 0;
                return true;
            }
            return false;
        case WM_COMMAND:
            command(LOWORD(wp), HIWORD(wp), reinterpret_cast<HWND>(lp));
            result = 0;
            return true;
        case WM_HSCROLL: {
            HWND tb = reinterpret_cast<HWND>(lp);
            int code = LOWORD(wp);
            int pos = static_cast<int>(SendMessageW(tb, TBM_GETPOS, 0, 0));
            wchar_t b[16];
            if (tb == radius_) { ctl_->brushRadiusPx = pos; setText(radiusValue_, std::to_wstring(pos)); }
            else if (tb == strength_) { ctl_->brushStrength = pos / 100.0f; swprintf(b, 16, L"%.2f", pos / 100.0); setText(strengthValue_, b); }
            for (int i = 0; i < 3; ++i)
                if (tb == mat_[i]) {
                    swprintf(b, 16, L"%.2f", pos / 100.0 * kMatMax[i]);
                    setText(matValues_[i], b);
                    if (code == TB_ENDTRACK || code == TB_THUMBPOSITION) {
                        float v[3];
                        for (int k = 0; k < 3; ++k) v[k] = SendMessageW(mat_[k], TBM_GETPOS, 0, 0) / 100.0f * kMatMax[k];
                        apply(ctl_->setMaterialParams(v[0], v[1], v[2]));
                        SendMessageW(shadingCombo_, CB_SETCURSEL, ctl_->shading, 0);
                    }
                }
            result = 0;
            return true;
        }
    }
    return false;
}

LRESULT CALLBACK Editor3DView::ViewProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    auto* v = reinterpret_cast<Editor3DView*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    // Only once CreateWindowEx has returned (viewMessage uses view_, which is null before that).
    if (v && v->ctl_ && v->view_ == h) return v->viewMessage(msg, wp, lp);
    return DefWindowProcW(h, msg, wp, lp);
}

LRESULT Editor3DView::viewMessage(UINT msg, WPARAM wp, LPARAM lp) {
    int x = static_cast<short>(LOWORD(lp)), y = static_cast<short>(HIWORD(lp));
    switch (msg) {
        case WM_ERASEBKGND: return 1;
        case WM_SIZE: ctl_->resize(LOWORD(lp), HIWORD(lp)); InvalidateRect(view_, nullptr, FALSE); return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(view_, &ps);
            RECT rc;
            GetClientRect(view_, &rc);
            ctl_->resize(rc.right, rc.bottom);
            if (needsRender(ctl_->width(), ctl_->height())) {
                ctl_->render(pixels_);
                rendered(ctl_->width(), ctl_->height());
            }
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
            HGDIOBJ old = SelectObject(mem, bmp);
            blitRgba(mem, pixels_.data(), ctl_->width(), ctl_->height());
            SetBkMode(mem, TRANSPARENT);
            SelectObject(mem, theme().small);
            SetTextColor(mem, RGB(200, 212, 200));
            std::wstring hud = W(ctl_->hudText());
            TextOutW(mem, 8, 6, hud.c_str(), static_cast<int>(hud.size()));
            if (ctl_->brushRingVisible()) {
                HPEN pen = CreatePen(PS_SOLID, 1, RGB(255, 140, 26));
                HGDIOBJ op = SelectObject(mem, pen);
                HGDIOBJ ob = SelectObject(mem, GetStockObject(HOLLOW_BRUSH));
                int r = ctl_->brushRadiusPx;
                Ellipse(mem, ctl_->hoverX() - r, ctl_->hoverY() - r, ctl_->hoverX() + r, ctl_->hoverY() + r);
                SelectObject(mem, op);
                SelectObject(mem, ob);
                DeleteObject(pen);
            }
            drawLocationReadout(mem, rc.right, ctl_->locationText());
            int box[4];
            if (ctl_->boxRect(box)) drawSelectionBox(mem, box);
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
            MouseButton b = msg == WM_LBUTTONDOWN ? MouseButton::Left : msg == WM_MBUTTONDOWN ? MouseButton::Middle : MouseButton::Right;
            apply(ctl_->mouseDown(b, x, y, currentMods()));
            return 0;
        }
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, view_, 0};
            TrackMouseEvent(&tme);
            bool down = (wp & (MK_LBUTTON | MK_MBUTTON | MK_RBUTTON)) != 0;
            Feedback fb = ctl_->mouseMove(x, y, currentMods(), down);
            if (down) fb.panels = false;  // panels refresh once on release, not on every drag event
            apply(fb);
            return 0;
        }
        case WM_MOUSELEAVE: apply(ctl_->mouseLeave()); return 0;
        case WM_LBUTTONUP:
        case WM_MBUTTONUP:
        case WM_RBUTTONUP: {
            ReleaseCapture();
            Feedback fb = ctl_->mouseUp(x, y);
            fb.panels = true;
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
        case WM_MOUSEWHEEL: apply(ctl_->wheel(GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1)); return 0;
        case WM_GETDLGCODE: return DLGC_WANTALLKEYS;
        case WM_KEYDOWN: {
            bool ctrl = GetKeyState(VK_CONTROL) < 0;
            switch (wp) {
                case 'F': apply(ctl_->frameSelected()); break;
                case VK_TAB:
                    setMode(ctl_->mode == Viewport3D::Mode::Object ? Viewport3D::Mode::Sculpt : Viewport3D::Mode::Object);
                    break;
                case VK_DELETE: apply(ctl_->deleteSelected()); break;
                case 'D': if (ctrl) apply(ctl_->duplicate()); break;
                case 'A': if (ctrl) apply(ctl_->selectAll()); else return DefWindowProcW(view_, msg, wp, lp); break;
                case VK_OEM_4: apply(ctl_->resizeBrush(0.85f)); syncToolbar(); break;
                case VK_OEM_6: apply(ctl_->resizeBrush(1.18f)); syncToolbar(); break;
                default: return DefWindowProcW(view_, msg, wp, lp);
            }
            return 0;
        }
    }
    return DefWindowProcW(view_, msg, wp, lp);
}

}  // namespace ui
}  // namespace haba
