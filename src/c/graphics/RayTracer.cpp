#include "RayTracer.h"
#include "Render3D.h"
#include "ThreadPool.h"
#include <limits>
#include <vector>

namespace hg {

namespace {

struct Tri {
    Vec3 a, b, c;
    Vec3 na, nb, nc;
    uint32_t mat;
};

struct MatLin {
    Vec3 base;
    float roughness, metallic, emission;
};

struct BvhNode {
    Vec3 bmin, bmax;
    uint32_t left;   // first child index, or first tri when leaf
    uint32_t count;  // 0 = interior
};

class Bvh {
public:
    std::vector<BvhNode> nodes;
    std::vector<uint32_t> order;
    const std::vector<Tri>* tris = nullptr;

    void build(const std::vector<Tri>& t) {
        tris = &t;
        order.resize(t.size());
        for (uint32_t i = 0; i < t.size(); ++i) order[i] = i;
        centroids_.resize(t.size());
        for (size_t i = 0; i < t.size(); ++i) centroids_[i] = (t[i].a + t[i].b + t[i].c) / 3.0f;
        nodes.clear();
        nodes.reserve(t.size() * 2 + 1);
        nodes.push_back({});
        if (!t.empty()) split(0, 0, static_cast<uint32_t>(t.size()));
    }

    bool intersect(const Ray& r, float tmax, float& tHit, uint32_t& triHit, float& uHit, float& vHit, bool anyHit) const {
        if (order.empty()) return false;
        Vec3 invD(1.0f / (std::fabs(r.d.x) > 1e-12f ? r.d.x : 1e-12f), 1.0f / (std::fabs(r.d.y) > 1e-12f ? r.d.y : 1e-12f),
                  1.0f / (std::fabs(r.d.z) > 1e-12f ? r.d.z : 1e-12f));
        uint32_t stack[64];
        int sp = 0;
        stack[sp++] = 0;
        bool hit = false;
        tHit = tmax;
        while (sp) {
            const BvhNode& n = nodes[stack[--sp]];
            if (!intersectAABB(r, invD, n.bmin, n.bmax, 1e-4f, tHit)) continue;
            if (n.count) {
                for (uint32_t i = 0; i < n.count; ++i) {
                    uint32_t ti = order[n.left + i];
                    const Tri& t = (*tris)[ti];
                    float tt, u, v;
                    if (intersectTriangle(r, t.a, t.b, t.c, 1e-4f, tHit, tt, u, v)) {
                        tHit = tt; triHit = ti; uHit = u; vHit = v; hit = true;
                        if (anyHit) return true;
                    }
                }
            } else if (sp < 62) {
                stack[sp++] = n.left;
                stack[sp++] = n.left + 1;
            }
        }
        return hit;
    }

private:
    std::vector<Vec3> centroids_;

    void bounds(uint32_t first, uint32_t count, Vec3& bmin, Vec3& bmax) const {
        bmin = Vec3(1e30f); bmax = Vec3(-1e30f);
        for (uint32_t i = first; i < first + count; ++i) {
            const Tri& t = (*tris)[order[i]];
            bmin = vmin(bmin, vmin(t.a, vmin(t.b, t.c)));
            bmax = vmax(bmax, vmax(t.a, vmax(t.b, t.c)));
        }
    }

    static float area(const Vec3& mn, const Vec3& mx) {
        Vec3 d = mx - mn;
        return d.x < 0 ? 0.0f : 2.0f * (d.x * d.y + d.y * d.z + d.z * d.x);
    }

