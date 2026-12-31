#include "Sculpt.h"
#include "ThreadPool.h"
#include <atomic>
#include <vector>

namespace hg {

namespace {

size_t applyDab(Mesh& m, Brush brush, const Vec3& c, const Vec3& nrm, const Vec3& grab, float r, float strength,
                bool invert, const std::vector<Vec3>& src) {
    const float r2 = r * r;
    const float sign = invert ? -1.0f : 1.0f;
    const auto& off = m.adjacencyOffsets();
    const auto& adj = m.adjacencyList();
    const bool hasN = m.normals.size() == m.positions.size();
    std::atomic<size_t> affected{0};
    parallelFor(0, m.positions.size(), 2048, [&](size_t lo, size_t hi) {
        size_t local = 0;
        for (size_t i = lo; i < hi; ++i) {
            const Vec3 p = src[i];
            Vec3 d = p - c;
            float dd = dot(d, d);
            if (dd > r2) continue;
            float q = 1.0f - dd / r2;
            float f = q * q;  // smooth falloff
            float s = strength * f;
            ++local;
            Vec3 np = p;
            switch (brush) {
                case Brush::Draw:
                    np = p + nrm * (sign * s * r * 0.12f);
                    break;
                case Brush::Inflate: {
                    Vec3 vn = hasN ? m.normals[i] : nrm;
                    np = p + vn * (sign * s * r * 0.12f);
                    break;
                }
                case Brush::Smooth: {
                    uint32_t b = off[i], e = off[i + 1];
                    if (b == e) break;
                    Vec3 avg(0.0f);
                    for (uint32_t k = b; k < e; ++k) avg += src[adj[k]];
                    avg = avg / static_cast<float>(e - b);
                    np = lerp(p, avg, clampf(s * 1.5f, 0.0f, 1.0f));
                    break;
                }
                case Brush::Flatten: {
                    float h = dot(p - c, nrm);
                    np = p - nrm * (h * clampf(s, 0.0f, 1.0f) * (invert ? -0.5f : 1.0f));
                    break;
                }
                case Brush::Pinch: {
                    Vec3 toC = c - p;
                    toC = toC - nrm * dot(toC, nrm);  // tangential only
                    np = p + toC * (sign * s * 0.3f);
                    break;
                }
                case Brush::Grab:
                    np = p + grab * f;
                    break;
                case Brush::Crease: {
                    // Pinch + push inward: makes sharp valleys (or ridges inverted).
                    Vec3 toC = c - p;
                    toC = toC - nrm * dot(toC, nrm);
                    np = p + toC * (s * 0.25f) - nrm * (sign * s * r * 0.08f);
                    break;
                }
            }
            m.positions[i] = np;
        }
        affected.fetch_add(local);
    });
    return affected.load();
}

} // namespace

size_t sculpt(Scene3D& scene, uint32_t nodeId, const SculptDab& dab) {
    Node* n = scene.findNode(nodeId);
    if (!n) return 0;
    Mesh* m = scene.uniqueMeshOf(*n);
    if (!m || m->positions.empty()) return 0;

    // World -> local. Radius is scaled by the mean node scale.
    Mat4 M = n->worldMatrix();
    Mat4 Minv = M.inverse();
    Vec3 c = Minv.transformPoint(dab.center);
    Vec3 nrm = normalize(M.transposed().transformDir(dab.normal));  // normals transform with M^T for the inverse map
    if (length(nrm) == 0.0f) nrm = Vec3(0, 1, 0);
    Vec3 grab = Minv.transformDir(dab.grabDelta);
    float meanScale = (std::fabs(n->scale.x) + std::fabs(n->scale.y) + std::fabs(n->scale.z)) / 3.0f;
    float r = dab.radius / std::max(1e-6f, meanScale);
    float strength = clampf(dab.strength, 0.0f, 1.0f);

    std::vector<Vec3> src = m->positions;  // read-only snapshot makes every brush order-independent
    size_t count = applyDab(*m, dab.brush, c, nrm, grab, r, strength, dab.invert, src);
    if (dab.symmetryX && std::fabs(c.x) > 1e-5f * r) {
        Vec3 mc(-c.x, c.y, c.z), mn(-nrm.x, nrm.y, nrm.z), mg(-grab.x, grab.y, grab.z);
        src = m->positions;
        count += applyDab(*m, dab.brush, mc, mn, mg, r, strength, dab.invert, src);
    }
    if (count) m->recomputeNormals();
    return count;
}

} // namespace hg
