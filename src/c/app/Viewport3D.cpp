#include "Viewport3D.h"
#include "I18n.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

namespace haba {

namespace {
const int kDefaultDetail[] = {4, 8, 24, 4, 24, 24, 24};  // matches habagfx.PRIMITIVE_DEFAULT_DETAIL
const int kNodeProps[9] = {0, 1, 2, 3, 4, 5, 6, 7, 8};    // TX..SZ

std::string fmtNumber(long long v) {
    // 12345 -> "12,345" (same as Python's f"{v:,}")
    std::string s = std::to_string(v < 0 ? -v : v), out;
    int n = 0;
    for (auto it = s.rbegin(); it != s.rend(); ++it) {
        if (n && n % 3 == 0) out.insert(out.begin(), ',');
        out.insert(out.begin(), *it);
        ++n;
    }
    return (v < 0 ? "-" : "") + out;
}
}  // namespace

const std::vector<const char*>& Viewport3D::shadingNames() {
    static const std::vector<const char*> v = {N_("Solid"), N_("Lit"), N_("Normals")};
    return v;
}
const std::vector<const char*>& Viewport3D::primitiveNames() {
    static const std::vector<const char*> v = {N_("Cube"), N_("Plane"), N_("UV Sphere"), N_("Ico Sphere"),
                                               N_("Cylinder"), N_("Cone"), N_("Torus")};
    return v;
}
const std::vector<const char*>& Viewport3D::brushNames() {
    static const std::vector<const char*> v = {N_("Draw"), N_("Inflate"), N_("Smooth"), N_("Flatten"),
                                               N_("Pinch"), N_("Grab"), N_("Crease")};
    return v;
}

Viewport3D::Viewport3D(Session& s) : s_(s) {
    if (hg3_node_count(s_.doc()) == 0) hg3_camera_frame(s_.doc(), 0);
}

void Viewport3D::resize(int w, int h) {
    w_ = w < 16 ? 16 : w;
    h_ = h < 16 ? 16 : h;
}

double Viewport3D::render(std::vector<uint8_t>& rgba) {
    rgba.resize(static_cast<size_t>(w_) * h_ * 4);
    int flags = (wireframe ? HG_FLAG_WIREFRAME : 0) | (grid ? HG_FLAG_GRID : 0);
    auto t0 = std::chrono::steady_clock::now();
    std::vector<int> sel = mode == Mode::Object ? selection() : std::vector<int>();
    hg3_render_sel(s_.doc(), s_.frame, rgba.data(), w_, h_, shading, flags, sel.empty() ? nullptr : sel.data(),
                   static_cast<int>(sel.size()));
    lastMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return lastMs_;
}

std::string Viewport3D::hudText() const {
    char ms[32];
    std::snprintf(ms, sizeof ms, "%.1f", lastMs_);
    std::string hud = format(tr("{mode} mode · {shading} · {ms} ms · {threads} threads"),
                             {{"mode", tr(mode == Mode::Object ? "Object" : "Sculpt")},
                              {"shading", tr(shadingNames()[shading])},
                              {"ms", ms},
                              {"threads", std::to_string(hg_thread_count())}});
    if (s_.animated()) hud += " · " + format(tr("frame {frame}"), {{"frame", std::to_string(static_cast<int>(s_.frame))}});
    return hud;
}

// ------------------------------------------------------------------ queries
std::vector<int> Viewport3D::nodeIds() const {
    std::vector<int> ids;
    int n = hg3_node_count(s_.doc());
    for (int i = 0; i < n; ++i) ids.push_back(hg3_node_id_at(s_.doc(), i));
    return ids;
}

std::string Viewport3D::nodeName(int id) const {
    char buf[256] = {0};
    hg3_node_get_name(s_.doc(), id, buf, sizeof buf);
    return buf;
}

bool Viewport3D::nodeVisible(int id) const { return hg3_node_get_visible(s_.doc(), id) == 1; }

std::array<float, 9> Viewport3D::displayedTransform() const {
    std::array<float, 9> v{};
    if (!selected) return v;
    if (s_.animated()) hg3_node_eval_transform(s_.doc(), selected, s_.frame, v.data());
    else hg3_node_get_transform(s_.doc(), selected, v.data());
    return v;
}

std::array<float, 7> Viewport3D::material() const {
    std::array<float, 7> m{};
    if (selected) hg3_node_get_material(s_.doc(), selected, m.data());
    return m;
}

std::pair<int, int> Viewport3D::meshStats() const {
    int v = 0, t = 0;
    if (selected) hg3_mesh_stats(s_.doc(), selected, &v, &t);
    return {v, t};
}

std::vector<float> Viewport3D::keyFrames() const {
    int n = hg_key_frames(s_.doc(), HG_TARGET_NODE, selected ? selected : -1, nullptr, 0);
    std::vector<float> f(n > 0 ? static_cast<size_t>(n) : 0);
    if (n > 0) hg_key_frames(s_.doc(), HG_TARGET_NODE, selected ? selected : -1, f.data(), n);
    return f;
}

// ------------------------------------------------------------------ actions
bool Viewport3D::requireSelection(Feedback& fb) {
    if (selected) return true;
    fb.status = tr("Select an object first");
    return false;
}

std::vector<int> Viewport3D::selection() const {
    std::vector<int> out;
    if (!selected) return out;
    out.push_back(selected);
    // `selected` set directly (outliner, undo, older callers): a single selection.
    if (std::find(selection_.begin(), selection_.end(), selected) == selection_.end()) return out;
    std::vector<int> ids = nodeIds();
    for (int id : selection_)
        if (id != selected && std::find(ids.begin(), ids.end(), id) != ids.end()) out.push_back(id);
    return out;
}

bool Viewport3D::isSelected(int id) const {
    if (id <= 0) return false;
    auto sel = selection();
    return std::find(sel.begin(), sel.end(), id) != sel.end();
}

Feedback Viewport3D::setSelection(const std::vector<int>& ids, int active) {
    Feedback fb;
    std::vector<int> all = nodeIds();
    selection_.clear();
    for (int id : ids)
        if (id > 0 && std::find(all.begin(), all.end(), id) != all.end() &&
            std::find(selection_.begin(), selection_.end(), id) == selection_.end())
            selection_.push_back(id);
    if (active <= 0 || std::find(selection_.begin(), selection_.end(), active) == selection_.end())
        active = selection_.empty() ? 0 : selection_.back();
    selected = active;
    fb.render = fb.panels = true;
    if (selection_.size() > 1) fb.status = format(tr("{count} objects selected"), {{"count", std::to_string(selection_.size())}});
    else if (selected) fb.status = format(tr("Selected {name}"), {{"name", nodeName(selected)}});
    return fb;
}

Feedback Viewport3D::select(int id) { return setSelection(id > 0 ? std::vector<int>{id} : std::vector<int>(), id); }

Feedback Viewport3D::toggleSelect(int id) {
    std::vector<int> cur = selection();
    auto it = std::find(cur.begin(), cur.end(), id);
    if (it != cur.end()) {
        cur.erase(it);
        return setSelection(cur, cur.empty() ? 0 : cur.front());
    }
    cur.push_back(id);
    return setSelection(cur, id);
}

Feedback Viewport3D::selectAll() { return setSelection(nodeIds(), selected); }

bool Viewport3D::boxRect(int r[4]) const {
    if (drag_ != Drag::Box) return false;
    r[0] = std::min(pressX_, boxX1_); r[1] = std::min(pressY_, boxY1_);
    r[2] = std::max(pressX_, boxX1_); r[3] = std::max(pressY_, boxY1_);
    return true;
}

std::array<float, 9> Viewport3D::nodeTransform(int id) const {
    std::array<float, 9> v{};
    if (s_.animated()) hg3_node_eval_transform(s_.doc(), id, s_.frame, v.data());
    else hg3_node_get_transform(s_.doc(), id, v.data());
    return v;
}

bool Viewport3D::hoverGrid(float& gx, float& gz) const {
    if (!hover_) return false;
    V3 o, d;
    if (!cameraRay(static_cast<float>(hx_), static_cast<float>(hy_), o, d) || std::fabs(d.y) < 1e-6f) return false;
    float t = -o.y / d.y;  // ground grid: y = 0
    if (t <= 0) return false;
    gx = o.x + d.x * t;
    gz = o.z + d.z * t;
    return true;
}

std::string Viewport3D::locationText() const {
    if (!hover_) return std::string();
    float gx, gz;
    if (!hoverGrid(gx, gz)) return "X \xE2\x80\x93  Z \xE2\x80\x93";  // above the horizon
    char buf[64];
    std::snprintf(buf, sizeof buf, "X %.2f  Z %.2f", gx + 0.0f, gz + 0.0f);
    std::string s = buf;
    for (size_t p; (p = s.find("-0.00")) != std::string::npos;) s.replace(p, 5, "0.00");
    return s;
}

Feedback Viewport3D::addPrimitive(int prim) {
    Feedback fb;
    if (prim < 0 || prim > 6) return fb;
    s_.pushUndo();
    int id = hg3_add_primitive(s_.doc(), prim, kDefaultDetail[prim], "");
    if (id <= 0) { fb.status = lastEngineError(); return fb; }
    if (prim == HG_PRIM_PLANE) {
        float xf[9] = {0, 0, 0, 0, 0, 0, 2, 2, 2};
        hg3_node_set_transform(s_.doc(), id, xf);
    }
    selected = id;
    if (hg3_node_count(s_.doc()) == 1) hg3_camera_frame(s_.doc(), 0);
    fb.render = fb.panels = fb.dirty = true;
    fb.status = format(tr("Added {name}"), {{"name", nodeName(id)}});
    return fb;
}

Feedback Viewport3D::duplicate() {
    Feedback fb;
    if (!requireSelection(fb)) return fb;
    s_.pushUndo();
    std::vector<int> copies;
    int active = 0;
    for (int id : selection()) {
        int c = hg3_node_duplicate(s_.doc(), id);
        if (c <= 0) continue;
        copies.push_back(c);
        if (id == selected) active = c;
    }
    fb.merge(setSelection(copies, active));  // the copies become the selection
    fb.render = fb.panels = fb.dirty = true;
    fb.status = tr("Duplicated");
    return fb;
}

Feedback Viewport3D::deleteSelected() {
    Feedback fb;
    if (!requireSelection(fb)) return fb;
    s_.pushUndo();
    std::vector<int> sel = selection();
    std::string name = nodeName(selected);
    for (int id : sel) hg3_node_delete(s_.doc(), id);
    selection_.clear();
    selected = 0;
    fb.render = fb.panels = fb.dirty = true;
    fb.status = sel.size() > 1 ? format(tr("Deleted {count} objects"), {{"count", std::to_string(sel.size())}})
                               : format(tr("Deleted {name}"), {{"name", name}});
    return fb;
}

int Viewport3D::subdivideResultTriangles() const {
    long long total = 0;
    for (int id : selection()) {
        int v = 0, t = 0;
        hg3_mesh_stats(s_.doc(), id, &v, &t);
        total += static_cast<long long>(t) * 4;
    }
    return total > 2000000000LL ? 2000000000 : static_cast<int>(total);
}

Feedback Viewport3D::subdivide() {
    Feedback fb;
    if (!requireSelection(fb)) return fb;
    s_.pushUndo();
    long long total = 0;
    for (int id : selection()) {
        int tris = hg3_subdivide(s_.doc(), id);
        if (tris < 0) {
            hg_undo(s_.doc());
            fb.status = lastEngineError();
            fb.render = fb.panels = true;
            return fb;
        }
        total += tris;
    }
    fb.render = fb.panels = fb.dirty = true;
    fb.status = format(tr("Subdivided: {count} triangles"), {{"count", fmtNumber(total)}});
    return fb;
}

Feedback Viewport3D::smooth() {
    Feedback fb;
    if (!requireSelection(fb)) return fb;
    s_.pushUndo();
    for (int id : selection()) hg3_smooth(s_.doc(), id, 2, 0.5f);
    fb.render = fb.panels = fb.dirty = true;
    fb.status = tr("Smoothed mesh");
    return fb;
}

Feedback Viewport3D::frameSelected() {
    hg3_camera_frame(s_.doc(), selected);
    Feedback fb;
    fb.render = true;
    return fb;
}

Feedback Viewport3D::frameAll() {
    hg3_camera_frame(s_.doc(), 0);
    Feedback fb;
    fb.render = true;
    return fb;
}

Feedback Viewport3D::toggleVisible() {
    Feedback fb;
    if (!requireSelection(fb)) return fb;
    s_.pushUndo();
    int show = nodeVisible(selected) ? 0 : 1;  // all follow the active object
    for (int id : selection()) hg3_node_set_visible(s_.doc(), id, show);
    fb.render = fb.panels = fb.dirty = true;
    return fb;
}

Feedback Viewport3D::rename(const std::string& name) {
    Feedback fb;
    if (!requireSelection(fb) || name.empty()) return fb;
    s_.pushUndo();
    hg3_node_set_name(s_.doc(), selected, name.c_str());
    fb.panels = fb.dirty = true;
    return fb;
}

void Viewport3D::setTransformInternal(int id, const std::array<float, 9>& nv, const std::array<float, 9>& cur) {
    // Auto-key rule (same as the Python editor): animated channels get a key at the
    // current frame, un-animated channels change the rest pose.
    if (!s_.animated()) {
        hg3_node_set_transform(s_.doc(), id, nv.data());
        return;
    }
    std::array<float, 9> rest{};
    hg3_node_get_transform(s_.doc(), id, rest.data());
    for (int i = 0; i < 9; ++i) {
        if (std::fabs(nv[i] - cur[i]) < 1e-7f) continue;
        if (hg_track_exists(s_.doc(), HG_TARGET_NODE, id, kNodeProps[i]) == 1)
            hg_key_set(s_.doc(), HG_TARGET_NODE, id, kNodeProps[i], s_.frame, nv[i], keyInterp);
        else
            rest[i] = nv[i];
    }
    hg3_node_set_transform(s_.doc(), id, rest.data());
}

Feedback Viewport3D::applyTransform(const std::array<float, 9>& values) {
    Feedback fb;
    if (!selected) return fb;
    auto cur = displayedTransform();
    bool same = true;
    for (int i = 0; i < 9; ++i) {
        if (!std::isfinite(values[i])) return fb;
        if (std::fabs(values[i] - cur[i]) > 1e-6f) same = false;
    }
    if (same) return fb;
    s_.pushUndo();
    // The fields show the active object. With several objects selected, each changed field
    // moves / rotates / scales all of them by the same amount, keeping their arrangement.
    for (int id : selection()) {
        if (id == selected) { setTransformInternal(id, values, cur); continue; }
        auto other = nodeTransform(id);
        auto nv = other;
        for (int i = 0; i < 9; ++i)
            if (std::fabs(values[i] - cur[i]) > 1e-6f) nv[i] = other[i] + (values[i] - cur[i]);
        setTransformInternal(id, nv, other);
    }
    fb.render = fb.panels = fb.dirty = true;
    fb.status = tr("Transform updated");
    return fb;
}

Feedback Viewport3D::setMaterialColor(float r, float g, float b) {
    Feedback fb;
    if (!selected) return fb;
    auto m = material();
    s_.pushUndo();
    for (int id : selection()) {
        std::array<float, 7> mm{};
        hg3_node_get_material(s_.doc(), id, mm.data());
        mm[0] = r; mm[1] = g; mm[2] = b;
        hg3_node_set_material(s_.doc(), id, mm.data());
    }
    (void)m;
    fb.render = fb.panels = fb.dirty = true;
    fb.status = tr("Material updated");
    return fb;
}

Feedback Viewport3D::setMaterialParams(float roughness, float metallic, float emission) {
    Feedback fb;
    if (!selected) return fb;
    auto m = material();
    s_.pushUndo();
    for (int id : selection()) {
        std::array<float, 7> mm{};
        hg3_node_get_material(s_.doc(), id, mm.data());
        mm[4] = roughness; mm[5] = metallic; mm[6] = emission;
        hg3_node_set_material(s_.doc(), id, mm.data());
    }
    (void)m;
    if (shading == HG_SHADE_SOLID) shading = HG_SHADE_LIT;  // make the change visible
    fb.render = fb.panels = fb.dirty = true;
    fb.status = tr("Material updated");
    return fb;
}

Feedback Viewport3D::keySelected(float frame) {
    Feedback fb;
    if (!requireSelection(fb)) return fb;
    s_.pushUndo();
    for (int id : selection()) {
        std::array<float, 9> v{};
        hg3_node_eval_transform(s_.doc(), id, frame, v.data());  // key what the user sees
        for (int i = 0; i < 9; ++i) hg_key_set(s_.doc(), HG_TARGET_NODE, id, kNodeProps[i], frame, v[i], keyInterp);
    }
    fb.render = fb.panels = fb.dirty = true;
    fb.status = format(tr("Keyed {name} at frame {frame}"),
                       {{"name", nodeName(selected)}, {"frame", std::to_string(static_cast<int>(frame))}});
    return fb;
}

Feedback Viewport3D::keyCamera(float frame) {
    Feedback fb;
    s_.pushUndo();
    hg_key_transform(s_.doc(), HG_TARGET_CAMERA, 0, frame, keyInterp);
    fb.panels = fb.dirty = true;
    fb.status = format(tr("Keyed render camera at frame {frame} (used by Render Animation)"),
                       {{"frame", std::to_string(static_cast<int>(frame))}});
    return fb;
}

Feedback Viewport3D::deleteKey(float frame) {
    Feedback fb;
    if (!requireSelection(fb)) return fb;
    s_.pushUndo();
    int n = 0;
    for (int id : selection()) {
        int k = hg_key_delete(s_.doc(), HG_TARGET_NODE, id, -1, frame);
        if (k > 0) n += k;
    }
    fb.render = fb.panels = fb.dirty = true;
    fb.status = format(tr("Removed {count} key(s) at frame {frame}"),
                       {{"count", std::to_string(n < 0 ? 0 : n)}, {"frame", std::to_string(static_cast<int>(frame))}});
    return fb;
}

Feedback Viewport3D::importObj(const std::string& path) {
    Feedback fb;
    s_.pushUndo();
    std::string name = std::filesystem::u8path(path).stem().u8string();
    int id = hg3_import_obj(s_.doc(), path.c_str(), name.c_str());
    if (id <= 0) {
        hg_undo(s_.doc());
        fb.status = lastEngineError();
        return fb;
    }
    selected = id;
    hg3_camera_frame(s_.doc(), id);
    fb.render = fb.panels = fb.dirty = true;
    fb.status = format(tr("Imported {name}"), {{"name", std::filesystem::u8path(path).filename().u8string()}});
    return fb;
}

Feedback Viewport3D::exportObj(const std::string& path) {
    Feedback fb;
    int n = hg3_export_obj(s_.doc(), path.c_str(), 0);
    if (n < 0) { fb.status = lastEngineError(); return fb; }
    fb.status = format(tr("Exported {count} object(s) to {name}"),
                       {{"count", std::to_string(n)}, {"name", std::filesystem::u8path(path).filename().u8string()}});
    return fb;
}

Feedback Viewport3D::setMode(Mode m) {
    mode = m;
    Feedback fb;
    fb.render = true;
    fb.status = m == Mode::Sculpt ? tr("Sculpt: drag on a mesh (Ctrl inverts). Subdivide for more detail.")
                                  : tr("Object: click to select, drag the selection to move it.");
    return fb;
}

// ------------------------------------------------------------------ camera math
bool Viewport3D::cameraRay(float x, float y, V3& origin, V3& dir) const {
    float cam[10];
    hg3_camera_get(s_.doc(), cam);
    V3 pos{cam[0], cam[1], cam[2]}, tgt{cam[3], cam[4], cam[5]}, up{cam[6], cam[7], cam[8]};
    auto sub = [](V3 a, V3 b) { return V3{a.x - b.x, a.y - b.y, a.z - b.z}; };
    auto dot = [](V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    auto cross = [](V3 a, V3 b) { return V3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
    auto norm = [&](V3 a) { float l = std::sqrt(dot(a, a)); return l > 1e-12f ? V3{a.x / l, a.y / l, a.z / l} : V3{0, 0, 0}; };
    V3 f = norm(sub(tgt, pos));
    V3 s = norm(cross(f, up));
    V3 u = cross(s, f);
    float th = std::tan(cam[9] * 3.14159265f / 360.0f);
    float aspect = static_cast<float>(w_) / static_cast<float>(h_);
    float nx = (x / w_) * 2 - 1, ny = 1 - (y / h_) * 2;
    dir = norm(V3{f.x + s.x * nx * th * aspect + u.x * ny * th, f.y + s.y * nx * th * aspect + u.y * ny * th,
                  f.z + s.z * nx * th * aspect + u.z * ny * th});
    origin = pos;
    return dot(dir, dir) > 0.5f;
}

bool Viewport3D::viewPlanePoint(int x, int y, const V3& anchor, V3& out) const {
    float cam[10];
    hg3_camera_get(s_.doc(), cam);
    V3 pos{cam[0], cam[1], cam[2]}, tgt{cam[3], cam[4], cam[5]}, up{cam[6], cam[7], cam[8]};
    auto sub = [](V3 a, V3 b) { return V3{a.x - b.x, a.y - b.y, a.z - b.z}; };
    auto dot = [](V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    auto cross = [](V3 a, V3 b) { return V3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
    auto norm = [&](V3 a) { float l = std::sqrt(dot(a, a)); return l > 1e-12f ? V3{a.x / l, a.y / l, a.z / l} : V3{0, 0, 0}; };
    V3 f = norm(sub(tgt, pos));
    V3 s = norm(cross(f, up));
    V3 u = cross(s, f);
    float th = std::tan(cam[9] * 3.14159265f / 360.0f);
    float aspect = static_cast<float>(w_) / static_cast<float>(h_);
    float nx = (static_cast<float>(x) / w_) * 2 - 1, ny = 1 - (static_cast<float>(y) / h_) * 2;
    V3 d = norm(V3{f.x + s.x * nx * th * aspect + u.x * ny * th, f.y + s.y * nx * th * aspect + u.y * ny * th,
                   f.z + s.z * nx * th * aspect + u.z * ny * th});
    float denom = dot(d, f);
    if (std::fabs(denom) < 1e-9f) return false;
    float t = dot(sub(anchor, pos), f) / denom;
    if (t <= 0) return false;
    out = V3{pos.x + d.x * t, pos.y + d.y * t, pos.z + d.z * t};
    return true;
}

float Viewport3D::worldRadius(const V3& p) const {
    float cam[10];
    hg3_camera_get(s_.doc(), cam);
    float dx = p.x - cam[0], dy = p.y - cam[1], dz = p.z - cam[2];
    float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    return brushRadiusPx * dist * 2.0f * std::tan(cam[9] * 3.14159265f / 360.0f) / static_cast<float>(h_);
}

Feedback Viewport3D::dab(const V3& pos, const V3& normal) {
    float c[3] = {pos.x, pos.y, pos.z}, n[3] = {normal.x, normal.y, normal.z}, g[3] = {0, 0, 0};
    hg3_sculpt(s_.doc(), s_.frame, dragNode_, brush, c, n, g, worldRadius(pos), brushStrength,
               (strokeInvert_ ? HG_SCULPT_INVERT : 0) | (symmetry ? HG_SCULPT_SYMMETRY_X : 0));
    ++dabs_;
    Feedback fb;
    fb.render = fb.dirty = true;
    return fb;
}

// ------------------------------------------------------------------ input
Feedback Viewport3D::mouseDown(MouseButton b, int x, int y, Mods m) {
    Feedback fb;
    lastX_ = x; lastY_ = y;
    pressX_ = boxX1_ = x; pressY_ = boxY1_ = y;
    pressMods_ = m;
    rightPending_ = false;
    if (b != MouseButton::Left || m.alt) {  // MMB/RMB (or Alt+LMB) navigate
        drag_ = Drag::Nav;
        rightPending_ = b == MouseButton::Right;  // a right click without dragging opens the item menu
        return fb;
    }
    float hit[7];
    if (mode == Mode::Sculpt) {
        int node = hg3_pick(s_.doc(), s_.frame, static_cast<float>(x), static_cast<float>(y), w_, h_, selected, hit);
        if (node <= 0 && selected) node = hg3_pick(s_.doc(), s_.frame, static_cast<float>(x), static_cast<float>(y), w_, h_, 0, hit);
        if (node <= 0) { drag_ = Drag::None; return fb; }
        if (node != selected) { selected = node; fb.panels = true; }
        s_.pushUndo();
        drag_ = Drag::Sculpt;
        dragNode_ = node;
        strokeInvert_ = brushInvert != m.ctrl;
        dabs_ = 0;
        last_ = anchor_ = V3{hit[0], hit[1], hit[2]};
        normal_ = V3{hit[3], hit[4], hit[5]};
        if (brush != HG_BRUSH_GRAB) fb.merge(dab(last_, normal_));
        return fb;
    }
    int node = hg3_pick(s_.doc(), s_.frame, static_cast<float>(x), static_cast<float>(y), w_, h_, 0, hit);
    bool additive = m.shift || m.ctrl;
    if (node <= 0) {
        drag_ = Drag::Box;  // rubber band; a plain click on empty space clears the selection on release
        fb.overlay = true;
        return fb;
    }
    if (additive) {  // Shift/Ctrl+click adds or removes one object
        drag_ = Drag::None;
        return fb.merge(toggleSelect(node));
    }
    if (!isSelected(node)) fb.merge(select(node));
    else if (node != selected) { selected = node; fb.render = fb.panels = true; }  // keep the group, change the active one
    drag_ = Drag::Move;
    dragNode_ = node;
    anchor_ = V3{hit[0], hit[1], hit[2]};
    moved_ = false;
    return fb;
}

Feedback Viewport3D::mouseMove(int x, int y, Mods m, bool anyButtonDown) {
    Feedback fb;
    hover_ = true;
    hx_ = x; hy_ = y;
    fb.overlay = true;  // brush ring / grid location readout follow the cursor (no scene re-render)
    if (!anyButtonDown || drag_ == Drag::None) return fb;
    if (drag_ == Drag::Box) {
        boxX1_ = x; boxY1_ = y;
        return fb;
    }
    if (drag_ == Drag::Nav) {
        if (rightPending_) {
            if (std::abs(x - pressX_) + std::abs(y - pressY_) < 4) return fb;  // still a click
            rightPending_ = false;
        }
        int dx = x - lastX_, dy = y - lastY_;
        lastX_ = x; lastY_ = y;
        if (m.shift) hg3_camera_pan(s_.doc(), static_cast<float>(dx) / h_, static_cast<float>(dy) / h_);
        else hg3_camera_orbit(s_.doc(), dx * 0.4f, dy * 0.4f);
        fb.render = true;
        return fb;
    }
    if (drag_ == Drag::Move) {
        V3 p;
        if (!viewPlanePoint(x, y, anchor_, p)) return fb;
        if (!moved_) { s_.pushUndo(); moved_ = true; }
        for (int id : selection()) {  // the whole selection moves together
            auto xf = nodeTransform(id);
            auto nv = xf;
            nv[0] += p.x - anchor_.x; nv[1] += p.y - anchor_.y; nv[2] += p.z - anchor_.z;
            setTransformInternal(id, nv, xf);
        }
        anchor_ = p;
        fb.render = fb.panels = fb.dirty = true;
        return fb;
    }
    // Sculpt
    if (brush == HG_BRUSH_GRAB) {
        V3 p;
        if (!viewPlanePoint(x, y, anchor_, p)) return fb;
        float c[3] = {anchor_.x, anchor_.y, anchor_.z}, n[3] = {normal_.x, normal_.y, normal_.z};
        float g[3] = {p.x - anchor_.x, p.y - anchor_.y, p.z - anchor_.z};
        hg3_sculpt(s_.doc(), s_.frame, dragNode_, HG_BRUSH_GRAB, c, n, g, worldRadius(anchor_), 1.0f,
                   symmetry ? HG_SCULPT_SYMMETRY_X : 0);
        anchor_ = p;
        ++dabs_;
        fb.render = fb.dirty = true;
        return fb;
    }
    float hit[7];
    if (hg3_pick(s_.doc(), s_.frame, static_cast<float>(x), static_cast<float>(y), w_, h_, dragNode_, hit) <= 0) return fb;
    V3 pos{hit[0], hit[1], hit[2]};
    float dx = pos.x - last_.x, dy = pos.y - last_.y, dz = pos.z - last_.z;
    // Space dabs along the stroke by a fraction of the brush radius.
    if (std::sqrt(dx * dx + dy * dy + dz * dz) < worldRadius(pos) * 0.2f) return fb;
    fb.merge(dab(pos, V3{hit[3], hit[4], hit[5]}));
    last_ = pos;
    return fb;
}

Feedback Viewport3D::mouseUp(int x, int y) {
    Feedback fb;
    Drag d = drag_;
    drag_ = Drag::None;
    if (d == Drag::Nav && rightPending_) {
        // Right click: the item menu. An unselected object under the cursor becomes the selection.
        rightPending_ = false;
        float hit[7];
        contextNode_ = hg3_pick(s_.doc(), s_.frame, static_cast<float>(x), static_cast<float>(y), w_, h_, 0, hit);
        if (contextNode_ < 0) contextNode_ = 0;
        if (contextNode_ > 0 && mode == Mode::Object && !isSelected(contextNode_)) fb.merge(select(contextNode_));
        fb.contextMenu = true;
        fb.menuX = x;
        fb.menuY = y;
        return fb;
    }
    if (d == Drag::Box) {
        boxX1_ = x; boxY1_ = y;
        bool additive = pressMods_.shift || pressMods_.ctrl;
        int r[4] = {std::min(pressX_, x), std::min(pressY_, y), std::max(pressX_, x), std::max(pressY_, y)};
        fb.overlay = true;
        if (r[2] - r[0] < 4 && r[3] - r[1] < 4) {  // a click on empty space
            if (!additive) fb.merge(select(0));
            return fb;
        }
        // Objects whose origin projects into the box.
        std::vector<int> picked = additive ? selection() : std::vector<int>();
        for (int id : nodeIds()) {
            if (!nodeVisible(id)) continue;
            auto xf = nodeTransform(id);
            float pos[3] = {xf[0], xf[1], xf[2]}, sxy[2];
            if (hg3_project(s_.doc(), s_.frame, pos, w_, h_, sxy) <= 0) continue;  // behind the camera
            if (sxy[0] >= r[0] && sxy[0] <= r[2] && sxy[1] >= r[1] && sxy[1] <= r[3] &&
                std::find(picked.begin(), picked.end(), id) == picked.end())
                picked.push_back(id);
        }
        return fb.merge(setSelection(picked, additive ? selected : 0));
    }
    if (d == Drag::Sculpt) {
        fb.panels = true;
        fb.status = format(tr("Sculpted with {brush} ({count} dabs)"),
                           {{"brush", tr(brushNames()[brush])}, {"count", std::to_string(dabs_)}});
    } else if (d == Drag::Move && moved_) {
        size_t n = selection().size();
        fb.status = n > 1 ? format(tr("Moved {count} objects"), {{"count", std::to_string(n)}})
                          : format(tr("Moved {name}"), {{"name", nodeName(dragNode_)}});
    }
    return fb;
}

Feedback Viewport3D::wheel(int steps) {
    for (int i = 0; i < (steps < 0 ? -steps : steps); ++i) hg3_camera_dolly(s_.doc(), steps > 0 ? 0.88f : 1.0f / 0.88f);
    Feedback fb;
    fb.render = true;
    return fb;
}

Feedback Viewport3D::mouseLeave() {
    hover_ = false;
    Feedback fb;
    fb.overlay = true;  // hide the brush ring and the location readout
    return fb;
}

Feedback Viewport3D::resizeBrush(float factor) {
    int r = static_cast<int>(brushRadiusPx * factor);
    brushRadiusPx = r < 4 ? 4 : (r > 300 ? 300 : r);
    Feedback fb;
    fb.render = fb.panels = true;
    return fb;
}

}  // namespace haba
