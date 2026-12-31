// Editor2DView.cpp - 2D drawing / animation workspace (native toolkit).
#include "Views.h"
#include "I18n.h"
#include <algorithm>
#include <cmath>

namespace haba {
namespace ui {

Editor2DView::Editor2DView(Widget* parent, std::unique_ptr<Session> s, Host& host) : GraphicsView(parent, std::move(s), host) {
    ctl_ = std::make_unique<Canvas2DEditor>(*session_);
    for (int i = 0; i < 6; ++i) {
        tools_[i] = new Button(this, T(Canvas2DEditor::toolNames()[i]), Button::Toggle);
        tools_[i]->onClick = [this, i] {
            apply(ctl_->setTool(static_cast<Canvas2DEditor::Tool>(i)));
            syncToolbar();
        };
    }
    fillLabel_ = new Label(this, T("Fill"));
    fill_ = new Button(this, "", Button::Swatch);
    fill_->onClick = [this] { pickStyleColor(true); };
    noFill_ = new Button(this, T("none"), Button::Check);
    strokeLabel_ = new Label(this, T("Stroke"));
    stroke_ = new Button(this, "", Button::Swatch);
    stroke_->onClick = [this] { pickStyleColor(false); };
    noStroke_ = new Button(this, T("none"), Button::Check);
    auto styleChanged = [this] { readToolbarStyle(); apply(ctl_->applyStyleToSelection()); };
    noFill_->onClick = styleChanged;
    noStroke_->onClick = styleChanged;
    width_ = enterEdit(this, styleChanged);
    opacityLabel_ = new Label(this, T("Opacity"));
    opacity_ = new Slider(this, 0, 100);
    opacity_->onChange = [this](int, bool final) {
        if (!final) return;
        readToolbarStyle();
        apply(ctl_->applyStyleToSelection());
    };
    zoom100_ = new Button(this, "100%");
    zoom100_->onClick = [this] { apply(ctl_->setZoom(1.0f, view_->width() / 2.0f, view_->height() / 2.0f)); };
    fit_ = new Button(this, T("Fit"));
    fit_->onClick = [this] { ctl_->fit(); requestRender(); };
    render_ = new Button(this, T("Render\xE2\x80\xA6"), Button::Push, "accent");
    render_->onClick = [this] { renderImage(); };

    // ---- viewport
    view_ = new Canvas(this);
    view_->focusable = true;
    view_->cursorShape = Cursor::Cross;
    view_->onPaint = [this](Painter& p) {
        int w = view_->width(), h = view_->height();
        ctl_->resize(w, h);
        if (!fitted_ && w > 50) { ctl_->fit(); fitted_ = true; renderPending_ = true; }
        ctl_->playing = timeline_ && timeline_->playing();
        blitViewport(p, w, h, [this](std::vector<uint8_t>& px) { ctl_->render(px); });
        paintOverlay(p);
        drawLocationReadout(p, w, ctl_->locationText());
        int box[4];
        if (ctl_->boxRect(box)) drawSelectionBox(p, box);
        if (view_->hasFocus()) p.frame(Rect(0, 0, w, h), themeColor("select_bg"));
    };
    view_->onMouseDown = [this](const MouseEvent& e) {
        if (e.button == MouseButton::Left && e.clicks == 2) { apply(ctl_->doubleClick()); return true; }
        Mods m;
        m.shift = e.mods.shift;
        apply(ctl_->mouseDown(e.button, e.x, e.y, m));
        return true;
    };
    view_->onMouseMove = [this](const MouseEvent& e) {
        Feedback fb = ctl_->mouseMove(e.x, e.y, e.buttonDown);
        if (e.buttonDown) fb.panels = false;
        apply(fb);
        return true;
    };
    view_->onMouseUp = [this](const MouseEvent& e) {
        Feedback fb = ctl_->mouseUp(e.x, e.y);
        apply(fb);
        if (fb.contextMenu) {
            Rect g = view_->globalRect();
            showContextMenu(g.x + fb.menuX, g.y + fb.menuY);
        }
        return true;
    };
    view_->onLeave = [this] { apply(ctl_->mouseLeave()); };
    view_->onWheel = [this](int steps, int x, int y, Mods) { apply(ctl_->wheel(x, y, steps > 0 ? 1 : -1)); return true; };
    view_->onKey = [this](int k, Mods m) { return viewKey(k, m); };

    // ---- side panel
    makeSidePanel([this](int y0, int w) { return layoutSide(y0, w); });
    Widget* p = side_->content();
    layersBox_ = new GroupBox(p, T("Layers (top first)"));
    layers_ = new ListBox(p);
    layers_->onSelect = [this](int i) {
        if (i >= 0 && i < static_cast<int>(layerIds_.size())) ctl_->activeLayer = layerIds_[i];
    };
    layers_->onActivate = [this](int) { renameLayer(); };
    layers_->onContextMenu = [this](int, int x, int y) { showLayerMenu(x, y); };
    const char* lb[4] = {"+", "\xE2\x88\x92", nullptr, nullptr};
    for (int i = 0; i < 4; ++i) layerBtns_[i] = new Button(p, lb[i] ? lb[i] : (i == 2 ? T("Show/Hide") : T("Lock")));
    layerBtns_[0]->onClick = [this] { apply(ctl_->addLayer()); };
    layerBtns_[1]->onClick = [this] { deleteLayerConfirmed(); };
    layerBtns_[2]->onClick = [this] { apply(ctl_->toggleLayerVisible()); };
    layerBtns_[3]->onClick = [this] { apply(ctl_->toggleLayerLock()); };
    shapeBox_ = new GroupBox(p, T("Shape"));
    shapeLabel_ = new Label(p, T("No selection"), "secondary");
    const char* rows[5] = {N_("Offset X"), N_("Offset Y"), N_("Rotation\xC2\xB0"), N_("Scale X"), N_("Scale Y")};
    for (int i = 0; i < 5; ++i) {
        xfLabels_[i] = new Label(p, T(rows[i]));
        xf_[i] = enterEdit(p, [this] {
            if (!ctl_->selected) return;
            auto t = ctl_->displayedTransform();
            for (int k = 0; k < 5; ++k) if (auto v = parseFloat(xf_[k]->text())) t[k] = *v;
            if (timeline_) ctl_->keyInterp = timeline_->interpolation();
            apply(ctl_->applyTransform(t));
        });
    }
    const char* sb[4] = {N_("Raise"), N_("Lower"), N_("Duplicate"), N_("Delete")};
    for (int i = 0; i < 4; ++i) shapeBtns_[i] = new Button(p, T(sb[i]));
    shapeBtns_[0]->onClick = [this] { apply(ctl_->reorder(1)); };
    shapeBtns_[1]->onClick = [this] { apply(ctl_->reorder(-1)); };
    shapeBtns_[2]->onClick = [this] { apply(ctl_->duplicate()); };
    shapeBtns_[3]->onClick = [this] { apply(ctl_->deleteSelected()); };
    canvasBox_ = new GroupBox(p, T("Canvas"));
    auto applyCanvas = [this] {
        auto cw = parseFloat(canvasW_->text()), ch = parseFloat(canvasH_->text());
        if (cw && ch) apply(ctl_->setCanvasSize(static_cast<int>(*cw), static_cast<int>(*ch)));
    };
    canvasW_ = enterEdit(p, applyCanvas);
    canvasX_ = new Label(p, "\xC3\x97");
    canvasH_ = enterEdit(p, applyCanvas);
    canvasApply_ = new Button(p, T("Apply"));
    canvasApply_->onClick = applyCanvas;
    bg_ = new Button(p, T("BG"), Button::Swatch);
    bg_->onClick = [this] {
        auto c = ctl_->canvasInfo();
        float rgb[3] = {c[2], c[3], c[4]};
        if (chooseColor(host_.mainWindow(), rgb)) apply(ctl_->setBackground(rgb[0], rgb[1], rgb[2]));
    };
    hint_ = new Label(p, T("Wheel zoom \xC2\xB7 MMB/RMB/Shift drag pan\nArrows nudge \xC2\xB7 Del delete \xC2\xB7 Ctrl+D duplicate"), "muted");
    hint_->wrap = true;

    if (session_->animated()) {
        TimelineView::Callbacks cb;
        cb.onFrame = [this](int f) { session_->frame = static_cast<float>(f); onFrameChanged(); };
        cb.onKey = [this](float f) { ctl_->keyInterp = timeline_->interpolation(); apply(ctl_->keySelected(f)); };
        cb.onDeleteKey = [this](float f) { apply(ctl_->deleteKey(f)); };
        cb.keyFrames = [this] { return ctl_->keyFrames(); };
        cb.onRangeChanged = [this] { host_.documentStateChanged(); };
        timeline_ = new TimelineView(this, *session_, cb, {}, 30);
        onion_ = new Button(timeline_, T("Onion skin"), Button::Check);
        onion_->setChecked(ctl_->onion);
        onion_->onClick = [this] { ctl_->onion = onion_->checked(); requestRender(); };
        auto onionRange = [this] {
            if (auto b = parseFloat(onionBefore_->text())) ctl_->onionBefore = std::max(0, std::min(8, static_cast<int>(*b)));
            if (auto a = parseFloat(onionAfter_->text())) ctl_->onionAfter = std::max(0, std::min(8, static_cast<int>(*a)));
            onionBefore_->setText(std::to_string(ctl_->onionBefore));
            onionAfter_->setText(std::to_string(ctl_->onionAfter));
            requestRender();
        };
        onionBefore_ = enterEdit(timeline_, onionRange);
        onionBeforeLabel_ = new Label(timeline_, T("before"));
        onionAfter_ = enterEdit(timeline_, onionRange);
        onionAfterLabel_ = new Label(timeline_, T("after"));
        onionBefore_->setText(std::to_string(ctl_->onionBefore));
        onionAfter_->setText(std::to_string(ctl_->onionAfter));
        timeline_->layoutExtraRow = [this](int x, int y, int) {
            int ow = std::max(130, onion_->preferredWidth());
            move(onion_, x, y, ow, 22);
            x += ow + 6;
            move(onionBefore_, x, y, 36, 24);
            int bw = onionBeforeLabel_->preferredWidth();
            move(onionBeforeLabel_, x + 40, y + 3, bw, 20);
            x += 44 + bw + 10;
            move(onionAfter_, x, y, 36, 24);
            move(onionAfterLabel_, x + 40, y + 3, onionAfterLabel_->preferredWidth(), 20);
        };
    }
    syncToolbar();
    refreshPanels();
    apply(ctl_->setTool(ctl_->tool));
}

void Editor2DView::syncToolbar() {
    for (int i = 0; i < 6; ++i) tools_[i]->setChecked(static_cast<int>(ctl_->tool) == i);
    fill_->setSwatch(toColor(ctl_->fill.r, ctl_->fill.g, ctl_->fill.b));
    stroke_->setSwatch(toColor(ctl_->stroke.r, ctl_->stroke.g, ctl_->stroke.b));
    noFill_->setChecked(ctl_->noFill);
    noStroke_->setChecked(ctl_->noStroke);
    if (!width_->hasFocus()) width_->setText(fmtFloat(ctl_->strokeWidth, 2));
    opacity_->setValue(static_cast<int>(std::lround(ctl_->opacity * 100)));
}

void Editor2DView::readToolbarStyle() {
    ctl_->noFill = noFill_->checked();
    ctl_->noStroke = noStroke_->checked();
    if (auto w = parseFloat(width_->text())) ctl_->strokeWidth = std::max(0.0f, std::min(200.0f, *w));
    ctl_->opacity = opacity_->value() / 100.0f;
}

void Editor2DView::pickStyleColor(bool fill) {
    auto& c = fill ? ctl_->fill : ctl_->stroke;
    float rgb[3] = {c.r, c.g, c.b};
    if (!chooseColor(host_.mainWindow(), rgb)) return;
    c = {rgb[0], rgb[1], rgb[2], 1.0f};
    (fill ? noFill_ : noStroke_)->setChecked(false);
    readToolbarStyle();
    syncToolbar();
    apply(ctl_->applyStyleToSelection());
}

void Editor2DView::layout() {
    int w = width(), h = height();
    int x = 6, y = 6, bh = 28;
    for (int i = 0; i < 6; ++i) {
        int tw = std::max(64, tools_[i]->preferredWidth());
        move(tools_[i], x, y, tw, bh);
        x += tw + 2;
    }
    x += 10;
    auto placeLabel = [&](Label* l) { int tw = l->preferredWidth(); move(l, x, y + 5, tw, 20); x += tw + 4; };
    auto placeCheck = [&](Button* b) { int tw = b->preferredWidth(); move(b, x, y + 4, tw, 20); x += tw + 4; };
    placeLabel(fillLabel_);
    move(fill_, x, y, 36, bh); x += 40;
    placeCheck(noFill_);
    placeLabel(strokeLabel_);
    move(stroke_, x, y, 36, bh); x += 40;
    placeCheck(noStroke_);
    move(width_, x, y + 2, 46, 24); x += 52;
    placeLabel(opacityLabel_);
    move(opacity_, x, y + 2, 100, 24);
    int rw = std::max(114, render_->preferredWidth());
    move(render_, w - rw - 6, y, rw, bh);
    int fw = std::max(80, fit_->preferredWidth());
    move(fit_, w - rw - 12 - fw, y, fw, bh);
    move(zoom100_, w - rw - 18 - fw - 56, y, 56, bh);
    int statusH = 22, tlH = timeline_ ? timeline_->preferredHeight() : 0;
    move(status_, 0, h - statusH, w, statusH);
    if (timeline_) move(timeline_, 4, h - statusH - tlH - 2, w - 8, tlH);
    int top = y + bh + 6, sideW = 276;
    int bottom = h - statusH - tlH - 6;
    move(view_, 4, top, w - sideW - 12, bottom - top);
    move(side_, w - sideW - 4, top, sideW, bottom - top);
    requestRender();
}

int Editor2DView::layoutSide(int y0, int w) {
    int x = 8, cw = w - 16, y = y0 + 4;
    move(layersBox_, 2, y, w - 4, 180); y += 22;
    move(layers_, x, y, cw, 110); y += 116;
    move(layerBtns_[0], x, y, 28, 26);
    move(layerBtns_[1], x + 32, y, 28, 26);
    // Share the rest in proportion to the (translated) labels.
    int rest = cw - 68, p2 = layerBtns_[2]->preferredWidth(), p3 = layerBtns_[3]->preferredWidth();
    int w2 = rest * p2 / std::max(1, p2 + p3);
    move(layerBtns_[2], x + 64, y, w2, 26);
    move(layerBtns_[3], x + 68 + w2, y, rest - w2, 26);
    y += 44;
    move(shapeBox_, 2, y, w - 4, 252); y += 24;
    move(shapeLabel_, x, y, cw, 20); y += 24;
    for (int i = 0; i < 5; ++i) {
        move(xfLabels_[i], x, y + 3, 110, 20);
        move(xf_[i], x + 114, y, cw - 114, 24);
        y += 28;
    }
    int hw = (cw - 4) / 2;
    for (int i = 0; i < 4; ++i) move(shapeBtns_[i], x + (i % 2) * (hw + 4), y + (i / 2) * 30, hw, 26);
    y += 76;
    move(canvasBox_, 2, y, w - 4, 64); y += 24;
    move(canvasW_, x, y, 54, 24);
    move(canvasX_, x + 57, y + 3, 12, 20);
    move(canvasH_, x + 70, y, 54, 24);
    move(canvasApply_, x + 128, y, cw - 128 - 44, 26);
    move(bg_, x + cw - 40, y, 40, 26);
    y += 46;
    int hh = hint_->heightForWidth(cw);  // 2-3 wrapped lines depending on the language
    move(hint_, x, y, cw, hh);
    y += hh + 8;
    return y - y0;
}

void Editor2DView::refreshPanels() {
    auto ls = ctl_->layers();
    bool activeOk = std::any_of(ls.begin(), ls.end(), [&](const Canvas2DEditor::Layer& l) { return l.id == ctl_->activeLayer; });
    if (!activeOk && !ls.empty()) ctl_->activeLayer = ls.back().id;
    layerIds_.clear();
    std::vector<std::string> names;
    int current = -1;
    for (auto it = ls.rbegin(); it != ls.rend(); ++it) {  // top first
        std::string name = it->name;
        if (!it->visible) name += "  " + T("(hidden)");
        if (it->locked) name += " \xF0\x9F\x94\x92";
        if (it->id == ctl_->activeLayer) current = static_cast<int>(layerIds_.size());
        names.push_back(name);
        layerIds_.push_back(it->id);
    }
    layers_->setItems(names);
    layers_->setCurrent(current);
    int info[3];
    if (ctl_->selected && hg2_shape_get_info(session_->doc(), ctl_->selected, info) < 0) ctl_->selected = 0;
    shapeLabel_->setText(ctl_->selectionLabel());
    bool sel = ctl_->selected != 0;
    if (sel) {
        auto t = ctl_->displayedTransform();
        for (int i = 0; i < 5; ++i) if (!xf_[i]->hasFocus()) xf_[i]->setText(fmtFloat(t[i], 2));
        ctl_->syncStyleFromSelection();
        syncToolbar();
    } else {
        for (auto e : xf_) e->setText("");
    }
    for (auto e : xf_) e->setEnabled(sel);
    for (auto b : shapeBtns_) b->setEnabled(sel);
    auto c = ctl_->canvasInfo();
    if (!canvasW_->hasFocus()) canvasW_->setText(std::to_string(static_cast<int>(c[0])));
    if (!canvasH_->hasFocus()) canvasH_->setText(std::to_string(static_cast<int>(c[1])));
    bg_->setSwatch(toColor(c[2], c[3], c[4]));
    if (timeline_) timeline_->redraw();
}

void Editor2DView::onFrameChanged() {
    ctl_->playing = timeline_ && timeline_->playing();
    refreshPanels();
    requestRender();
}

void Editor2DView::paintOverlay(Painter& p) {
    const Color orange = 0xFF8C1A;
    float box[4];
    if (ctl_->selectionBox(box)) {
        int x0 = static_cast<int>(box[0]) - 3, y0 = static_cast<int>(box[1]) - 3;
        int x1 = static_cast<int>(box[2]) + 3, y1 = static_cast<int>(box[3]) + 3;
        p.polyline({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}, {x0, y0}}, orange, 1, true);
        for (int k = 0; k < 4; ++k) {
            int hx = static_cast<int>(k % 2 ? box[2] : box[0]), hy = static_cast<int>(k / 2 ? box[3] : box[1]);
            p.fill(Rect(hx - 6, hy - 6, 6, 6), orange);
        }
    }
    const auto& pv = ctl_->preview();
    if (pv.kind == Canvas2DEditor::Preview::None || pv.points.empty()) return;
    auto P = [](const std::pair<float, float>& q) { return std::make_pair(static_cast<int>(q.first), static_cast<int>(q.second)); };
    using PK = Canvas2DEditor::Preview;
    if (pv.kind == PK::Rect || pv.kind == PK::Ellipse) {
        auto a = P(pv.points[0]), b = P(pv.points[pv.points.size() > 1 ? 1 : 0]);
        Rect r(std::min(a.first, b.first), std::min(a.second, b.second), std::abs(a.first - b.first), std::abs(a.second - b.second));
        if (pv.kind == PK::Rect) p.polyline({{r.x, r.y}, {r.right(), r.y}, {r.right(), r.bottom()}, {r.x, r.bottom()}, {r.x, r.y}}, orange, 1, true);
        else p.ellipse(r, orange, true);
        return;
    }
    std::vector<std::pair<int, int>> pts;
    for (auto& q : pv.points) pts.push_back(P(q));
    if (pv.kind == PK::Polyline) {
        int wpx = std::max(1, static_cast<int>(ctl_->strokeWidth * ctl_->zoom));
        if (pts.size() > 1) p.polyline(pts, toColor(ctl_->stroke.r, ctl_->stroke.g, ctl_->stroke.b), wpx);
        return;
    }
    bool solid = pv.kind == PK::Line || pv.kind == PK::PolygonInProgress;
    if (pts.size() > 1) p.polyline(pts, orange, pv.kind == PK::Line ? 2 : 1, !solid);
    if (pv.kind == PK::PolygonInProgress) {
        for (auto& q : pts) p.fill(Rect(q.first - 3, q.second - 3, 6, 6), orange);
        if (pv.rubber) p.line(pts.back().first, pts.back().second, static_cast<int>(pv.rubberX), static_cast<int>(pv.rubberY), orange, 1, true);
    }
}

void Editor2DView::renameLayer() {
    if (auto name = promptText(host_.mainWindow(), "Rename Layer", "Layer name:", ctl_->layerName(ctl_->activeLayer)))
        apply(ctl_->renameLayer(*name));
}

void Editor2DView::deleteLayerConfirmed() {
    if (message(host_.mainWindow(), "Delete Layer", T("Delete the layer and all of its shapes?"), Buttons::YesNo, Icon::Question) !=
        Answer::Yes)
        return;
    Feedback fb = ctl_->deleteLayer();
    apply(fb);
    if (!fb.dirty && !fb.status.empty()) message(host_.mainWindow(), "Delete Layer", fb.status);
}

// ------------------------------------------------------------------ right-click menus
namespace {
MenuItem menuItem2(const std::string& label, std::function<void()> fn, const std::string& accel = "", bool enabled = true) {
    MenuItem it;
    it.label = label;
    it.shortcut = accel;
    // Posted: actions may open dialogs, which must not run inside the popup's own event.
    if (fn) it.action = [fn] { Application::instance().post(fn); };
    it.enabled = enabled;
    return it;
}
MenuItem separator2() {
    MenuItem it;
    it.separator = true;
    return it;
}
}  // namespace

void Editor2DView::showContextMenu(int x, int y) {
    std::vector<MenuItem> items;
    if (!ctl_->selection().empty()) {
        items.push_back(menuItem2(T("Duplicate"), [this] { apply(ctl_->duplicate()); }, "Ctrl+D"));
        items.push_back(menuItem2(T("Delete"), [this] { apply(ctl_->deleteSelected()); }, "Del"));
        items.push_back(separator2());
        items.push_back(menuItem2(T("Raise"), [this] { apply(ctl_->reorder(1)); }));
        items.push_back(menuItem2(T("Lower"), [this] { apply(ctl_->reorder(-1)); }));
        items.push_back(separator2());
        items.push_back(menuItem2(T("Fill Colour..."), [this] { pickStyleColor(true); }));
        items.push_back(menuItem2(T("Stroke Colour..."), [this] { pickStyleColor(false); }));
        if (session_->animated()) {
            items.push_back(separator2());
            items.push_back(menuItem2(T("Key Selection"), [this] {
                if (timeline_) ctl_->keyInterp = timeline_->interpolation();
                apply(ctl_->keySelected(session_->frame));
            }));
            items.push_back(menuItem2(T("Delete Keys Here"), [this] { apply(ctl_->deleteKey(session_->frame)); }));
        }
        items.push_back(separator2());
        items.push_back(menuItem2(T("Select All"), [this] { apply(ctl_->selectAll()); }, "Ctrl+A"));
        items.push_back(menuItem2(T("Select None"), [this] { apply(ctl_->select(0)); }));
    } else {
        items.push_back(menuItem2(T("Select All"), [this] { apply(ctl_->selectAll()); }, "Ctrl+A"));
        items.push_back(separator2());
        items.push_back(menuItem2(T("Fit"), [this] { ctl_->fit(); requestRender(); }));
        items.push_back(menuItem2(T("Actual Size (100%)"), [this] { apply(ctl_->setZoom(1.0f, view_->width() / 2.0f, view_->height() / 2.0f)); }));
        items.push_back(menuItem2(T("Background colour..."), [this] {
            auto c = ctl_->canvasInfo();
            float rgb[3] = {c[2], c[3], c[4]};
            if (chooseColor(host_.mainWindow(), rgb)) apply(ctl_->setBackground(rgb[0], rgb[1], rgb[2]));
        }));
    }
    popupMenu(window(), x, y, items);
}

void Editor2DView::showLayerMenu(int x, int y) {
    std::vector<MenuItem> items;
    bool has = ctl_->activeLayer != 0;
    items.push_back(menuItem2(T("Rename Layer"), [this] { renameLayer(); }, "", has));
    items.push_back(menuItem2(T("Show/Hide"), [this] { apply(ctl_->toggleLayerVisible()); }, "", has));
    items.push_back(menuItem2(T("Lock"), [this] { apply(ctl_->toggleLayerLock()); }, "", has));
    items.push_back(separator2());
    items.push_back(menuItem2(T("Add Layer"), [this] { apply(ctl_->addLayer()); }));
    items.push_back(menuItem2(T("Delete Layer"), [this] { deleteLayerConfirmed(); }, "", has));
    popupMenu(window(), x, y, items);
}

bool Editor2DView::viewKey(int k, Mods m) {
    if (m.ctrl) {
        if (k == 'D') { apply(ctl_->duplicate()); return true; }
        if (k == 'A') { apply(ctl_->selectAll()); return true; }
        return false;
    }
    float step = m.shift ? 10.0f : 1.0f;
    switch (k) {
        case KeyReturn: apply(ctl_->finishPolygon()); return true;
        case KeyEscape: apply(ctl_->cancelPolygon()); return true;
        case KeyDelete: apply(ctl_->deleteSelected()); return true;
        case KeyLeft: apply(ctl_->nudge(-1, 0, step)); return true;
        case KeyRight: apply(ctl_->nudge(1, 0, step)); return true;
        case KeyUp: apply(ctl_->nudge(0, -1, step)); return true;
        case KeyDown: apply(ctl_->nudge(0, 1, step)); return true;
        default: return false;
    }
}

}  // namespace ui
}  // namespace haba
