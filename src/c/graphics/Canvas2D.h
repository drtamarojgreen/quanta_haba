// Canvas2D.h - vector 2D document model.
#pragma once
#include "GfxMath.h"
#include <string>
#include <vector>

namespace hg {

enum class ShapeType : uint8_t { Rect = 0, Ellipse = 1, Line = 2, Polyline = 3, Polygon = 4 };

struct Transform2D {
    float tx = 0, ty = 0, rotation = 0, sx = 1, sy = 1;  // rotation in degrees
    // Rotation/scale pivot is the shape's local bounding-box centre.
    Vec2 apply(const Vec2& p, const Vec2& pivot) const {
        float c = std::cos(radians(rotation)), s = std::sin(radians(rotation));
        float x = (p.x - pivot.x) * sx, y = (p.y - pivot.y) * sy;
        return {pivot.x + x * c - y * s + tx, pivot.y + x * s + y * c + ty};
    }
};

struct Layer {
    uint32_t id = 0;
    std::string name;
    bool visible = true;
    bool locked = false;
    float opacity = 1.0f;
};

struct Shape {
    uint32_t id = 0;
    uint32_t layerId = 0;
    ShapeType type = ShapeType::Rect;
    bool closed = false;  // for Polyline; Polygon is always closed
    Color4 fill{0.30f, 0.69f, 0.31f, 1.0f};
    Color4 stroke{0.21f, 0.45f, 0.22f, 1.0f};
    float strokeWidth = 2.0f;
    float opacity = 1.0f;
    Transform2D xf;
    std::vector<Vec2> points;  // Rect/Ellipse: {x,y},{w,h}

    Vec2 localCenter() const;
    // Outline in canvas space (ellipses tessellated). Returns closedness.
    bool outline(std::vector<Vec2>& out) const;
};

class Canvas2D {
public:
    uint32_t width = 1280, height = 720;
    Color4 background{1, 1, 1, 1};
    std::vector<Layer> layers;  // bottom to top
    std::vector<Shape> shapes;  // paint order (within draw, grouped by layer order)
    uint32_t nextLayerId = 1;
    uint32_t nextShapeId = 1;

    Canvas2D();
    Layer* findLayer(uint32_t id);
    const Layer* findLayer(uint32_t id) const;
    Shape* findShape(uint32_t id);
    const Shape* findShape(uint32_t id) const;
    uint32_t addLayer(const std::string& name);
    bool removeLayer(uint32_t id);  // removes its shapes too; keeps at least one layer
    uint32_t addShape(const Shape& s);
    bool removeShape(uint32_t id);
    bool moveShape(uint32_t id, int delta);  // change paint order
    // Shapes sorted in final paint order (layer order, then shape order).
    std::vector<const Shape*> paintOrder() const;
    bool shapeBounds(const Shape& s, float out[4]) const;  // x0,y0,x1,y1 incl. stroke
};

} // namespace hg
