#include "Document.h"
#include "HababIO.h"

namespace hg {

Document::Document(DocType t) : type(t) {
    meta["generator"] = "QuantaHaba habagfx";
    if (isAnimated(t)) {
        timeline.fps = 24.0f;
        timeline.startFrame = 0;
        timeline.endFrame = 96;
    }
}

void applyProperty(Node& n, Prop p, float v) {
    switch (p) {
        case Prop::TX: n.translate.x = v; break;
        case Prop::TY: n.translate.y = v; break;
        case Prop::TZ: n.translate.z = v; break;
        case Prop::RX: n.rotate.x = v; break;
        case Prop::RY: n.rotate.y = v; break;
        case Prop::RZ: n.rotate.z = v; break;
        case Prop::SX: n.scale.x = v; break;
        case Prop::SY: n.scale.y = v; break;
        case Prop::SZ: n.scale.z = v; break;
        case Prop::ColorR: n.material.baseColor.r = v; break;
        case Prop::ColorG: n.material.baseColor.g = v; break;
        case Prop::ColorB: n.material.baseColor.b = v; break;
        case Prop::ColorA: case Prop::Opacity: n.material.baseColor.a = v; break;
        case Prop::Visible: n.visible = v >= 0.5f; break;
        default: break;
    }
}

bool readProperty(const Node& n, Prop p, float& v) {
    switch (p) {
        case Prop::TX: v = n.translate.x; return true;
        case Prop::TY: v = n.translate.y; return true;
        case Prop::TZ: v = n.translate.z; return true;
        case Prop::RX: v = n.rotate.x; return true;
        case Prop::RY: v = n.rotate.y; return true;
        case Prop::RZ: v = n.rotate.z; return true;
        case Prop::SX: v = n.scale.x; return true;
        case Prop::SY: v = n.scale.y; return true;
        case Prop::SZ: v = n.scale.z; return true;
        case Prop::ColorR: v = n.material.baseColor.r; return true;
        case Prop::ColorG: v = n.material.baseColor.g; return true;
        case Prop::ColorB: v = n.material.baseColor.b; return true;
        case Prop::ColorA: case Prop::Opacity: v = n.material.baseColor.a; return true;
        case Prop::Visible: v = n.visible ? 1.0f : 0.0f; return true;
        default: return false;
    }
}

void applyProperty(Camera& c, Prop p, float v) {
    switch (p) {
        case Prop::CamPX: c.position.x = v; break;
        case Prop::CamPY: c.position.y = v; break;
        case Prop::CamPZ: c.position.z = v; break;
        case Prop::CamTX: c.target.x = v; break;
        case Prop::CamTY: c.target.y = v; break;
        case Prop::CamTZ: c.target.z = v; break;
        case Prop::CamFov: c.fovY = clampf(v, 5.0f, 150.0f); break;
        default: break;
    }
}

bool readProperty(const Camera& c, Prop p, float& v) {
    switch (p) {
        case Prop::CamPX: v = c.position.x; return true;
        case Prop::CamPY: v = c.position.y; return true;
        case Prop::CamPZ: v = c.position.z; return true;
        case Prop::CamTX: v = c.target.x; return true;
        case Prop::CamTY: v = c.target.y; return true;
        case Prop::CamTZ: v = c.target.z; return true;
        case Prop::CamFov: v = c.fovY; return true;
        default: return false;
    }
}

void applyProperty(Shape& s, Prop p, float v) {
    switch (p) {
        case Prop::TX: s.xf.tx = v; break;
        case Prop::TY: s.xf.ty = v; break;
        case Prop::RZ: case Prop::Rotation2D: s.xf.rotation = v; break;
        case Prop::SX: s.xf.sx = v; break;
        case Prop::SY: s.xf.sy = v; break;
        case Prop::ColorR: s.fill.r = v; break;
        case Prop::ColorG: s.fill.g = v; break;
        case Prop::ColorB: s.fill.b = v; break;
        case Prop::ColorA: s.fill.a = v; break;
        case Prop::Opacity: s.opacity = clampf(v, 0.0f, 1.0f); break;
        case Prop::StrokeWidth: s.strokeWidth = std::max(0.0f, v); break;
        case Prop::StrokeR: s.stroke.r = v; break;
        case Prop::StrokeG: s.stroke.g = v; break;
        case Prop::StrokeB: s.stroke.b = v; break;
        case Prop::StrokeA: s.stroke.a = v; break;
        default: break;
    }
}

bool readProperty(const Shape& s, Prop p, float& v) {
    switch (p) {
        case Prop::TX: v = s.xf.tx; return true;
        case Prop::TY: v = s.xf.ty; return true;
        case Prop::RZ: case Prop::Rotation2D: v = s.xf.rotation; return true;
        case Prop::SX: v = s.xf.sx; return true;
        case Prop::SY: v = s.xf.sy; return true;
        case Prop::ColorR: v = s.fill.r; return true;
        case Prop::ColorG: v = s.fill.g; return true;
        case Prop::ColorB: v = s.fill.b; return true;
        case Prop::ColorA: v = s.fill.a; return true;
        case Prop::Opacity: v = s.opacity; return true;
        case Prop::StrokeWidth: v = s.strokeWidth; return true;
        case Prop::StrokeR: v = s.stroke.r; return true;
        case Prop::StrokeG: v = s.stroke.g; return true;
        case Prop::StrokeB: v = s.stroke.b; return true;
        case Prop::StrokeA: v = s.stroke.a; return true;
        default: return false;
    }
}

Scene3D Document::evaluateScene(float frame) const {
    Scene3D out = scene;  // meshes are shared_ptr: cheap copy
    if (!isAnimated(type)) return out;
    for (const auto& t : timeline.tracks) {
        if (t.keys.empty()) continue;
        float v = t.evaluate(frame);
        if (t.kind == TargetKind::Node) {
            if (Node* n = out.findNode(t.targetId)) applyProperty(*n, t.prop, v);
        } else if (t.kind == TargetKind::Camera) {
            applyProperty(out.camera, t.prop, v);
        }
    }
    return out;
}

Canvas2D Document::evaluateCanvas(float frame) const {
    Canvas2D out = canvas;
    if (!isAnimated(type)) return out;
    for (const auto& t : timeline.tracks) {
        if (t.keys.empty() || t.kind != TargetKind::Shape) continue;
        if (Shape* s = out.findShape(t.targetId)) applyProperty(*s, t.prop, t.evaluate(frame));
    }
    return out;
}

bool Document::getProperty(TargetKind kind, uint32_t id, Prop p, float& out) const {
    switch (kind) {
        case TargetKind::Node: { const Node* n = scene.findNode(id); return n && readProperty(*n, p, out); }
        case TargetKind::Camera: return readProperty(scene.camera, p, out);
        case TargetKind::Shape: { const Shape* s = canvas.findShape(id); return s && readProperty(*s, p, out); }
    }
    return false;
}

bool Document::setProperty(TargetKind kind, uint32_t id, Prop p, float value) {
    switch (kind) {
        case TargetKind::Node: { Node* n = scene.findNode(id); if (!n) return false; applyProperty(*n, p, value); return true; }
        case TargetKind::Camera: applyProperty(scene.camera, p, value); return true;
        case TargetKind::Shape: { Shape* s = canvas.findShape(id); if (!s) return false; applyProperty(*s, p, value); return true; }
    }
    return false;
}

int Document::keyTransform(TargetKind kind, uint32_t id, float frame, Interp interp) {
    static const Prop nodeProps[] = {Prop::TX, Prop::TY, Prop::TZ, Prop::RX, Prop::RY, Prop::RZ, Prop::SX, Prop::SY, Prop::SZ};
    static const Prop camProps[] = {Prop::CamPX, Prop::CamPY, Prop::CamPZ, Prop::CamTX, Prop::CamTY, Prop::CamTZ};
    static const Prop shapeProps[] = {Prop::TX, Prop::TY, Prop::Rotation2D, Prop::SX, Prop::SY, Prop::Opacity};
    const Prop* props = nodeProps;
    size_t n = 9;
    if (kind == TargetKind::Camera) { props = camProps; n = 6; id = 0; }
    if (kind == TargetKind::Shape) { props = shapeProps; n = 6; }
    int count = 0;
    for (size_t i = 0; i < n; ++i) {
        float v;
        if (!getProperty(kind, id, props[i], v)) continue;
        timeline.setKey(kind, id, props[i], frame, v, interp);
        ++count;
    }
    return count;
}

void Document::restoreKeepingView(Document&& restored) {
    // The viewport camera is navigation state, not an edit: keep it across undo/redo.
    Camera cam = scene.camera;
    auto u = std::move(undo_);
    auto r = std::move(redo_);
    *this = std::move(restored);
    scene.camera = cam;
    undo_ = std::move(u);
    redo_ = std::move(r);
}

void Document::pushUndo() {
    std::vector<uint8_t> snap;
    std::string err;
    if (!HababIO::writeToMemory(*this, snap, err)) return;
    undo_.push_back(std::move(snap));
    if (undo_.size() > kMaxUndo) undo_.pop_front();
    redo_.clear();
}

bool Document::undo() {
    std::vector<uint8_t> cur;
    std::string err;
    bool haveCur = HababIO::writeToMemory(*this, cur, err);  // may fail if the live state is invalid
    Document restored;
    // Unreadable snapshots are dropped so older, valid ones stay reachable.
    while (!undo_.empty() && !HababIO::readFromMemory(undo_.back(), restored, err)) undo_.pop_back();
    if (undo_.empty()) return false;
    undo_.pop_back();
    if (haveCur) redo_.push_back(std::move(cur));
    else redo_.clear();  // the current state cannot be serialized, so it cannot be redone
    restoreKeepingView(std::move(restored));
    return true;
}

bool Document::redo() {
    std::vector<uint8_t> cur;
    std::string err;
    bool haveCur = HababIO::writeToMemory(*this, cur, err);
    Document restored;
    while (!redo_.empty() && !HababIO::readFromMemory(redo_.back(), restored, err)) redo_.pop_back();
    if (redo_.empty()) return false;
    redo_.pop_back();
    if (haveCur) undo_.push_back(std::move(cur));
    else undo_.clear();
    restoreKeepingView(std::move(restored));
    return true;
}

} // namespace hg
