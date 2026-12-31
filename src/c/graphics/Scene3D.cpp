#include "Scene3D.h"
#include <set>

namespace hg {

void Camera::orbit(float yawDeg, float pitchDeg) {
    Vec3 off = position - target;
    float r = length(off);
    if (r < 1e-6f) return;
    float yaw = std::atan2(off.x, off.z);
    float pitch = std::asin(clampf(off.y / r, -1.0f, 1.0f));
    yaw -= radians(yawDeg);
    pitch = clampf(pitch + radians(pitchDeg), radians(-89.0f), radians(89.0f));
    off = Vec3(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)) * r;
    position = target + off;
    up = Vec3(0, 1, 0);
}

void Camera::pan(float dx, float dy) {
    Vec3 f = normalize(target - position);
    Vec3 s = normalize(cross(f, up));
    Vec3 u = cross(s, f);
    float dist = length(target - position);
    float h = 2.0f * dist * std::tan(radians(fovY) * 0.5f);
    Vec3 d = s * (-dx * h) + u * (dy * h);
    position += d;
    target += d;
}

void Camera::dolly(float factor) {
    Vec3 off = position - target;
    float r = clampf(length(off) * factor, 0.05f, zFar * 0.5f);
    position = target + normalize(off) * r;
}

Ray Camera::rayFromNdc(float nx, float ny, float aspect) const {
    Vec3 f = normalize(target - position);
    Vec3 s = normalize(cross(f, up));
    Vec3 u = cross(s, f);
    float th = std::tan(radians(fovY) * 0.5f);
    Ray r;
    r.o = position;
    r.d = normalize(f + s * (nx * th * aspect) + u * (ny * th));
    return r;
}

Scene3D::Scene3D() { setDefaultLights(); }

void Scene3D::setDefaultLights() {
    lights.clear();
    Light key; key.type = LightType::Directional; key.vector = Vec3(-0.5f, -1.0f, -0.6f); key.intensity = 1.0f;
    key.color = Vec3(1.0f, 0.97f, 0.92f);
    Light fill; fill.type = LightType::Directional; fill.vector = Vec3(0.8f, -0.3f, -0.4f); fill.intensity = 0.35f;
    fill.color = Vec3(0.8f, 0.88f, 1.0f);
    Light rim; rim.type = LightType::Directional; rim.vector = Vec3(0.2f, -0.4f, 1.0f); rim.intensity = 0.4f;
    lights = {key, fill, rim};
}

Node* Scene3D::findNode(uint32_t id) {
    for (auto& n : nodes) if (n.id == id) return &n;
    return nullptr;
}
const Node* Scene3D::findNode(uint32_t id) const {
    for (auto& n : nodes) if (n.id == id) return &n;
    return nullptr;
}
Mesh* Scene3D::meshOf(const Node& n) {
    auto it = meshes.find(static_cast<uint32_t>(n.meshId));
    return (n.meshId >= 0 && it != meshes.end()) ? it->second.get() : nullptr;
}
const Mesh* Scene3D::meshOf(const Node& n) const {
    auto it = meshes.find(static_cast<uint32_t>(n.meshId));
    return (n.meshId >= 0 && it != meshes.end()) ? it->second.get() : nullptr;
}

Mesh* Scene3D::uniqueMeshOf(Node& n) {
    auto it = meshes.find(static_cast<uint32_t>(n.meshId));
    if (n.meshId < 0 || it == meshes.end()) return nullptr;
    // use_count > 1 means an evaluated snapshot or another node shares it.
    int sharers = 0;
    for (const auto& o : nodes) if (o.meshId == n.meshId) ++sharers;
    if (sharers > 1 || it->second.use_count() > 1) {
        auto copy = std::make_shared<Mesh>(*it->second);
        if (sharers > 1) {
            n.meshId = static_cast<int32_t>(addMesh(copy));
            return copy.get();
        }
        it->second = copy;
    }
    return it->second.get();
}

uint32_t Scene3D::addMesh(std::shared_ptr<Mesh> m) {
    uint32_t id = nextMeshId++;
    meshes[id] = std::move(m);
    return id;
}

uint32_t Scene3D::addNode(const std::string& name, uint32_t meshId) {
    Node n;
    n.id = nextNodeId++;
    n.name = name.empty() ? ("Object" + std::to_string(n.id)) : name;
    n.meshId = static_cast<int32_t>(meshId);
    nodes.push_back(n);
    return n.id;
}

bool Scene3D::removeNode(uint32_t id) {
    for (size_t i = 0; i < nodes.size(); ++i)
        if (nodes[i].id == id) {
            nodes.erase(nodes.begin() + static_cast<long>(i));
            collectGarbage();
            return true;
        }
    return false;
}

int64_t Scene3D::duplicateNode(uint32_t id) {
    const Node* src = findNode(id);
    if (!src) return -1;
    Node copy = *src;
    if (const Mesh* m = meshOf(*src)) copy.meshId = static_cast<int32_t>(addMesh(std::make_shared<Mesh>(*m)));
    copy.id = nextNodeId++;
    copy.name = src->name + ".copy";
    copy.translate.x += 0.5f;
    nodes.push_back(copy);
    return copy.id;
}

void Scene3D::collectGarbage() {
    std::set<int32_t> used;
    for (const auto& n : nodes) used.insert(n.meshId);
    for (auto it = meshes.begin(); it != meshes.end();) {
        if (!used.count(static_cast<int32_t>(it->first))) it = meshes.erase(it);
        else ++it;
    }
}

void Scene3D::frameAll() {
    Vec3 bmin(1e30f), bmax(-1e30f);
    bool any = false;
    for (const auto& n : nodes) {
        const Mesh* m = meshOf(n);
        if (!m || !n.visible) continue;
        Mat4 w = n.worldMatrix();
        Vec3 a, b;
        m->bounds(a, b);
        for (int k = 0; k < 8; ++k) {
            Vec3 c((k & 1) ? b.x : a.x, (k & 2) ? b.y : a.y, (k & 4) ? b.z : a.z);
            Vec3 p = w.transformPoint(c);
            bmin = vmin(bmin, p);
            bmax = vmax(bmax, p);
        }
        any = true;
    }
    if (!any) { bmin = Vec3(-1.0f); bmax = Vec3(1.0f); }
    Vec3 center = (bmin + bmax) * 0.5f;
    float radius = std::max(0.5f, length(bmax - bmin) * 0.5f);
    Vec3 dir = normalize(camera.position - camera.target);
    if (length(dir) < 1e-6f) dir = normalize(Vec3(0.6f, 0.45f, 0.9f));
    float dist = radius / std::sin(radians(camera.fovY) * 0.5f);
    camera.target = center;
    camera.position = center + dir * dist;
}

} // namespace hg
