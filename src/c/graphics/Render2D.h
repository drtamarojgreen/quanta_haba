// Render2D.h - anti-aliased multithreaded rasterizer for Canvas2D documents.
#pragma once
#include "Canvas2D.h"
#include <cstdint>
#include <vector>

namespace hg {

struct View2D {
    float zoom = 1.0f;   // screen = canvas * zoom + pan
    float panX = 0.0f;
    float panY = 0.0f;
};

struct CanvasPass {
    const Canvas2D* canvas = nullptr;
    float alpha = 1.0f;      // multiplies all shape opacity (onion skins)
    Color4 tint{0, 0, 0, 0}; // tint.a = tint amount
};

// Draws the workspace, canvas background, then every pass in order.
void render2D(const Canvas2D& base, const std::vector<CanvasPass>& passes, const View2D& view, int width, int height,
              uint8_t* rgba);

// Topmost shape at canvas point (x,y); hidden or locked layers are skipped. Returns 0 if none.
uint32_t hitTest2D(const Canvas2D& canvas, float x, float y, float tolerance);

// Stroke outline polygons (for tests / reuse). Each polygon is CCW.
void strokePolygons(const std::vector<Vec2>& pts, bool closed, float width, std::vector<std::vector<Vec2>>& out);

} // namespace hg
