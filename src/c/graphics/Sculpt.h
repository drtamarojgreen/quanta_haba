// Sculpt.h - brush-based mesh sculpting.
#pragma once
#include "Scene3D.h"

namespace hg {

enum class Brush : int { Draw = 0, Inflate = 1, Smooth = 2, Flatten = 3, Pinch = 4, Grab = 5, Crease = 6 };

struct SculptDab {
    Brush brush = Brush::Draw;
    Vec3 center;        // world
    Vec3 normal;        // world (stroke/area normal)
    Vec3 grabDelta;     // world, Grab only
    float radius = 0.3f;    // world units
    float strength = 0.5f;  // 0..1
    bool invert = false;
    bool symmetryX = false; // mirror across the node's local X = 0 plane
};

// Applies a dab to the node's mesh. Returns number of affected vertices.
size_t sculpt(Scene3D& scene, uint32_t nodeId, const SculptDab& dab);

} // namespace hg
