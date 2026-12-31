// RayTracer.h - multithreaded BVH ray tracer for final-quality renders.
#pragma once
#include "Scene3D.h"
#include <atomic>
#include <cstdint>

namespace hg {

struct RayTraceOptions {
    int width = 640, height = 480;
    int samples = 4;        // samples per pixel (stratified, jittered)
    int maxDepth = 3;       // reflection bounces
    int aoSamples = 4;      // ambient occlusion rays per hit (0 = off)
    bool groundPlane = true;
    std::atomic<int>* cancel = nullptr;     // set non-zero to abort
    std::atomic<int>* progress = nullptr;   // completed tiles
    int* totalTiles = nullptr;              // written before rendering starts
};

// Returns false if cancelled.
bool raytrace(const Scene3D& scene, const RayTraceOptions& opt, uint8_t* rgba);

} // namespace hg
