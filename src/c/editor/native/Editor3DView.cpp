// Editor3DView.cpp - 3D modeling / sculpting / animation workspace (native toolkit).
#include "Views.h"
#include "I18n.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace haba {
namespace ui {

namespace {
const float kMatMax[3] = {1.0f, 1.0f, 4.0f};

std::string fixed2(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", v);
    return b;
}
}  // namespace

Editor3DView::Editor3DView(Widget* parent, std::unique_ptr<Session> s, Host& host) : GraphicsView(parent, std::move(s), host) {
    ctl_ = std::make_unique<Viewport3D>(*session_);
    // ---- toolbar
    modeObj_ = new Button(this, T("Object"), Button::Toggle);
    modeSculpt_ = new Button(this, T("Sculpt"), Button::Toggle);
    addBtn_ = new Button(this, T("Add \xE2\x96\xBE"));
    auto* dup = new Button(this, T("Duplicate"));
    auto* del = new Button(this, T("Delete"));
    auto* subdiv = new Button(this, T("Subdivide"));
    auto* smooth = new Button(this, T("Smooth"));
    auto* frame = new Button(this, T("Frame"));
    toolbar_ = {modeObj_, modeSculpt_, addBtn_, dup, del, subdiv, smooth, frame, new Label(this, T("Shading"))};
    modeObj_->onClick = [this] { setMode(Viewport3D::Mode::Object); };
    modeSculpt_->onClick = [this] { setMode(Viewport3D::Mode::Sculpt); };
    addBtn_->onClick = [this] { showAddMenu(); };
    dup->onClick = [this] { apply(ctl_->duplicate()); };
    del->onClick = [this] { apply(ctl_->deleteSelected()); };
    subdiv->onClick = [this] { subdivide(); };
    smooth->onClick = [this] { apply(ctl_->smooth()); };
    frame->onClick = [this] { apply(ctl_->frameSelected()); };
    std::vector<std::string> shading;
    for (auto n : Viewport3D::shadingNames()) shading.push_back(T(n));
    shadingCombo_ = new ComboBox(this, shading);
    shadingCombo_->onChange = [this](int i) { ctl_->shading = i; requestRender(); };
    wire_ = new Button(this, T("Wire"), Button::Check);
    wire_->onClick = [this] { ctl_->wireframe = wire_->checked(); requestRender(); };
    grid_ = new Button(this, T("Grid"), Button::Check);
    grid_->onClick = [this] { ctl_->grid = grid_->checked(); requestRender(); };
    render_ = new Button(this, T("Render\xE2\x80\xA6"), Button::Push, "accent");
    render_->onClick = [this] { renderImage(); };

    // ---- viewport
    view_ = new Canvas(this);
    view_->focusable = true;
    view_->cursorShape = Cursor::Cross;
    view_->onPaint = [this](Painter& p) {
        int w = view_->width(), h = view_->height();
        ctl_->resize(w, h);
        blitViewport(p, w, h, [this](std::vector<uint8_t>& px) { ctl_->render(px); });
        p.text(8, 6, ctl_->hudText(), 0xC8D4C8, uiFont(-2));
        drawLocationReadout(p, w, ctl_->locationText());
        int box[4];
        if (ctl_->boxRect(box)) drawSelectionBox(p, box);
        if (ctl_->brushRingVisible()) {
            int r = ctl_->brushRadiusPx;
            p.ellipse(Rect(ctl_->hoverX() - r, ctl_->hoverY() - r, 2 * r, 2 * r), 0xFF8C1A);
        }
        if (view_->hasFocus()) p.frame(Rect(0, 0, w, h), themeColor("select_bg"));
    };
    view_->onMouseDown = [this](const MouseEvent& e) {
        apply(ctl_->mouseDown(e.button, e.x, e.y, e.mods));
        return true;
    };
    view_->onMouseMove = [this](const MouseEvent& e) {
        Feedback fb = ctl_->mouseMove(e.x, e.y, e.mods, e.buttonDown);
        if (e.buttonDown) fb.panels = false;  // panels refresh once on release, not on every drag event
        apply(fb);
        return true;
    };
    view_->onMouseUp = [this](const MouseEvent& e) {
        Feedback fb = ctl_->mouseUp(e.x, e.y);
        fb.panels = true;
        apply(fb);
        if (fb.contextMenu) {
            Rect g = view_->globalRect();
            showContextMenu(g.x + fb.menuX, g.y + fb.menuY);
        }
        return true;
    };
    view_->onLeave = [this] { apply(ctl_->mouseLeave()); };
    view_->onWheel = [this](int steps, int, int, Mods) { apply(ctl_->wheel(steps > 0 ? 1 : -1)); return true; };
    view_->onKey = [this](int k, Mods m) { return viewKey(k, m); };

    // ---- side panel
    makeSidePanel([this](int y0, int w) { return layoutSide(y0, w); });
    Widget* p = side_->content();
    outlinerBox_ = new GroupBox(p, T("Outliner"));
    outliner_ = new ListBox(p);
    outliner_->multiSelect = true;  // Ctrl+click / Shift+click select several objects
    outliner_->onSelectionChanged = [this](const std::vector<int>& rows, int current) {
        std::vector<int> ids;
        for (int r : rows) if (r >= 0 && r < static_cast<int>(outlinerIds_.size())) ids.push_back(outlinerIds_[r]);
        int active = current >= 0 && current < static_cast<int>(outlinerIds_.size()) ? outlinerIds_[current] : 0;
        apply(ctl_->setSelection(ids, active));
    };
    outliner_->onContextMenu = [this](int row, int x, int y) {
        if (row < 0 && !ctl_->selection().empty()) apply(ctl_->select(0));
        showContextMenu(x, y);
    };
    outliner_->onActivate = [this](int) { rename(); };
    showHide_ = new Button(p, T("Show/Hide"));
    showHide_->onClick = [this] { apply(ctl_->toggleVisible()); };
    rename_ = new Button(p, T("Rename"));
    rename_->onClick = [this] { rename(); };
    stats_ = new Label(p, "", "secondary");
    xfBox_ = new GroupBox(p, T("Transform"));
    const char* rows[3] = {N_("Location"), N_("Rotation"), N_("Scale")};
    for (int i = 0; i < 3; ++i) xfLabels_[i] = new Label(p, T(rows[i]));
    for (int i = 0; i < 9; ++i) xf_[i] = enterEdit(p, [this] { applyTransformFromFields(); });
    xfHint_ = new Label(p, T("X / Y / Z \xE2\x80\x94 Enter applies"), "muted");
    matBox_ = new GroupBox(p, T("Material"));
    colorLabel_ = new Label(p, T("Base colour"));
    color_ = new Button(p, "", Button::Swatch);
    color_->onClick = [this] { pickColor(); };
    const char* mats[3] = {N_("Roughness"), N_("Metallic"), N_("Emission")};
    for (int i = 0; i < 3; ++i) {
        matLabels_[i] = new Label(p, T(mats[i]));
        mat_[i] = new Slider(p, 0, 100);
        matValues_[i] = new Label(p, "0");
        mat_[i]->onChange = [this, i](int v, bool final) {
            matValues_[i]->setText(fixed2(v / 100.0 * kMatMax[i]));
            if (final) materialChanged(true);
        };
    }
    brushBox_ = new GroupBox(p, T("Sculpt Brush"));
    for (int i = 0; i < 7; ++i) {
        brushes_[i] = new Button(p, T(Viewport3D::brushNames()[i]), Button::Toggle);
        brushes_[i]->onClick = [this, i] {
            ctl_->brush = i;
            setMode(Viewport3D::Mode::Sculpt);
        };
    }
    radiusLabel_ = new Label(p, T("Radius px"));
    radius_ = new Slider(p, 4, 300);
    radiusValue_ = new Label(p, "");
    radius_->onChange = [this](int v, bool) { ctl_->brushRadiusPx = v; radiusValue_->setText(std::to_string(v)); };
    strengthLabel_ = new Label(p, T("Strength"));
    strength_ = new Slider(p, 1, 100);
    strengthValue_ = new Label(p, "");
    strength_->onChange = [this](int v, bool) { ctl_->brushStrength = v / 100.0f; strengthValue_->setText(fixed2(v / 100.0)); };
    invert_ = new Button(p, T("Invert (Ctrl)"), Button::Check);
    invert_->onClick = [this] { ctl_->brushInvert = invert_->checked(); };
    symmetry_ = new Button(p, T("X Symmetry"), Button::Check);
    symmetry_->onClick = [this] { ctl_->symmetry = symmetry_->checked(); };
    hint_ = new Label(p, T("MMB/RMB orbit \xC2\xB7 Shift pan \xC2\xB7 wheel zoom\nF frame \xC2\xB7 Tab mode \xC2\xB7 [ ] brush size"), "muted");
    hint_->wrap = true;

    // ---- timeline
    if (session_->animated()) {
        TimelineView::Callbacks cb;
        cb.onFrame = [this](int f) { session_->frame = static_cast<float>(f); onFrameChanged(); };
        cb.onKey = [this](float f) { ctl_->keyInterp = timeline_->interpolation(); apply(ctl_->keySelected(f)); };
        cb.onDeleteKey = [this](float f) { apply(ctl_->deleteKey(f)); };
        cb.keyFrames = [this] { return ctl_->keyFrames(); };
        cb.onRangeChanged = [this] { host_.documentStateChanged(); };
        timeline_ = new TimelineView(this, *session_, cb,
                                     {{T("\xE2\x97\x86 Camera"), [this] {
                                           ctl_->keyInterp = timeline_->interpolation();
                                           apply(ctl_->keyCamera(static_cast<float>(timeline_->frame())));
                                       }}});
    }
    syncToolbar();
    refreshPanels();
    apply(ctl_->setMode(Viewport3D::Mode::Object));
}

void Editor3DView::syncToolbar() {
    modeObj_->setChecked(ctl_->mode == Viewport3D::Mode::Object);
    modeSculpt_->setChecked(ctl_->mode == Viewport3D::Mode::Sculpt);
    shadingCombo_->setCurrent(ctl_->shading);
    wire_->setChecked(ctl_->wireframe);
    grid_->setChecked(ctl_->grid);
    for (int i = 0; i < 7; ++i) brushes_[i]->setChecked(ctl_->brush == i);
    radius_->setValue(ctl_->brushRadiusPx);
    strength_->setValue(static_cast<int>(std::lround(ctl_->brushStrength * 100)));
    radiusValue_->setText(std::to_string(ctl_->brushRadiusPx));
    strengthValue_->setText(fixed2(ctl_->brushStrength));
    invert_->setChecked(ctl_->brushInvert);
    symmetry_->setChecked(ctl_->symmetry);
}

void Editor3DView::layout() {
    int w = width(), h = height();
    int x = 6, y = 6, bh = 28;
    // Widths follow the (translated) text so no language gets clipped.
    for (size_t i = 0; i < toolbar_.size(); ++i) {
        bool isLabel = i == toolbar_.size() - 1;
        int wdt = isLabel ? static_cast<Label*>(toolbar_[i])->preferredWidth() + 2 : std::max(64, static_cast<Button*>(toolbar_[i])->preferredWidth());
        move(toolbar_[i], x, isLabel ? y + 5 : y, wdt, isLabel ? 20 : bh);
        x += wdt + (i == 1 || i == 2 || i == 7 ? 10 : 2);
    }
    move(shadingCombo_, x, y + 2, 110, 24); x += 118;
    int cw = wire_->preferredWidth();
    move(wire_, x, y + 4, cw, 20); x += cw + 6;
    move(grid_, x, y + 4, grid_->preferredWidth(), 20);
    int rw = std::max(114, render_->preferredWidth());
    move(render_, w - rw - 6, y, rw, bh);
    int statusH = 22, tlH = timeline_ ? timeline_->preferredHeight() : 0;
    move(status_, 0, h - statusH, w, statusH);
    if (timeline_) move(timeline_, 4, h - statusH - tlH - 2, w - 8, tlH);
    int top = y + bh + 6, sideW = 296;
    int bottom = h - statusH - tlH - 6;
    move(view_, 4, top, w - sideW - 12, bottom - top);
    move(side_, w - sideW - 4, top, sideW, bottom - top);
    requestRender();
}

int Editor3DView::layoutSide(int y0, int w) {
    int x = 8, cw = w - 16, y = y0 + 4;
    // Outliner
    move(outlinerBox_, 2, y, w - 4, 222); y += 22;
    move(outliner_, x, y, cw, 124); y += 130;
    move(showHide_, x, y, (cw - 6) / 2, 26);
    move(rename_, x + (cw + 6) / 2, y, (cw - 6) / 2, 26); y += 32;
    move(stats_, x, y, cw, 20); y += 34;
    // Transform
    move(xfBox_, 2, y, w - 4, 134); y += 24;
    int lw = 78, ew = (cw - lw - 8) / 3;
    for (int r = 0; r < 3; ++r) {
        move(xfLabels_[r], x, y + 3, lw, 20);
        for (int k = 0; k < 3; ++k) move(xf_[r * 3 + k], x + lw + k * (ew + 4), y, ew, 24);
        y += 28;
    }
    move(xfHint_, x + lw, y, cw - lw, 18); y += 32;
    // Material
    move(matBox_, 2, y, w - 4, 152); y += 24;
    move(colorLabel_, x, y + 5, 110, 20);
    move(color_, x + 114, y, 70, 28); y += 34;
    for (int i = 0; i < 3; ++i) {
        move(matLabels_[i], x, y + 3, 90, 20);
        move(mat_[i], x + 92, y, cw - 92 - 42, 24);
        move(matValues_[i], x + cw - 40, y + 3, 40, 20);
        y += 28;
    }
    y += 14;
    // Brush
    move(brushBox_, 2, y, w - 4, 222); y += 24;
    int bw = (cw - 8) / 3;
    for (int i = 0; i < 7; ++i) move(brushes_[i], x + (i % 3) * (bw + 4), y + (i / 3) * 30, bw, 26);
    y += 92;
    move(radiusLabel_, x, y + 3, 90, 20);
    move(radius_, x + 92, y, cw - 92 - 42, 24);
    move(radiusValue_, x + cw - 40, y + 3, 40, 20); y += 28;
    move(strengthLabel_, x, y + 3, 90, 20);
    move(strength_, x + 92, y, cw - 92 - 42, 24);
    move(strengthValue_, x + cw - 40, y + 3, 40, 20); y += 30;
    move(invert_, x, y, cw / 2, 22);
    move(symmetry_, x + cw / 2, y, cw / 2, 22); y += 36;
    int hh = hint_->heightForWidth(cw);  // 2-3 wrapped lines depending on the language
    move(hint_, x, y, cw, hh); y += hh + 8;
    return y - y0;
}

void Editor3DView::refreshPanels() {
    auto ids = ctl_->nodeIds();
    if (std::find(ids.begin(), ids.end(), ctl_->selected) == ids.end()) ctl_->selected = 0;
    outlinerIds_ = ids;
    std::vector<std::string> names;
    int current = -1;
    for (size_t i = 0; i < ids.size(); ++i) {
        std::string name = ctl_->nodeName(ids[i]);
        if (!ctl_->nodeVisible(ids[i])) name += "  " + T("(hidden)");
        names.push_back(name);
        if (ids[i] == ctl_->selected) current = static_cast<int>(i);
    }
    outliner_->setItems(names);
    std::vector<int> rows;
    for (int id : ctl_->selection())
        for (size_t i = 0; i < ids.size(); ++i) if (ids[i] == id) rows.push_back(static_cast<int>(i));
    outliner_->setSelectedRows(rows, current);
    bool sel = ctl_->selected != 0;
    if (sel) {
        auto xf = ctl_->displayedTransform();
        for (int i = 0; i < 9; ++i) if (!xf_[i]->hasFocus()) xf_[i]->setText(fmtFloat(xf[i]));
        auto m = ctl_->material();
        color_->setSwatch(toColor(m[0], m[1], m[2]));
        for (int i = 0; i < 3; ++i) {
            mat_[i]->setValue(static_cast<int>(std::lround(m[4 + i] / kMatMax[i] * 100)));
            matValues_[i]->setText(fixed2(m[4 + i]));
        }
        auto st = ctl_->meshStats();
        auto fmtN = [](int v) {
            std::string s = std::to_string(v), o;
            for (size_t i = 0; i < s.size(); ++i) { if (i && (s.size() - i) % 3 == 0) o += ','; o += s[i]; }
            return o;
        };
        size_t count = ctl_->selection().size();
        if (count > 1) stats_->setText(format(tr("{count} objects selected"), {{"count", std::to_string(count)}}));
        else stats_->setText(format(tr("{vertices} vertices \xC2\xB7 {triangles} triangles"),
                                    {{"vertices", fmtN(st.first)}, {"triangles", fmtN(st.second)}}));
    } else {
        for (auto e : xf_) e->setText("");
        color_->setSwatch(0xcccccc);
        stats_->setText(format(tr("{count} object(s)"), {{"count", std::to_string(ids.size())}}));
    }
    for (auto e : xf_) e->setEnabled(sel);
    color_->setEnabled(sel);
    for (auto t : mat_) t->setEnabled(sel);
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
    std::array<float, 9> nv = ctl_->displayedTransform();
    for (int i = 0; i < 9; ++i)
        if (auto v = parseFloat(xf_[i]->text())) nv[i] = *v;
    if (timeline_) ctl_->keyInterp = timeline_->interpolation();
    apply(ctl_->applyTransform(nv));
}

void Editor3DView::materialChanged(bool) {
    float v[3];
    for (int k = 0; k < 3; ++k) v[k] = mat_[k]->value() / 100.0f * kMatMax[k];
    apply(ctl_->setMaterialParams(v[0], v[1], v[2]));
    shadingCombo_->setCurrent(ctl_->shading);
}

void Editor3DView::showAddMenu() {
    std::vector<MenuItem> items;
    for (int i = 0; i < 7; ++i) {
        MenuItem it;
        it.label = T(Viewport3D::primitiveNames()[i]);
        it.action = [this, i] {
            Feedback fb = ctl_->addPrimitive(i);
            apply(fb);
            host_.log(format(tr("3D: added {kind} ({name})"),
                             {{"kind", tr(Viewport3D::primitiveNames()[i])}, {"name", ctl_->nodeName(ctl_->selected)}}));
        };
        items.push_back(it);
    }
    MenuItem sep;
    sep.separator = true;
    items.push_back(sep);
    MenuItem imp;
    imp.label = T("Import OBJ...");
    imp.action = [this] { Application::instance().post([this] { importObj(); }); };
    items.push_back(imp);
    Rect g = addBtn_->globalRect();
    popupMenu(window(), g.x, g.bottom(), items);
}

void Editor3DView::subdivide() {
    int tris = ctl_->subdivideResultTriangles();
    if (ctl_->selected && tris > 1500000) {
        if (message(host_.mainWindow(), "Subdivide",
                    format(tr("This produces {count} triangles and may slow the viewport. Continue?"), {{"count", std::to_string(tris)}}),
                    Buttons::YesNo, Icon::Question) != Answer::Yes)
            return;
    }
    apply(ctl_->subdivide());
}

void Editor3DView::rename() {
    if (!ctl_->selected) { setStatus(tr("Select an object first")); return; }
    if (auto name = promptText(host_.mainWindow(), "Rename", "Object name:", ctl_->nodeName(ctl_->selected))) apply(ctl_->rename(*name));
}

void Editor3DView::pickColor() {
    if (!ctl_->selected) return;
    auto m = ctl_->material();
    float rgb[3] = {m[0], m[1], m[2]};
    if (chooseColor(host_.mainWindow(), rgb)) apply(ctl_->setMaterialColor(rgb[0], rgb[1], rgb[2]));
}

void Editor3DView::importObj() {
    auto path = openFile(host_.mainWindow(), {{N_("Wavefront OBJ"), "*.obj"}, {N_("All Files"), "*"}});
    if (!path) return;
    Feedback fb = ctl_->importObj(*path);
    apply(fb);
    if (fb.dirty) host_.log(format(tr("Imported {name}"), {{"name", *path}}));
    else if (!fb.status.empty()) message(host_.mainWindow(), "Import OBJ", fb.status, Buttons::Ok, Icon::Error);
}

void Editor3DView::exportObj() {
    auto path = saveFile(host_.mainWindow(), {{N_("Wavefront OBJ"), "*.obj"}, {N_("All Files"), "*"}}, "obj");
    if (!path) return;
    Feedback fb = ctl_->exportObj(*path);
    apply(fb);
    host_.log(fb.status);
}

// ------------------------------------------------------------------ right-click menus
namespace {
MenuItem menuItem(const std::string& label, std::function<void()> fn, const std::string& accel = "", bool enabled = true) {
    MenuItem it;
    it.label = label;
    it.shortcut = accel;
    it.action = std::move(fn);
    it.enabled = enabled;
    return it;
}
MenuItem menuSeparator() {
    MenuItem it;
    it.separator = true;
    return it;
}
}  // namespace

std::vector<MenuItem> Editor3DView::objectMenu() {
    // Actions are posted: they may open dialogs, which must not run inside the popup's own event.
    auto later = [](std::function<void()> fn) { return [fn] { Application::instance().post(fn); }; };
    size_t count = ctl_->selection().size();
    std::vector<MenuItem> items;
    items.push_back(menuItem(T("Duplicate"), later([this] { apply(ctl_->duplicate()); }), "Ctrl+D"));
    items.push_back(menuItem(T("Delete"), later([this] { apply(ctl_->deleteSelected()); }), "Del"));
    items.push_back(menuSeparator());
    items.push_back(menuItem(T("Show/Hide"), later([this] { apply(ctl_->toggleVisible()); })));
    items.push_back(menuItem(T("Rename..."), later([this] { rename(); }), "", count == 1));
    items.push_back(menuItem(T("Frame Selected"), later([this] { apply(ctl_->frameSelected()); }), "F"));
    items.push_back(menuSeparator());
    items.push_back(menuItem(T("Subdivide"), later([this] { subdivide(); })));
    items.push_back(menuItem(T("Smooth"), later([this] { apply(ctl_->smooth()); })));
    items.push_back(menuItem(T("Colour..."), later([this] { pickColor(); })));
    if (session_->animated()) {
        items.push_back(menuSeparator());
        items.push_back(menuItem(T("Key Selection"), later([this] {
            ctl_->keyInterp = timeline_ ? timeline_->interpolation() : ctl_->keyInterp;
            apply(ctl_->keySelected(session_->frame));
        })));
        items.push_back(menuItem(T("Delete Keys Here"), later([this] { apply(ctl_->deleteKey(session_->frame)); })));
    }
    items.push_back(menuSeparator());
    items.push_back(menuItem(T("Select All"), later([this] { apply(ctl_->selectAll()); }), "Ctrl+A"));
    items.push_back(menuItem(T("Select None"), later([this] { apply(ctl_->select(0)); })));
    return items;
}

std::vector<MenuItem> Editor3DView::sceneMenu() {
    auto later = [](std::function<void()> fn) { return [fn] { Application::instance().post(fn); }; };
    std::vector<MenuItem> items;
    MenuItem header = menuItem(T("Add Object"), nullptr, "", false);
    items.push_back(header);
    for (int i = 0; i < 7; ++i)
        items.push_back(menuItem("    " + T(Viewport3D::primitiveNames()[i]), later([this, i] {
            apply(ctl_->addPrimitive(i));
            host_.log(format(tr("3D: added {kind} ({name})"),
                             {{"kind", tr(Viewport3D::primitiveNames()[i])}, {"name", ctl_->nodeName(ctl_->selected)}}));
        })));
    items.push_back(menuItem(T("Import OBJ..."), later([this] { importObj(); })));
    items.push_back(menuSeparator());
    items.push_back(menuItem(T("Select All"), later([this] { apply(ctl_->selectAll()); }), "Ctrl+A",
                             !ctl_->nodeIds().empty()));
    items.push_back(menuItem(T("Frame All"), later([this] { apply(ctl_->frameAll()); })));
    return items;
}

std::vector<MenuItem> Editor3DView::sculptMenu() {
    std::vector<MenuItem> items;
    for (int i = 0; i < 7; ++i) {
        MenuItem it = menuItem(T(Viewport3D::brushNames()[i]), [this, i] { ctl_->brush = i; syncToolbar(); requestRender(); });
        it.radio = true;
        it.checked = [this, i] { return ctl_->brush == i; };
        items.push_back(it);
    }
    items.push_back(menuSeparator());
    MenuItem inv = menuItem(T("Invert (Ctrl)"), [this] { ctl_->brushInvert = !ctl_->brushInvert; syncToolbar(); });
    inv.checked = [this] { return ctl_->brushInvert; };
    items.push_back(inv);
    MenuItem sym = menuItem(T("X Symmetry"), [this] { ctl_->symmetry = !ctl_->symmetry; syncToolbar(); });
    sym.checked = [this] { return ctl_->symmetry; };
    items.push_back(sym);
    items.push_back(menuSeparator());
    items.push_back(menuItem(T("Object Mode"), [this] { setMode(Viewport3D::Mode::Object); }, "Tab"));
    return items;
}

void Editor3DView::showContextMenu(int x, int y) {
    std::vector<MenuItem> items;
    if (ctl_->mode == Viewport3D::Mode::Sculpt) items = sculptMenu();
    else if (!ctl_->selection().empty()) items = objectMenu();
    else items = sceneMenu();
    popupMenu(window(), x, y, items);
}

bool Editor3DView::viewKey(int k, Mods m) {
    if (m.ctrl) {
        if (k == 'D') { apply(ctl_->duplicate()); return true; }
        if (k == 'A') { apply(ctl_->selectAll()); return true; }
        return false;
    }
    switch (k) {
        case 'F': apply(ctl_->frameSelected()); return true;
        case KeyTab: setMode(ctl_->mode == Viewport3D::Mode::Object ? Viewport3D::Mode::Sculpt : Viewport3D::Mode::Object); return true;
        case KeyDelete: apply(ctl_->deleteSelected()); return true;
        case '[': apply(ctl_->resizeBrush(0.85f)); syncToolbar(); return true;
        case ']': apply(ctl_->resizeBrush(1.18f)); syncToolbar(); return true;
        default: return false;
    }
}

}  // namespace ui
}  // namespace haba