    void split(uint32_t nodeIdx, uint32_t first, uint32_t count) {
        Vec3 bmin, bmax;
        bounds(first, count, bmin, bmax);
        nodes[nodeIdx].bmin = bmin;
        nodes[nodeIdx].bmax = bmax;
        if (count <= 4) { nodes[nodeIdx].left = first; nodes[nodeIdx].count = count; return; }

        // Binned SAH over centroid bounds.
        Vec3 cmin(1e30f), cmax(-1e30f);
        for (uint32_t i = first; i < first + count; ++i) { cmin = vmin(cmin, centroids_[order[i]]); cmax = vmax(cmax, centroids_[order[i]]); }
        constexpr int kBins = 12;
        int bestAxis = -1, bestSplit = 0;
        float bestCost = std::numeric_limits<float>::infinity();
        for (int axis = 0; axis < 3; ++axis) {
            float ext = cmax[axis] - cmin[axis];
            if (ext < 1e-9f) continue;
            struct Bin { Vec3 mn{1e30f}, mx{-1e30f}; uint32_t n = 0; } bins[kBins];
            for (uint32_t i = first; i < first + count; ++i) {
                const Tri& t = (*tris)[order[i]];
                int b = toIntClamped((centroids_[order[i]][axis] - cmin[axis]) / ext * kBins, 0, kBins - 1);
                bins[b].n++;
                bins[b].mn = vmin(bins[b].mn, vmin(t.a, vmin(t.b, t.c)));
                bins[b].mx = vmax(bins[b].mx, vmax(t.a, vmax(t.b, t.c)));
            }
            float leftArea[kBins], rightArea[kBins];
            uint32_t leftN[kBins], rightN[kBins];
            Vec3 mn(1e30f), mx(-1e30f);
            uint32_t n = 0;
            for (int i = 0; i < kBins; ++i) {
                n += bins[i].n;
                if (bins[i].n) { mn = vmin(mn, bins[i].mn); mx = vmax(mx, bins[i].mx); }
                leftArea[i] = area(mn, mx); leftN[i] = n;
            }
            mn = Vec3(1e30f); mx = Vec3(-1e30f); n = 0;
            for (int i = kBins - 1; i >= 0; --i) {
                n += bins[i].n;
                if (bins[i].n) { mn = vmin(mn, bins[i].mn); mx = vmax(mx, bins[i].mx); }
                rightArea[i] = area(mn, mx); rightN[i] = n;
            }
            for (int i = 0; i < kBins - 1; ++i) {
                if (!leftN[i] || !rightN[i + 1]) continue;
                float cost = leftArea[i] * leftN[i] + rightArea[i + 1] * rightN[i + 1];
                if (cost < bestCost) { bestCost = cost; bestAxis = axis; bestSplit = i; }
            }
        }
        uint32_t mid;
        if (bestAxis < 0) {
            mid = first + count / 2;  // all centroids coincide: split in half
        } else {
            float ext = cmax[bestAxis] - cmin[bestAxis];
            auto it = std::partition(order.begin() + first, order.begin() + first + count, [&](uint32_t ti) {
                int b = toIntClamped((centroids_[ti][bestAxis] - cmin[bestAxis]) / ext * kBins, 0, kBins - 1);
                return b <= bestSplit;
            });
            mid = static_cast<uint32_t>(it - order.begin());
            if (mid == first || mid == first + count) mid = first + count / 2;
        }
        uint32_t left = static_cast<uint32_t>(nodes.size());
        nodes.push_back({});
        nodes.push_back({});
        nodes[nodeIdx].left = left;
        nodes[nodeIdx].count = 0;
        split(left, first, mid - first);
        split(left + 1, mid, first + count - mid);
    }
};

struct Context {
    std::vector<Tri> tris;
    std::vector<MatLin> mats;
    Bvh bvh;
    struct L { bool point; Vec3 dir, pos, color; };
    std::vector<L> lights;
    bool ground = false;
    float groundY = 0.0f;
    int maxDepth = 3;
    int ao = 4;
    float sceneScale = 1.0f;
};

Vec3 sky(const Vec3& d) { return skyColor(d); }

Vec3 cosineHemisphere(const Vec3& n, Rng& rng) {
    float u1 = rng.uniform(), u2 = rng.uniform();
    float r = std::sqrt(u1), phi = 2 * kPi * u2;
    Vec3 t = std::fabs(n.x) > 0.9f ? Vec3(0, 1, 0) : Vec3(1, 0, 0);
    Vec3 b = normalize(cross(n, t));
    t = cross(b, n);
    return normalize(t * (r * std::cos(phi)) + b * (r * std::sin(phi)) + n * std::sqrt(std::max(0.0f, 1 - u1)));
}

bool occluded(const Context& C, const Vec3& o, const Vec3& d, float maxT) {
    Ray r{o, d};
    float t, u, v;
    uint32_t ti;
    if (C.bvh.intersect(r, maxT, t, ti, u, v, true)) return true;
    return false;
}

Vec3 trace(const Context& C, const Ray& ray, int depth, Rng& rng) {
    float t = std::numeric_limits<float>::infinity(), u = 0, v = 0;
    uint32_t ti = 0;
    bool hitTri = C.bvh.intersect(ray, t, t, ti, u, v, false);
    float tGround = std::numeric_limits<float>::infinity();
    if (C.ground && ray.d.y < -1e-6f) {
        float tg = (C.groundY - ray.o.y) / ray.d.y;
        if (tg > 1e-4f) tGround = tg;
    }
    if (!hitTri && tGround == std::numeric_limits<float>::infinity()) return sky(ray.d);

    Vec3 p, n, base;
    float rough = 0.8f, metal = 0.0f, emis = 0.0f;
    if (hitTri && t < tGround) {
        const Tri& tr = C.tris[ti];
        p = ray.o + ray.d * t;
        n = normalize(tr.na * (1 - u - v) + tr.nb * u + tr.nc * v);
        const MatLin& m = C.mats[tr.mat];
        base = m.base; rough = m.roughness; metal = m.metallic; emis = m.emission;
    } else {
        p = ray.o + ray.d * tGround;
        n = Vec3(0, 1, 0);
        float s = C.sceneScale;
        int cx = toIntClamped(std::floor(p.x / s), -kIntRange, kIntRange);
        int cz = toIntClamped(std::floor(p.z / s), -kIntRange, kIntRange);
        base = ((cx + cz) & 1) ? Vec3(0.42f) : Vec3(0.36f);
        rough = 0.9f;
        float fade = clampf(1.0f - length(Vec3(p.x, 0, p.z)) / (s * 40.0f), 0.0f, 1.0f);
        base = lerp(sky(Vec3(0, -0.01f, 1)), base, fade);
    }
    Vec3 V = -ray.d;
    if (dot(n, V) < 0) n = -n;
    Vec3 po = p + n * (1e-3f * C.sceneScale);

    Vec3 specCol = lerp(Vec3(0.04f), base, metal);
    Vec3 diffCol = base * (1.0f - metal);
    float shin = clampf(2.0f / std::max(1e-3f, rough * rough * rough * rough) - 2.0f, 2.0f, 4096.0f);

    // Ambient (sky) with AO
    float aoF = 1.0f;
    if (C.ao > 0) {
        int occ = 0;
        for (int i = 0; i < C.ao; ++i)
            if (occluded(C, po, cosineHemisphere(n, rng), C.sceneScale * 2.0f)) ++occ;
        aoF = 1.0f - static_cast<float>(occ) / C.ao;
    }
    Vec3 col = diffCol * sky(normalize(n + Vec3(0, 0.3f, 0))) * (0.35f * aoF);

    for (const auto& l : C.lights) {
        Vec3 L = l.point ? normalize(l.pos - p) : l.dir;
        float maxT = l.point ? length(l.pos - p) : 1e30f;
        float ndl = dot(n, L);
        if (ndl <= 0) continue;
        if (occluded(C, po, L, maxT)) continue;
        Vec3 lc = l.color;
        if (l.point) { float d2 = dot(l.pos - p, l.pos - p); lc = lc * (10.0f / std::max(d2, 1e-3f)); }
        Vec3 h = normalize(L + V);
        float s = std::pow(std::max(0.0f, dot(n, h)), shin) * (shin + 8.0f) / (8.0f * kPi);
        col += (diffCol * (3.0f / kPi) + specCol * s) * lc * ndl;
    }
    col += base * emis;

    // Reflections: metals fully, dielectrics via Schlick Fresnel.
    if (depth < C.maxDepth) {
        float cosT = clampf(dot(n, V), 0.0f, 1.0f);
        float fres = 0.04f + 0.96f * std::pow(1.0f - cosT, 5.0f);
        Vec3 w = lerp(Vec3(fres), base, metal) * (1.0f - rough * 0.7f);
        if (std::max({w.x, w.y, w.z}) > 0.02f) {
            Vec3 rd = reflect(ray.d, n);
            if (rough > 0.02f) rd = normalize(rd + cosineHemisphere(n, rng) * (rough * rough * 0.8f));
            if (dot(rd, n) > 0) col += w * trace(C, Ray{po, rd}, depth + 1, rng);
        }
    }
    return col;
}

} // namespace

bool raytrace(const Scene3D& scene, const RayTraceOptions& opt, uint8_t* rgba) {
    const int W = std::max(1, opt.width), H = std::max(1, opt.height);
    Context C;
    C.maxDepth = std::max(0, opt.maxDepth);
    C.ao = std::max(0, opt.aoSamples);
    // Flatten scene to world space triangles.
    Vec3 smin(1e30f), smax(-1e30f);
    for (const auto& n : scene.nodes) {
        const Mesh* m = scene.meshOf(n);
        if (!n.visible || !m) continue;
        Mat4 M = n.worldMatrix();
        Mat4 N = M.inverse().transposed();
        uint32_t mat = static_cast<uint32_t>(C.mats.size());
        const Color4& c = n.material.baseColor;
        C.mats.push_back({Vec3(srgbToLinear(c.r), srgbToLinear(c.g), srgbToLinear(c.b)), clampf(n.material.roughness, 0.0f, 1.0f),
                          clampf(n.material.metallic, 0.0f, 1.0f), std::max(0.0f, n.material.emission)});
        size_t base = C.tris.size();
        C.tris.resize(base + m->triangleCount());
        bool hasN = m->normals.size() == m->positions.size();
        parallelFor(0, m->triangleCount(), 4096, [&](size_t lo, size_t hi) {
            for (size_t t = lo; t < hi; ++t) {
                uint32_t i0 = m->indices[3 * t], i1 = m->indices[3 * t + 1], i2 = m->indices[3 * t + 2];
                Tri& tr = C.tris[base + t];
                tr.a = M.transformPoint(m->positions[i0]);
                tr.b = M.transformPoint(m->positions[i1]);
                tr.c = M.transformPoint(m->positions[i2]);
                Vec3 fn = normalize(cross(tr.b - tr.a, tr.c - tr.a));
                tr.na = hasN ? autoSmooth(normalize(N.transformDir(m->normals[i0])), fn) : fn;
                tr.nb = hasN ? autoSmooth(normalize(N.transformDir(m->normals[i1])), fn) : fn;
                tr.nc = hasN ? autoSmooth(normalize(N.transformDir(m->normals[i2])), fn) : fn;
                tr.mat = mat;
            }
        });
        // Drop triangles with non-finite vertices (corrupt data / API misuse) so the
        // BVH build and traversal only ever see finite bounds.
        auto finite3 = [](const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
        size_t keep = base;
        for (size_t t = base; t < C.tris.size(); ++t) {
            const Tri& tr = C.tris[t];
            if (!finite3(tr.a) || !finite3(tr.b) || !finite3(tr.c) || !finite3(tr.na) || !finite3(tr.nb) || !finite3(tr.nc))
                continue;
            C.tris[keep++] = tr;
            smin = vmin(smin, vmin(tr.a, vmin(tr.b, tr.c)));
            smax = vmax(smax, vmax(tr.a, vmax(tr.b, tr.c)));
        }
        C.tris.resize(keep);
    }
    if (!C.tris.empty()) {
        C.ground = opt.groundPlane;
        C.groundY = smin.y - 1e-3f;
        C.sceneScale = std::max(0.25f, length(smax - smin) * 0.25f);
    } else {
        C.ground = opt.groundPlane;
        C.groundY = 0.0f;
    }
    C.bvh.build(C.tris);
    for (const auto& l : scene.lights)
        C.lights.push_back({l.type == LightType::Point, normalize(-l.vector), l.vector, l.color * l.intensity});

    const float aspect = static_cast<float>(W) / H;
    const int tile = 32;
    const int tx = (W + tile - 1) / tile, ty = (H + tile - 1) / tile;
    const int nTiles = tx * ty;
    if (opt.totalTiles) *opt.totalTiles = nTiles;
    const int spp = std::max(1, opt.samples);
    const int sq = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<float>(spp)))));

    parallelFor(0, static_cast<size_t>(nTiles), 1, [&](size_t lo, size_t hi) {
        for (size_t ti = lo; ti < hi; ++ti) {
            if (opt.cancel && opt.cancel->load()) return;
            int x0 = static_cast<int>(ti % tx) * tile, y0 = static_cast<int>(ti / tx) * tile;
            for (int y = y0; y < std::min(H, y0 + tile); ++y)
                for (int x = x0; x < std::min(W, x0 + tile); ++x) {
                    Rng rng(static_cast<uint64_t>(y) * 7919u + static_cast<uint64_t>(x) * 104729u + 17u);
                    Vec3 acc(0.0f);
                    for (int s = 0; s < spp; ++s) {
                        float jx = ((s % sq) + rng.uniform()) / sq, jy = ((s / sq % sq) + rng.uniform()) / sq;
                        float nx = ((x + jx) / W) * 2 - 1, ny = 1 - ((y + jy) / H) * 2;
                        acc += trace(C, scene.camera.rayFromNdc(nx, ny, aspect), 0, rng);
                    }
                    acc = acc / static_cast<float>(spp);
                    // Filmic-ish tone mapping (Reinhard on luminance, keeps hue).
                    float lum = 0.2126f * acc.x + 0.7152f * acc.y + 0.0722f * acc.z;
                    float scale = lum > 0 ? (lum / (1.0f + lum * 0.35f)) / lum : 1.0f;
                    acc = acc * scale;
                    uint8_t* o = rgba + (static_cast<size_t>(y) * W + x) * 4;
                    o[0] = linearToSrgbByte(acc.x);
                    o[1] = linearToSrgbByte(acc.y);
                    o[2] = linearToSrgbByte(acc.z);
                    o[3] = 255;
                }
            if (opt.progress) opt.progress->fetch_add(1);
        }
    });
    return !(opt.cancel && opt.cancel->load());
}

} // namespace hg
