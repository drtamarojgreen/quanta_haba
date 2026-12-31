#include "Canvas2D.h"
#include <algorithm>

namespace hg {

Vec2 Shape::localCenter() const {
    if (type == ShapeType::Rect || type == ShapeType::Ellipse) {
        if (points.size() < 2) return {0, 0};
        return {points[0].x + points[1].x * 0.5f, points[0].y + points[1].y * 0.5f};
    }
    if (points.empty()) return {0, 0};
    Vec2 mn = points[0], mx = points[0];
    for (const auto& p : points) {
        mn = {std::min(mn.x, p.x), std::min(mn.y, p.y)};
        mx = {std::max(mx.x, p.x), std::max(mx.y, p.y)};
    }
    return {(mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f};
}

bool Shape::outline(std::vector<Vec2>& out) const {
    out.clear();
    Vec2 pivot = localCenter();
    bool isClosed = closed;
    std::vector<Vec2> local;
    switch (type) {
        case ShapeType::Rect: {
            if (points.size() < 2) return true;
            float x = points[0].x, y = points[0].y, w = points[1].x, h = points[1].y;
            local = {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}};
            isClosed = true;
            break;
        }
        case ShapeType::Ellipse: {
            if (points.size() < 2) return true;
            float cx = points[0].x + points[1].x * 0.5f, cy = points[0].y + points[1].y * 0.5f;
            float rx = std::fabs(points[1].x) * 0.5f, ry = std::fabs(points[1].y) * 0.5f;
            int seg = toIntClamped((rx + ry) * 0.75f, 24, 256);
            for (int i = 0; i < seg; ++i) {
                float a = 2 * kPi * i / seg;
                local.push_back({cx + rx * std::cos(a), cy + ry * std::sin(a)});
            }
            isClosed = true;
            break;
        }
        case ShapeType::Line: local = points; isClosed = false; break;
        case ShapeType::Polyline: local = points; break;
        case ShapeType::Polygon: local = points; isClosed = true; break;
    }
    out.reserve(local.size());
    for (const auto& p : local) out.push_back(xf.apply(p, pivot));
    return isClosed;
}

Canvas2D::Canvas2D() { addLayer("Layer 1"); }

Layer* Canvas2D::findLayer(uint32_t id) {
    for (auto& l : layers) if (l.id == id) return &l;
    return nullptr;
}
const Layer* Canvas2D::findLayer(uint32_t id) const {
    for (auto& l : layers) if (l.id == id) return &l;
    return nullptr;
}
Shape* Canvas2D::findShape(uint32_t id) {
    for (auto& s : shapes) if (s.id == id) return &s;
    return nullptr;
}
const Shape* Canvas2D::findShape(uint32_t id) const {
    for (auto& s : shapes) if (s.id == id) return &s;
    return nullptr;
}

uint32_t Canvas2D::addLayer(const std::string& name) {
    Layer l;
    l.id = nextLayerId++;
    l.name = name.empty() ? ("Layer " + std::to_string(l.id)) : name;
    layers.push_back(l);
    return l.id;
}

bool Canvas2D::removeLayer(uint32_t id) {
    if (layers.size() <= 1) return false;
    auto it = std::find_if(layers.begin(), layers.end(), [&](const Layer& l) { return l.id == id; });
    if (it == layers.end()) return false;
    layers.erase(it);
    shapes.erase(std::remove_if(shapes.begin(), shapes.end(), [&](const Shape& s) { return s.layerId == id; }),
                 shapes.end());
    return true;
}

uint32_t Canvas2D::addShape(const Shape& s) {
    Shape c = s;
    c.id = nextShapeId++;
    if (!findLayer(c.layerId)) c.layerId = layers.empty() ? addLayer("") : layers.back().id;
    shapes.push_back(c);
    return c.id;
}

bool Canvas2D::removeShape(uint32_t id) {
    auto it = std::find_if(shapes.begin(), shapes.end(), [&](const Shape& s) { return s.id == id; });
    if (it == shapes.end()) return false;
    shapes.erase(it);
    return true;
}

bool Canvas2D::moveShape(uint32_t id, int delta) {
    auto it = std::find_if(shapes.begin(), shapes.end(), [&](const Shape& s) { return s.id == id; });
    if (it == shapes.end()) return false;
    long i = it - shapes.begin();
    long j = std::clamp(i + delta, 0L, static_cast<long>(shapes.size()) - 1);
    if (i == j) return false;
    Shape s = *it;
    shapes.erase(it);
    shapes.insert(shapes.begin() + j, s);
    return true;
}

std::vector<const Shape*> Canvas2D::paintOrder() const {
    std::vector<const Shape*> out;
    for (const auto& l : layers)
        for (const auto& s : shapes)
            if (s.layerId == l.id) out.push_back(&s);
    return out;
}

bool Canvas2D::shapeBounds(const Shape& s, float out[4]) const {
    std::vector<Vec2> pts;
    s.outline(pts);
    if (pts.empty()) return false;
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (const auto& p : pts) {
        x0 = std::min(x0, p.x); y0 = std::min(y0, p.y);
        x1 = std::max(x1, p.x); y1 = std::max(y1, p.y);
    }
    float hw = s.stroke.a > 0 ? s.strokeWidth * 0.5f : 0.0f;
    out[0] = x0 - hw; out[1] = y0 - hw; out[2] = x1 + hw; out[3] = y1 + hw;
    return true;
}

} // namespace hg
