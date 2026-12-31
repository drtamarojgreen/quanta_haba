// Render3D.h - interactive multithreaded tile rasterizer, picking and projection.
#pragma once
#include "Scene3D.h"
#include <atomic>
#include <cstdint>
#include <vector>

namespace hg {

enum class ShadingMode : int { Solid = 0, Lit = 1, Normals = 2 };

struct RasterOptions {
    int width = 640, height = 480;
    ShadingMode mode = ShadingMode::Solid;
    bool wireframe = false;   // wire overlay on all nodes
    bool grid = true;
    int64_t selectedNode = -1;  // outlined + wire overlay (the active object)
    std::vector<uint32_t> selectedNodes;  // further selected objects (multi-selection), highlighted the same way
    bool isSelected(uint32_t id) const {
        if (selectedNode >= 0 && id == static_cast<uint32_t>(selectedNode)) return true;
        for (uint32_t s : selectedNodes) if (s == id) return true;
        return false;
    }
};

// Renders into rgba (width*height*4 bytes).
void rasterize(const Scene3D& scene, const RasterOptions& opt, uint8_t* rgba);

struct PickResult {
    bool hit = false;
    uint32_t nodeId = 0;
    float t = 0;
    Vec3 position;  // world
    Vec3 normal;    // world, interpolated & normalized
};

// x, y in pixels of a width*height viewport.
Ray viewportRay(const Camera& cam, float x, float y, int width, int height);
PickResult pick(const Scene3D& scene, const Ray& ray, int64_t onlyNode = -1);
// Projects a world point to pixel coordinates. Returns false when behind the camera.
bool project(const Camera& cam, const Vec3& p, int width, int height, float& sx, float& sy);

// Shared shading helpers.
// Sky/environment radiance (linear) used by viewport reflections and the ray tracer.
Vec3 skyColor(const Vec3& dir);
// "Auto smooth": vertex normals deviating more than ~45 degrees from the face normal
// are replaced by the face normal, so hard edges on welded meshes (cubes, cylinder
// caps) stay crisp while organic/sculpted surfaces stay smooth.
constexpr float kAutoSmoothCos = 0.7071f;
inline Vec3 autoSmooth(const Vec3& vertexN, const Vec3& faceN) {
    return dot(vertexN, faceN) < kAutoSmoothCos ? faceN : vertexN;
}

float srgbToLinear(float c);
uint8_t linearToSrgbByte(float c);

} // namespace hg
