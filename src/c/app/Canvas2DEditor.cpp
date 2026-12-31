#include "Canvas2DEditor.h"
#include "I18n.h"
#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <cstdio>

namespace haba {

namespace {
const int kShapeProps[5] = {0, 1, 30, 6, 7};  // TX TY Rotation2D SX SY (habagfx SHAPE_TRANSFORM_PROPS)
const int kPropOpacity = 13;
const char* kShapeNames[] = {N_("Rectangle"), N_("Ellipse"), N_("Line"), N_("Polyline"), N_("Polygon")};
}  // namespace

const std::vector<const char*>& Canvas2DEditor::toolNames() {
    static const std::vector<const char*> v = {N_("Select"), N_("Rectangle"), N_("Ellipse"), N_("Line"), N_("Pen"), N_("Polygon")};
    return v;
}

std::string Canvas2DEditor::toolHint(Tool t) {
    switch (t) {
        case Tool::Select: return tr("Click a shape to select it; drag to move. Arrow keys nudge.");
        case Tool::Rectangle: return tr("Drag to draw a rectangle.");
        case Tool::Ellipse: return tr("Drag to draw an ellipse.");
        case Tool::Line: return tr("Drag to draw a straight line.");
        case Tool::Pen: return tr("Drag to draw a freehand stroke.");
        case Tool::Polygon: return tr("Click to add points; double-click or Enter to close; Esc cancels.");
    }
    return {};
}

Canvas2DEditor::Canvas2DEditor(Session& s) : s_(s) {
    int n = hg2_layer_count(s_.doc());
    if (n > 0) activeLayer = hg2_layer_id_at(s_.doc(), n - 1);
}

void Canvas2DEditor::resize(int w, int h) {
    w_ = std::max(16, w);
    h_ = std::max(16, h);
}

void Canvas2DEditor::fit() {
    auto c = canvasInfo();
    float w = std::max(50, w_), h = std::max(50, h_);
    zoom = std::max(0.02f, std::min((w - 40) / c[0], (h - 40) / c[1]));
    panX = (w - c[0] * zoom) / 2;
    panY = (h - c[1] * zoom) / 2;
}

Feedback Canvas2DEditor::setZoom(float z, float cx, float cy) {
    auto p = toCanvas(cx, cy);
    zoom = std::max(0.02f, std::min(32.0f, z));
    panX = cx - p.first * zoom;
    panY = cy - p.second * zoom;
    Feedback fb;
    fb.render = true;
    return fb;
}

void Canvas2DEditor::render(std::vector<uint8_t>& rgba) {
    rgba.resize(static_cast<size_t>(w_) * h_ * 4);
    float view[3] = {zoom, panX, panY};
    int before = 0, after = 0;
    if (s_.animated() && onion && !playing) { before = onionBefore; after = onionAfter; }
    hg2_render(s_.doc(), s_.frame, rgba.data(), w_, h_, view, before, after, 1);
}

bool Canvas2DEditor::selectionBox(float out[4]) const {
    bool any = false;
    float u[4] = {0, 0, 0, 0};
    for (int id : selection()) {
        float b[4];
        if (hg2_shape_bounds(s_.doc(), s_.frame, id, b) < 0) continue;
        if (!any) { std::copy(b, b + 4, u); any = true; continue; }
        u[0] = std::min(u[0], b[0]); u[1] = std::min(u[1], b[1]);
        u[2] = std::max(u[2], b[2]); u[3] = std::max(u[3], b[3]);
    }
    if (!any) return false;
    auto a = toScreen(u[0], u[1]);
    auto c = toScreen(u[2], u[3]);
    out[0] = a.first; out[1] = a.second; out[2] = c.first; out[3] = c.second;
    return true;
}

// ------------------------------------------------------------------ multi-selection
std::vector<int> Canvas2DEditor::shapeIds() const {
    std::vector<int> ids;
    int n = hg2_shape_count(s_.doc());
    for (int i = 0; i < n; ++i) ids.push_back(hg2_shape_id_at(s_.doc(), i));
    return ids;
}

std::vector<int> Canvas2DEditor::selection() const {
    std::vector<int> out;
    int info[3];
    if (!selected || hg2_shape_get_info(s_.doc(), selected, info) < 0) return out;
    out.push_back(selected);
    // `selected` set directly (older callers, undo): a single selection.
    if (std::find(selection_.begin(), selection_.end(), selected) == selection_.end()) return out;
    for (int id : selection_)
        if (id != selected && hg2_shape_get_info(s_.doc(), id, info) >= 0) out.push_back(id);
    return out;
}

bool Canvas2DEditor::isSelected(int id) const {
    if (id <= 0) return false;
    auto sel = selection();
    return std::find(sel.begin(), sel.end(), id) != sel.end();
}

Feedback Canvas2DEditor::setSelection(const std::vector<int>& ids, int active) {
    Feedback fb;
    selection_.clear();
    int info[3];
    for (int id : ids)
        if (id > 0 && hg2_shape_get_info(s_.doc(), id, info) >= 0 &&
            std::find(selection_.begin(), selection_.end(), id) == selection_.end())
            selection_.push_back(id);
    if (active <= 0 || std::find(selection_.begin(), selection_.end(), active) == selection_.end())
        active = selection_.empty() ? 0 : selection_.back();
    selected = active;
    if (selected) syncStyleFromSelection();
    fb.render = fb.panels = true;
    if (selection_.size() > 1) fb.status = format(tr("{count} shapes selected"), {{"count", std::to_string(selection_.size())}});
    return fb;
}

Feedback Canvas2DEditor::select(int id) { return setSelection(id > 0 ? std::vector<int>{id} : std::vector<int>(), id); }

Feedback Canvas2DEditor::toggleSelect(int id) {
    std::vector<int> cur = selection();
    auto it = std::find(cur.begin(), cur.end(), id);
    if (it != cur.end()) {
        cur.erase(it);
        return setSelection(cur, cur.empty() ? 0 : cur.front());
    }
    cur.push_back(id);
    return setSelection(cur, id);
}

Feedback Canvas2DEditor::selectAll() { return setSelection(shapeIds(), selected); }

bool Canvas2DEditor::boxRect(int r[4]) const {
    if (drag_ != Drag::Box) return false;
    r[0] = std::min(pressX_, boxX1_); r[1] = std::min(pressY_, boxY1_);
    r[2] = std::max(pressX_, boxX1_); r[3] = std::max(pressY_, boxY1_);
    return true;
}

std::string Canvas2DEditor::locationText() const {
    if (!hover_) return std::string();
    auto p = toCanvas(static_cast<float>(hx_), static_cast<float>(hy_));
    char buf[64];
    std::snprintf(buf, sizeof buf, "X %.0f  Y %.0f", std::round(p.first) + 0.0f, std::round(p.second) + 0.0f);
    return buf;
}

Feedback Canvas2DEditor::mouseLeave() {
    hover_ = false;
    Feedback fb;
    fb.overlay = true;
    return fb;
}

// ------------------------------------------------------------------ layers
std::vector<Canvas2DEditor::Layer> Canvas2DEditor::layers() const {
    std::vector<Layer> out;
    int n = hg2_layer_count(s_.doc());
    for (int i = 0; i < n; ++i) {
        int id = hg2_layer_id_at(s_.doc(), i);
        float p[3] = {1, 0, 1};
        hg2_layer_get_props(s_.doc(), id, p);
        out.push_back({id, layerName(id), p[0] >= 0.5f, p[1] >= 0.5f});
    }
    return out;
}

std::string Canvas2DEditor::layerName(int id) const {
    char buf[256] = {0};
    hg2_layer_get_name(s_.doc(), id, buf, sizeof buf);
    return buf;
}

Feedback Canvas2DEditor::addLayer() {
    s_.pushUndo();
    activeLayer = hg2_layer_add(s_.doc(), "");
    Feedback fb;
    fb.panels = fb.dirty = true;
    fb.status = tr("Layer added");
    return fb;
}

Feedback Canvas2DEditor::deleteLayer() {
    Feedback fb;
    if (!activeLayer) return fb;
    s_.pushUndo();
    if (hg2_layer_delete(s_.doc(), activeLayer) < 0) {
        fb.status = lastEngineError();
        hg_undo(s_.doc());
        return fb;
    }
    auto ls = layers();
    activeLayer = ls.empty() ? 0 : ls.back().id;
    int info[3];
    if (selected && hg2_shape_get_info(s_.doc(), selected, info) < 0) selected = 0;
    fb.render = fb.panels = fb.dirty = true;
    fb.status = tr("Layer deleted");
    return fb;
}

Feedback Canvas2DEditor::toggleLayerVisible() {
    Feedback fb;
    if (!activeLayer) return fb;
    float p[3];
    hg2_layer_get_props(s_.doc(), activeLayer, p);
    s_.pushUndo();
    p[0] = p[0] >= 0.5f ? 0.0f : 1.0f;
    hg2_layer_set_props(s_.doc(), activeLayer, p);
    fb.render = fb.panels = fb.dirty = true;
    return fb;
}

Feedback Canvas2DEditor::toggleLayerLock() {
    Feedback fb;
    if (!activeLayer) return fb;
    float p[3];
    hg2_layer_get_props(s_.doc(), activeLayer, p);
    s_.pushUndo();
    p[1] = p[1] >= 0.5f ? 0.0f : 1.0f;
    hg2_layer_set_props(s_.doc(), activeLayer, p);
    fb.panels = fb.dirty = true;
    return fb;
}

Feedback Canvas2DEditor::renameLayer(const std::string& name) {
    Feedback fb;
    if (!activeLayer || name.empty()) return fb;
    s_.pushUndo();
    hg2_layer_set_name(s_.doc(), activeLayer, name.c_str());
    fb.panels = fb.dirty = true;
    return fb;
}

bool Canvas2DEditor::layerWritable(Feedback& fb) const {
    float p[3] = {1, 0, 1};
    if (hg2_layer_get_props(s_.doc(), activeLayer, p) < 0 || p[1] >= 0.5f || p[0] < 0.5f) {
        fb.status = tr("Active layer is locked or hidden");
        return false;
    }
    return true;
}

// ------------------------------------------------------------------ selection
std::string Canvas2DEditor::selectionLabel() const {
    int info[3];
    size_t n = selection().size();
    if (n > 1) return format(tr("{count} shapes selected"), {{"count", std::to_string(n)}});
    if (!selected || hg2_shape_get_info(s_.doc(), selected, info) < 0)
        return format(tr("No selection · {count} shape(s)"), {{"count", std::to_string(hg2_shape_count(s_.doc()))}});
    return format(tr("{shape} #{id} on {layer}"),
                  {{"shape", tr(kShapeNames[info[0]])}, {"id", std::to_string(selected)}, {"layer", layerName(info[1])}});
}

std::array<float, 5> Canvas2DEditor::displayedTransform() const {
    std::array<float, 5> v{};
    if (!selected) return v;
    if (s_.animated()) hg2_shape_eval_transform(s_.doc(), selected, s_.frame, v.data());
    else hg2_shape_get_transform(s_.doc(), selected, v.data());
    return v;
}

void Canvas2DEditor::setTransformInternal(int id, const std::array<float, 5>& nv, const std::array<float, 5>& cur) {
    if (!s_.animated()) {
        hg2_shape_set_transform(s_.doc(), id, nv.data());
        return;
    }
    std::array<float, 5> rest{};
    hg2_shape_get_transform(s_.doc(), id, rest.data());
    for (int i = 0; i < 5; ++i) {
        if (std::fabs(nv[i] - cur[i]) < 1e-7f) continue;
        if (hg_track_exists(s_.doc(), HG_TARGET_SHAPE, id, kShapeProps[i]) == 1)
            hg_key_set(s_.doc(), HG_TARGET_SHAPE, id, kShapeProps[i], s_.frame, nv[i], keyInterp);
        else
            rest[i] = nv[i];
    }
    hg2_shape_set_transform(s_.doc(), id, rest.data());
}

Feedback Canvas2DEditor::applyTransform(const std::array<float, 5>& values) {
    Feedback fb;
    if (!selected) return fb;
    auto cur = displayedTransform();
    bool same = true;
    for (int i = 0; i < 5; ++i) {
        if (!std::isfinite(values[i])) return fb;
        if (std::fabs(values[i] - cur[i]) > 1e-6f) same = false;
    }
    if (same) return fb;
    s_.pushUndo();
    // The fields show the active shape; other selected shapes change by the same amount.
    for (int id : selection()) {
        if (id == selected) { setTransformInternal(id, values, cur); continue; }
        std::array<float, 5> other{};
        if (s_.animated()) hg2_shape_eval_transform(s_.doc(), id, s_.frame, other.data());
        else hg2_shape_get_transform(s_.doc(), id, other.data());
        auto nv = other;
        for (int i = 0; i < 5; ++i)
            if (std::fabs(values[i] - cur[i]) > 1e-6f) nv[i] = other[i] + (values[i] - cur[i]);
        setTransformInternal(id, nv, other);
    }
    fb.render = fb.panels = fb.dirty = true;
    fb.status = tr("Transform updated");
    return fb;
}

void Canvas2DEditor::syncStyleFromSelection() {
    int info[3];
    float st[10];
    if (!selected || hg2_shape_get_info(s_.doc(), selected, info) < 0 || hg2_shape_get_style(s_.doc(), selected, st) < 0) return;
    // Open strokes (lines, freehand) never have a fill, so they leave the fill settings alone.
    bool open = info[0] == HG_SHAPE_LINE || (info[0] == HG_SHAPE_POLYLINE && !info[2]);
    if (st[3] > 0) fill = {st[0], st[1], st[2], st[3]};
    if (st[7] > 0) stroke = {st[4], st[5], st[6], st[7]};
    if (!open) noFill = st[3] <= 0;
    noStroke = st[7] <= 0;
    strokeWidth = st[8];
    opacity = st[9];
}

std::array<float, 10> Canvas2DEditor::currentStyle() const {
    Color f = noFill ? Color{0, 0, 0, 0} : fill;
    Color s = noStroke ? Color{0, 0, 0, 0} : stroke;
    return {f.r, f.g, f.b, f.a, s.r, s.g, s.b, s.a, std::max(0.0f, strokeWidth), std::min(1.0f, std::max(0.0f, opacity))};
}

Feedback Canvas2DEditor::applyStyleToSelection() {
    Feedback fb;
    std::vector<int> sel = selection();
    if (sel.empty()) return fb;
    s_.pushUndo();
    for (int id : sel) {
        int info[3];
        if (hg2_shape_get_info(s_.doc(), id, info) < 0) continue;
        auto st = currentStyle();
        if (info[0] == HG_SHAPE_LINE || (info[0] == HG_SHAPE_POLYLINE && !info[2])) st[0] = st[1] = st[2] = st[3] = 0;
        hg2_shape_set_style(s_.doc(), id, st.data());
    }
    fb.render = fb.panels = fb.dirty = true;
    fb.status = tr("Style updated");
    return fb;
}

Feedback Canvas2DEditor::deleteSelected() {
    Feedback fb;
    std::vector<int> sel = selection();
    if (sel.empty()) return fb;
    s_.pushUndo();
    for (int id : sel) hg2_shape_delete(s_.doc(), id);
    selection_.clear();
    selected = 0;
    fb.render = fb.panels = fb.dirty = true;
    fb.status = sel.size() > 1 ? format(tr("Deleted {count} shapes"), {{"count", std::to_string(sel.size())}}) : tr("Shape deleted");
    return fb;
}

Feedback Canvas2DEditor::duplicate() {
    Feedback fb;
    std::vector<int> sel = selection();
    if (sel.empty()) return fb;
    s_.pushUndo();
    std::vector<int> copies;
    int active = 0;
    for (int id : sel) {
        int c = hg2_shape_duplicate(s_.doc(), id);
        if (c <= 0) continue;
        copies.push_back(c);
        if (id == selected) active = c;
    }
    fb.merge(setSelection(copies, active));
    fb.render = fb.panels = fb.dirty = true;
    fb.status = tr("Shape duplicated");
    return fb;
}

Feedback Canvas2DEditor::reorder(int delta) {
    Feedback fb;
    std::vector<int> sel = selection();
    if (sel.empty()) return fb;
    s_.pushUndo();
    // Move the topmost shapes first when raising (the lowest first when lowering) so the
    // selected shapes keep their order relative to each other.
    std::vector<int> order = shapeIds();  // paint order, bottom first
    std::vector<int> moving;
    for (int id : order)
        if (std::find(sel.begin(), sel.end(), id) != sel.end()) moving.push_back(id);
    if (delta > 0) std::reverse(moving.begin(), moving.end());
    for (int id : moving) hg2_shape_move(s_.doc(), id, delta);
    fb.render = fb.panels = fb.dirty = true;
    fb.status = delta > 0 ? tr("Raised") : tr("Lowered");
    return fb;
}

Feedback Canvas2DEditor::nudge(int dx, int dy, float amount) {
    Feedback fb;
    if (!selected) return fb;
    s_.pushUndo();
    for (int id : selection()) {
        std::array<float, 5> cur{};
        if (s_.animated()) hg2_shape_eval_transform(s_.doc(), id, s_.frame, cur.data());
        else hg2_shape_get_transform(s_.doc(), id, cur.data());
        auto nv = cur;
        nv[0] += dx * amount;
        nv[1] += dy * amount;
        setTransformInternal(id, nv, cur);
    }
    fb.render = fb.panels = fb.dirty = true;
    return fb;
}

std::vector<float> Canvas2DEditor::keyFrames() const {
    int n = hg_key_frames(s_.doc(), HG_TARGET_SHAPE, selected ? selected : -1, nullptr, 0);
    std::vector<float> f(n > 0 ? static_cast<size_t>(n) : 0);
    if (n > 0) hg_key_frames(s_.doc(), HG_TARGET_SHAPE, selected ? selected : -1, f.data(), n);
    return f;
}

Feedback Canvas2DEditor::keySelected(float frame) {
    Feedback fb;
    if (!selected) { fb.status = tr("Select a shape to key"); return fb; }
    s_.pushUndo();
    for (int id : selection()) {
        std::array<float, 5> v{};
        hg2_shape_eval_transform(s_.doc(), id, frame, v.data());
        for (int i = 0; i < 5; ++i) hg_key_set(s_.doc(), HG_TARGET_SHAPE, id, kShapeProps[i], frame, v[i], keyInterp);
        float op = 1;
        hg_eval_property(s_.doc(), HG_TARGET_SHAPE, id, kPropOpacity, frame, &op);
        hg_key_set(s_.doc(), HG_TARGET_SHAPE, id, kPropOpacity, frame, op, keyInterp);
    }
    fb.render = fb.panels = fb.dirty = true;
    fb.status = format(tr("Keyed shape #{id} at frame {frame}"),
                       {{"id", std::to_string(selected)}, {"frame", std::to_string(static_cast<int>(frame))}});
    return fb;
}

Feedback Canvas2DEditor::deleteKey(float frame) {
    Feedback fb;
    if (!selected) return fb;
    s_.pushUndo();
    int n = 0;
    for (int id : selection()) {
        int k = hg_key_delete(s_.doc(), HG_TARGET_SHAPE, id, -1, frame);
        if (k > 0) n += k;
    }
    fb.render = fb.panels = fb.dirty = true;
    fb.status = format(tr("Removed {count} key(s) at frame {frame}"),
                       {{"count", std::to_string(n < 0 ? 0 : n)}, {"frame", std::to_string(static_cast<int>(frame))}});
    return fb;
}

// ------------------------------------------------------------------ canvas
std::array<float, 6> Canvas2DEditor::canvasInfo() const {
    std::array<float, 6> c{1280, 720, 1, 1, 1, 1};
    hg2_canvas_get(s_.doc(), c.data());
    return c;
}

Feedback Canvas2DEditor::setCanvasSize(int w, int h) {
    Feedback fb;
    auto c = canvasInfo();
    if (w == static_cast<int>(c[0]) && h == static_cast<int>(c[1])) return fb;
    float in[6] = {static_cast<float>(w), static_cast<float>(h), c[2], c[3], c[4], c[5]};
    s_.pushUndo();
    if (hg2_canvas_set(s_.doc(), in) < 0) {
        fb.status = lastEngineError();
        hg_undo(s_.doc());
        return fb;
    }
    fit();
    fb.render = fb.panels = fb.dirty = true;
    fb.status = format(tr("Canvas resized to {width}×{height}"), {{"width", std::to_string(w)}, {"height", std::to_string(h)}});
    return fb;
}

Feedback Canvas2DEditor::setBackground(float r, float g, float b) {
    auto c = canvasInfo();
    float in[6] = {c[0], c[1], r, g, b, 1};
    s_.pushUndo();
    hg2_canvas_set(s_.doc(), in);
    Feedback fb;
    fb.render = fb.panels = fb.dirty = true;
    fb.status = tr("Background updated");
    return fb;
}

// ------------------------------------------------------------------ input
Feedback Canvas2DEditor::setTool(Tool t) {
    cancelPolygon();
    tool = t;
    Feedback fb;
    fb.render = true;
    fb.status = toolHint(t);
    return fb;
}

Feedback Canvas2DEditor::mouseDown(MouseButton b, int sx, int sy, Mods m) {
    Feedback fb;
    pressX_ = boxX1_ = sx;
    pressY_ = boxY1_ = sy;
    pressMods_ = m;
    rightPending_ = false;
    auto p = toCanvas(static_cast<float>(sx), static_cast<float>(sy));
    int hit = b == MouseButton::Left ? hg2_hit_test(s_.doc(), s_.frame, p.first, p.second, 4.0f / zoom) : 0;
    // Select tool: Shift/Ctrl+click on a shape toggles it (Shift+drag elsewhere still pans).
    if (tool == Tool::Select && b == MouseButton::Left && (m.shift || m.ctrl) && hit > 0) {
        drag_ = Drag::None;
        return fb.merge(toggleSelect(hit));
    }
    if (b != MouseButton::Left || m.shift) {  // MMB/RMB or Shift+drag pans
        drag_ = Drag::Pan;
        rightPending_ = b == MouseButton::Right;  // a right click without dragging opens the item menu
        lastSX_ = static_cast<float>(sx);
        lastSY_ = static_cast<float>(sy);
        return fb;
    }
    if (tool == Tool::Select) {
        if (hit <= 0) {  // empty canvas: rubber band (Ctrl adds); a plain click clears the selection
            drag_ = Drag::Box;
            fb.overlay = true;
            return fb;
        }
        if (!isSelected(hit)) fb.merge(select(hit));
        else if (hit != selected) { selected = hit; syncStyleFromSelection(); fb.render = fb.panels = true; }
        drag_ = Drag::Move;
        lastX_ = p.first;
        lastY_ = p.second;
        moved_ = false;
        return fb;
    }
    if (!layerWritable(fb)) return fb;
    if (tool == Tool::Polygon) {
        polygon_.push_back(p);
        preview_.kind = Preview::PolygonInProgress;
        preview_.points.clear();
        for (auto& q : polygon_) preview_.points.push_back(toScreen(q.first, q.second));
        preview_.rubber = false;
        fb.render = true;
        return fb;
    }
    drag_ = Drag::Draw;
    dragTool_ = tool;
    x0_ = x1_ = p.first;
    y0_ = y1_ = p.second;
    penPoints_.assign(1, p);
    return fb;
}

Feedback Canvas2DEditor::mouseMove(int sx, int sy, bool buttonDown) {
    Feedback fb;
    hover_ = true;
    hx_ = sx;
    hy_ = sy;
    fb.overlay = true;  // location readout
    auto p = toCanvas(static_cast<float>(sx), static_cast<float>(sy));
    char coords[96];
    std::snprintf(coords, sizeof coords, "%.0f|%.0f|%.0f", p.first, p.second, zoom * 100);
    std::string c(coords);
    size_t a = c.find('|'), b = c.rfind('|');
    fb.status = format(tr("{tool} · x {x}  y {y} · zoom {zoom}%"),
                       {{"tool", tr(toolNames()[static_cast<int>(tool)])}, {"x", c.substr(0, a)},
                        {"y", c.substr(a + 1, b - a - 1)}, {"zoom", c.substr(b + 1)}});
    if (!polygon_.empty()) {
        preview_.rubber = true;
        preview_.rubberX = static_cast<float>(sx);
        preview_.rubberY = static_cast<float>(sy);
        fb.render = true;
    }
    if (!buttonDown) return fb;
    switch (drag_) {
        case Drag::None: break;
        case Drag::Box:
            boxX1_ = sx;
            boxY1_ = sy;
            break;
        case Drag::Pan:
            if (rightPending_) {
                if (std::abs(sx - pressX_) + std::abs(sy - pressY_) < 4) break;  // still a click
                rightPending_ = false;
            }
            panX += sx - lastSX_;
            panY += sy - lastSY_;
            lastSX_ = static_cast<float>(sx);
            lastSY_ = static_cast<float>(sy);
            fb.render = true;
            break;
        case Drag::Move: {
            if (!moved_) { s_.pushUndo(); moved_ = true; }
            for (int id : selection()) {  // the whole selection moves together
                std::array<float, 5> cur{};
                if (s_.animated()) hg2_shape_eval_transform(s_.doc(), id, s_.frame, cur.data());
                else hg2_shape_get_transform(s_.doc(), id, cur.data());
                auto nv = cur;
                nv[0] += p.first - lastX_;
                nv[1] += p.second - lastY_;
                setTransformInternal(id, nv, cur);
            }
            lastX_ = p.first;
            lastY_ = p.second;
            fb.render = fb.dirty = true;
            break;
        }
        case Drag::Draw: {
            x1_ = p.first;
            y1_ = p.second;
            auto s0 = toScreen(x0_, y0_);
            preview_.points.clear();
            preview_.rubber = false;
            if (dragTool_ == Tool::Pen) {
                auto& l = penPoints_.back();
                float dx = p.first - l.first, dy = p.second - l.second;
                if (dx * dx + dy * dy >= (1.5f / zoom) * (1.5f / zoom)) penPoints_.push_back(p);
                preview_.kind = Preview::Polyline;
                for (auto& q : penPoints_) preview_.points.push_back(toScreen(q.first, q.second));
            } else {
                preview_.kind = dragTool_ == Tool::Rectangle ? Preview::Rect
                              : dragTool_ == Tool::Ellipse   ? Preview::Ellipse
                                                             : Preview::Line;
                preview_.points = {s0, {static_cast<float>(sx), static_cast<float>(sy)}};
            }
            fb.render = true;
            break;
        }
    }
    return fb;
}

Feedback Canvas2DEditor::mouseUp(int sx, int sy) {
    Feedback fb;
    Drag d = drag_;
    drag_ = Drag::None;
    if (d == Drag::Pan && rightPending_) {
        // Right click: the item menu. An unselected shape under the cursor becomes the selection.
        rightPending_ = false;
        auto p = toCanvas(static_cast<float>(sx), static_cast<float>(sy));
        contextShape_ = hg2_hit_test(s_.doc(), s_.frame, p.first, p.second, 4.0f / zoom);
        if (contextShape_ < 0) contextShape_ = 0;
        if (contextShape_ > 0 && !isSelected(contextShape_)) fb.merge(select(contextShape_));
        fb.contextMenu = true;
        fb.menuX = sx;
        fb.menuY = sy;
        return fb;
    }
    if (d == Drag::Box) {
        bool additive = pressMods_.ctrl;
        float x0 = static_cast<float>(std::min(pressX_, sx)), y0 = static_cast<float>(std::min(pressY_, sy));
        float x1 = static_cast<float>(std::max(pressX_, sx)), y1 = static_cast<float>(std::max(pressY_, sy));
        fb.overlay = true;
        if (x1 - x0 < 4 && y1 - y0 < 4) {  // a click on empty canvas
            if (!additive) fb.merge(select(0));
            return fb;
        }
        // Shapes the box touches (on visible layers).
        auto a = toCanvas(x0, y0), c = toCanvas(x1, y1);
        std::vector<int> picked = additive ? selection() : std::vector<int>();
        for (int id : shapeIds()) {
            int info[3];
            float lp[3] = {1, 0, 1}, bb[4];
            if (hg2_shape_get_info(s_.doc(), id, info) < 0) continue;
            if (hg2_layer_get_props(s_.doc(), info[1], lp) >= 0 && lp[0] < 0.5f) continue;
            if (hg2_shape_bounds(s_.doc(), s_.frame, id, bb) < 0) continue;
            if (bb[2] < a.first || bb[0] > c.first || bb[3] < a.second || bb[1] > c.second) continue;
            if (std::find(picked.begin(), picked.end(), id) == picked.end()) picked.push_back(id);
        }
        return fb.merge(setSelection(picked, additive ? selected : 0));
    }
    if (d == Drag::Move) {
        if (moved_) {
            fb.render = fb.panels = fb.dirty = true;
            size_t n = selection().size();
            fb.status = n > 1 ? format(tr("Moved {count} shapes"), {{"count", std::to_string(n)}}) : tr("Moved shape");
        }
        return fb;
    }
    if (d != Drag::Draw) return fb;
    preview_ = Preview();
    fb.render = true;
    auto st = currentStyle();
    std::vector<float> pts;
    int shape;
    switch (dragTool_) {
        case Tool::Rectangle:
        case Tool::Ellipse:
            if (std::fabs(x1_ - x0_) < 2 && std::fabs(y1_ - y0_) < 2) return fb;
            pts = {std::min(x0_, x1_), std::min(y0_, y1_), std::fabs(x1_ - x0_), std::fabs(y1_ - y0_)};
            shape = dragTool_ == Tool::Rectangle ? HG_SHAPE_RECT : HG_SHAPE_ELLIPSE;
            break;
        case Tool::Line:
            if (std::fabs(x1_ - x0_) < 1 && std::fabs(y1_ - y0_) < 1) return fb;
            pts = {x0_, y0_, x1_, y1_};
            shape = HG_SHAPE_LINE;
            st[3] = 0;
            break;
        case Tool::Pen:
            if (penPoints_.size() < 2) return fb;
            for (auto& q : penPoints_) { pts.push_back(q.first); pts.push_back(q.second); }
            shape = HG_SHAPE_POLYLINE;
            st[3] = 0;
            if (st[7] <= 0) { st[4] = stroke.r; st[5] = stroke.g; st[6] = stroke.b; st[7] = stroke.a; }
            break;
        default:
            return fb;
    }
    s_.pushUndo();
    int id = hg2_shape_add(s_.doc(), activeLayer, shape, pts.data(), static_cast<int>(pts.size() / 2), st.data());
    if (id > 0) selected = id;
    fb.panels = fb.dirty = true;
    fb.status = format(tr("Added {shape}"), {{"shape", tr(kShapeNames[shape])}});
    return fb;
}

Feedback Canvas2DEditor::doubleClick() {
    if (tool == Tool::Polygon) return finishPolygon();
    return Feedback();
}

Feedback Canvas2DEditor::wheel(int x, int y, int steps) {
    float f = std::pow(1.15f, static_cast<float>(steps));
    return setZoom(zoom * f, static_cast<float>(x), static_cast<float>(y));
}

Feedback Canvas2DEditor::finishPolygon() {
    // A double-click also registers presses; drop duplicate points.
    std::vector<std::pair<float, float>> pts;
    for (auto& p : polygon_)
        if (pts.empty() || std::pow(p.first - pts.back().first, 2.0f) + std::pow(p.second - pts.back().second, 2.0f) > 1e-6f)
            pts.push_back(p);
    Feedback fb = cancelPolygon();
    if (pts.size() < 3) return fb;
    std::vector<float> flat;
    for (auto& p : pts) { flat.push_back(p.first); flat.push_back(p.second); }
    auto st = currentStyle();
    s_.pushUndo();
    int id = hg2_shape_add(s_.doc(), activeLayer, HG_SHAPE_POLYGON, flat.data(), static_cast<int>(pts.size()), st.data());
    if (id > 0) selected = id;
    fb.render = fb.panels = fb.dirty = true;
    fb.status = tr("Added polygon");
    return fb;
}

Feedback Canvas2DEditor::cancelPolygon() {
    polygon_.clear();
    preview_ = Preview();
    Feedback fb;
    fb.render = true;
    return fb;
}

}  // namespace haba
