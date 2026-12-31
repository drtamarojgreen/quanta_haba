#include <algorithm>
#include "Render3D.h"
#include "ThreadPool.h"
#include <array>
#include <limits>
#include <vector>

namespace hg {

namespace {

struct LinearToSrgbLut {
    uint8_t v[4097];
    LinearToSrgbLut() {
        for (int i = 0; i <= 4096; ++i) {
            float c = i / 4096.0f;
            float s = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
            v[i] = toByte(s);
        }
    }
};
const LinearToSrgbLut& lut() { static LinearToSrgbLut l; return l; }

struct ClipVert {
    Vec4 clip;
    Vec3 wp, wn;
};

struct ScreenTri {
    float x[3], y[3], z[3], invw[3];
    Vec3 wp[3], wn[3];
    uint32_t nodeIndex;
};

constexpr int kTile = 64;

// Sutherland-Hodgman against the near plane z >= -w.
int clipNear(const ClipVert in[3], ClipVert out[4]) {
    int n = 0;
    for (int i = 0; i < 3; ++i) {
        const ClipVert& a = in[i];
        const ClipVert& b = in[(i + 1) % 3];
        float da = a.clip.z + a.clip.w, db = b.clip.z + b.clip.w;
        if (da >= 0) out[n++] = a;
        if ((da >= 0) != (db >= 0)) {
            float t = da / (da - db);
            ClipVert c;
            c.clip = a.clip + (b.clip - a.clip) * t;
            c.wp = lerp(a.wp, b.wp, t);
            c.wn = lerp(a.wn, b.wn, t);
            out[n++] = c;
        }
    }
    return n;
}

inline float edgeFn(float ax, float ay, float bx, float by, float px, float py) {
    return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
}

} // namespace

Vec3 skyColor(const Vec3& d) {
    Vec3 horizon(0.62f, 0.66f, 0.72f), zenith(0.18f, 0.32f, 0.62f), groundC(0.18f, 0.17f, 0.16f);
    if (d.y < 0) return lerp(horizon, groundC, std::min(1.0f, -d.y * 3.0f));
    return lerp(horizon, zenith, std::pow(clampf(d.y, 0.0f, 1.0f), 0.6f));
}

float srgbToLinear(float c) {
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

uint8_t linearToSrgbByte(float c) {
    c = clampf(c, 0.0f, 1.0f);
    return lut().v[static_cast<int>(c * 4096.0f + 0.5f)];
}

Ray viewportRay(const Camera& cam, float x, float y, int width, int height) {
    float aspect = static_cast<float>(width) / std::max(1, height);
    float nx = (x / width) * 2.0f - 1.0f;
    float ny = 1.0f - (y / height) * 2.0f;
    return cam.rayFromNdc(nx, ny, aspect);
}

bool project(const Camera& cam, const Vec3& p, int width, int height, float& sx, float& sy) {
    float aspect = static_cast<float>(width) / std::max(1, height);
    Vec4 c = cam.projection(aspect) * (cam.view() * Vec4(p, 1.0f));
    if (c.w <= 1e-6f) return false;
    sx = (c.x / c.w * 0.5f + 0.5f) * width;
    sy = (1.0f - (c.y / c.w * 0.5f + 0.5f)) * height;
    return true;
}

void rasterize(const Scene3D& scene, const RasterOptions& opt, uint8_t* rgba) {
    const int W = std::max(1, opt.width), H = std::max(1, opt.height);
    const size_t npix = static_cast<size_t>(W) * H;
    const float aspect = static_cast<float>(W) / H;
    const Mat4 VP = scene.camera.projection(aspect) * scene.camera.view();
    const Vec3 eye = scene.camera.position;

    // ---- 1. gather visible nodes
    struct NodeRef { const Node* node; const Mesh* mesh; Mat4 M; Mat4 N; };
    std::vector<NodeRef> refs;
    for (const auto& n : scene.nodes) {
        const Mesh* m = scene.meshOf(n);
        if (!n.visible || !m || m->indices.empty()) continue;
        Mat4 M = n.worldMatrix();
        refs.push_back({&n, m, M, M.inverse().transposed()});
    }

    // ---- 2. vertex stage (parallel per node's vertices)
    std::vector<std::vector<ClipVert>> verts(refs.size());
    for (size_t r = 0; r < refs.size(); ++r) {
        const Mesh& m = *refs[r].mesh;
        auto& out = verts[r];
        out.resize(m.positions.size());
        const Mat4& M = refs[r].M;
        const Mat4& N = refs[r].N;
        const bool hasN = m.normals.size() == m.positions.size();
        parallelFor(0, m.positions.size(), 4096, [&](size_t lo, size_t hi) {
            for (size_t i = lo; i < hi; ++i) {
                Vec3 wp = M.transformPoint(m.positions[i]);
                out[i].wp = wp;
                out[i].wn = hasN ? normalize(N.transformDir(m.normals[i])) : Vec3(0, 1, 0);
                out[i].clip = VP * Vec4(wp, 1.0f);
            }
        });
    }

    // ---- 3. triangle setup (parallel chunks with private outputs)
    // Selection flag per node ref (one lookup per node instead of per pixel).
    std::vector<char> refSelected(refs.size(), 0);
    for (size_t r = 0; r < refs.size(); ++r) refSelected[r] = opt.isSelected(refs[r].node->id) ? 1 : 0;
    const bool anySelected = std::find(refSelected.begin(), refSelected.end(), 1) != refSelected.end();
    std::vector<size_t> triOffset(refs.size() + 1, 0);
    for (size_t r = 0; r < refs.size(); ++r) triOffset[r + 1] = triOffset[r] + refs[r].mesh->triangleCount();
    const size_t totalTris = triOffset.back();
    const size_t grain = 8192;
    const size_t nChunks = (totalTris + grain - 1) / grain;
    std::vector<std::vector<ScreenTri>> chunkTris(nChunks);
    parallelFor(0, totalTris, grain, [&](size_t lo, size_t hi) {
        auto& out = chunkTris[lo / grain];
        out.reserve(hi - lo);
        size_t r = static_cast<size_t>(std::upper_bound(triOffset.begin(), triOffset.end(), lo) - triOffset.begin()) - 1;
        for (size_t g = lo; g < hi; ++g) {
            while (g >= triOffset[r + 1]) ++r;
            const size_t t = g - triOffset[r];
            const auto& idx = refs[r].mesh->indices;
            const auto& vv = verts[r];
            ClipVert in[3] = {vv[idx[3 * t]], vv[idx[3 * t + 1]], vv[idx[3 * t + 2]]};
            {
                Vec3 fn = normalize(cross(in[1].wp - in[0].wp, in[2].wp - in[0].wp));
                for (auto& c : in) c.wn = autoSmooth(c.wn, fn);
            }
            // trivial frustum rejection
            bool outside = false;
            for (int axis = 0; axis < 2 && !outside; ++axis) {
                bool allPos = true, allNeg = true;
                for (auto& c : in) {
                    float v = axis == 0 ? c.clip.x : c.clip.y;
                    allPos &= v > c.clip.w;
                    allNeg &= v < -c.clip.w;
                }
                outside = allPos || allNeg;
            }
            if (outside) continue;
            ClipVert poly[4];
            int n = clipNear(in, poly);
            for (int k = 1; k + 1 < n; ++k) {
                const ClipVert* tv[3] = {&poly[0], &poly[k], &poly[k + 1]};
                ScreenTri st;
                for (int j = 0; j < 3; ++j) {
                    float iw = 1.0f / tv[j]->clip.w;
                    st.x[j] = (tv[j]->clip.x * iw * 0.5f + 0.5f) * W;
                    st.y[j] = (1.0f - (tv[j]->clip.y * iw * 0.5f + 0.5f)) * H;
                    st.z[j] = tv[j]->clip.z * iw;
                    st.invw[j] = iw;
                    st.wp[j] = tv[j]->wp;
                    st.wn[j] = tv[j]->wn;
                }
                float area = edgeFn(st.x[0], st.y[0], st.x[1], st.y[1], st.x[2], st.y[2]);
                if (!(std::fabs(area) >= 1e-8f) || !std::isfinite(area)) continue;  // degenerate or NaN/inf
                st.nodeIndex = static_cast<uint32_t>(r);
                out.push_back(st);
            }
        }
    });
    std::vector<ScreenTri> tris;
    {
        size_t total = 0;
        for (auto& c : chunkTris) total += c.size();
        tris.reserve(total);
        for (auto& c : chunkTris) tris.insert(tris.end(), c.begin(), c.end());
    }

    // ---- 4. binning into tiles
    const int tilesX = (W + kTile - 1) / kTile, tilesY = (H + kTile - 1) / kTile;
    std::vector<std::vector<uint32_t>> bins(static_cast<size_t>(tilesX) * tilesY);
    for (uint32_t i = 0; i < tris.size(); ++i) {
        const ScreenTri& t = tris[i];
        float minx = std::min({t.x[0], t.x[1], t.x[2]}), maxx = std::max({t.x[0], t.x[1], t.x[2]});
        float miny = std::min({t.y[0], t.y[1], t.y[2]}), maxy = std::max({t.y[0], t.y[1], t.y[2]});
        if (maxx < 0 || maxy < 0 || minx >= W || miny >= H) continue;
        int tx0 = toIntClamped(minx, 0, W - 1) / kTile, tx1 = toIntClamped(maxx, 0, W - 1) / kTile;
        int ty0 = toIntClamped(miny, 0, H - 1) / kTile, ty1 = toIntClamped(maxy, 0, H - 1) / kTile;
        for (int ty = ty0; ty <= ty1; ++ty)
            for (int tx = tx0; tx <= tx1; ++tx) bins[static_cast<size_t>(ty) * tilesX + tx].push_back(i);
    }

    // ---- 5. tile rasterization into a visibility buffer
    constexpr uint32_t kNone = std::numeric_limits<uint32_t>::max();
    std::vector<float> depth(npix, std::numeric_limits<float>::infinity());
    std::vector<uint32_t> triId(npix, kNone);
    std::vector<float> bary(npix * 2, 0.0f);
    parallelFor(0, bins.size(), 1, [&](size_t lo, size_t hi) {
        for (size_t b = lo; b < hi; ++b) {
            const int tx = static_cast<int>(b % tilesX), ty = static_cast<int>(b / tilesX);
            const int x0 = tx * kTile, y0 = ty * kTile;
            const int x1 = std::min(W, x0 + kTile), y1 = std::min(H, y0 + kTile);
            for (uint32_t ti : bins[b]) {
                const ScreenTri& t = tris[ti];
                float area = edgeFn(t.x[0], t.y[0], t.x[1], t.y[1], t.x[2], t.y[2]);
                float sgn = area > 0 ? 1.0f : -1.0f;
                float invArea = 1.0f / (area * sgn);
                int bx0 = toIntClamped(std::floor(std::min({t.x[0], t.x[1], t.x[2]})), x0, x1 - 1);
                int bx1 = toIntClamped(std::ceil(std::max({t.x[0], t.x[1], t.x[2]})), x0, x1 - 1);
                int by0 = toIntClamped(std::floor(std::min({t.y[0], t.y[1], t.y[2]})), y0, y1 - 1);
                int by1 = toIntClamped(std::ceil(std::max({t.y[0], t.y[1], t.y[2]})), y0, y1 - 1);
                // Edge function steps
                float a0 = -(t.y[2] - t.y[1]) * sgn, a1 = -(t.y[0] - t.y[2]) * sgn, a2 = -(t.y[1] - t.y[0]) * sgn;
                for (int y = by0; y <= by1; ++y) {
                    float py = y + 0.5f, px = bx0 + 0.5f;
                    float w0 = edgeFn(t.x[1], t.y[1], t.x[2], t.y[2], px, py) * sgn;
                    float w1 = edgeFn(t.x[2], t.y[2], t.x[0], t.y[0], px, py) * sgn;
                    float w2 = edgeFn(t.x[0], t.y[0], t.x[1], t.y[1], px, py) * sgn;
                    size_t row = static_cast<size_t>(y) * W;
                    for (int x = bx0; x <= bx1; ++x, w0 += a0, w1 += a1, w2 += a2) {
                        if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                        float l0 = w0 * invArea, l1 = w1 * invArea, l2 = w2 * invArea;
                        float z = l0 * t.z[0] + l1 * t.z[1] + l2 * t.z[2];
                        size_t p = row + x;
                        if (z < -1.0f || z >= depth[p]) continue;
                        depth[p] = z;
                        triId[p] = ti;
                        float p0 = l0 * t.invw[0], p1 = l1 * t.invw[1], p2 = l2 * t.invw[2];
                        float inv = 1.0f / (p0 + p1 + p2);
                        bary[2 * p] = p1 * inv;
                        bary[2 * p + 1] = p2 * inv;
                    }
                }
            }
        }
    });

    // ---- 6. deferred shading (parallel rows)
    struct LightDir { Vec3 dir; Vec3 color; bool point; Vec3 pos; };
    std::vector<LightDir> lights;
    for (const auto& l : scene.lights) {
        LightDir ld;
        ld.point = l.type == LightType::Point;
        ld.pos = l.vector;
        ld.dir = normalize(-l.vector);
        ld.color = l.color * l.intensity;
        lights.push_back(ld);
    }
    const Vec3 camF = normalize(scene.camera.target - scene.camera.position);
    const Vec3 camS = normalize(cross(camF, scene.camera.up));
    const Vec3 camU = cross(camS, camF);
    // Studio key light for Solid mode: from upper-left-front of the view.
    const Vec3 studioKey = normalize(camU * 0.6f - camS * 0.4f - camF * 0.7f);
    std::vector<Vec3> linColor(refs.size());
    for (size_t r = 0; r < refs.size(); ++r) {
        const Color4& c = refs[r].node->material.baseColor;
        linColor[r] = Vec3(srgbToLinear(c.r), srgbToLinear(c.g), srgbToLinear(c.b));
    }
    const float pixelWorld = 2.0f * std::tan(radians(scene.camera.fovY) * 0.5f) / H;

    parallelFor(0, static_cast<size_t>(H), 8, [&](size_t lo, size_t hi) {
        for (size_t y = lo; y < hi; ++y) {
            for (int x = 0; x < W; ++x) {
                size_t p = y * W + x;
                Vec3 col;
                uint32_t ti = triId[p];
                float surfDist = std::numeric_limits<float>::infinity();
                if (ti == kNone) {
                    float v = static_cast<float>(y) / H;
                    col = lerp(Vec3(0.23f, 0.25f, 0.28f), Vec3(0.07f, 0.075f, 0.085f), v);
                } else {
                    const ScreenTri& t = tris[ti];
                    float b1 = bary[2 * p], b2 = bary[2 * p + 1], b0 = 1.0f - b1 - b2;
                    Vec3 wp = t.wp[0] * b0 + t.wp[1] * b1 + t.wp[2] * b2;
                    Vec3 n = normalize(t.wn[0] * b0 + t.wn[1] * b1 + t.wn[2] * b2);
                    Vec3 v = normalize(eye - wp);
                    if (dot(n, v) < 0) n = -n;  // two-sided
                    surfDist = length(wp - eye);
                    const Node& node = *refs[t.nodeIndex].node;
                    const Vec3& base = linColor[t.nodeIndex];
                    switch (opt.mode) {
                        case ShadingMode::Normals:
                            col = Vec3(srgbToLinear(n.x * 0.5f + 0.5f), srgbToLinear(n.y * 0.5f + 0.5f), srgbToLinear(n.z * 0.5f + 0.5f));
                            break;
                        case ShadingMode::Solid: {
                            float d = std::max(0.0f, dot(n, studioKey));
                            float rim = std::pow(1.0f - std::max(0.0f, dot(n, v)), 3.0f);
                            Vec3 h = normalize(studioKey + v);
                            float spec = std::pow(std::max(0.0f, dot(n, h)), 40.0f) * 0.25f;
                            float hemi = 0.5f + 0.5f * n.y;
                            col = base * (0.12f + 0.18f * hemi + 0.75f * d) + Vec3(spec + rim * 0.15f);
                            break;
                        }
                        case ShadingMode::Lit: {
                            const Material& m = node.material;
                            float shin = std::max(2.0f, 2.0f / std::max(1e-3f, m.roughness * m.roughness * m.roughness * m.roughness) - 2.0f);
                            shin = std::min(shin, 2048.0f);
                            Vec3 specCol = lerp(Vec3(0.04f), base, m.metallic);
                            Vec3 diffCol = base * (1.0f - m.metallic);
                            float hemi = 0.5f + 0.5f * n.y;
                            col = diffCol * lerpf(0.03f, 0.12f, hemi) + specCol * 0.05f;
                            for (const auto& l : lights) {
                                Vec3 L = l.point ? normalize(l.pos - wp) : l.dir;
                                Vec3 lc = l.color;
                                if (l.point) { float d2 = dot(l.pos - wp, l.pos - wp); lc = lc * (1.0f / std::max(d2, 1e-3f)) * 10.0f; }
                                float ndl = std::max(0.0f, dot(n, L));
                                if (ndl <= 0) continue;
                                Vec3 hh = normalize(L + v);
                                float s = std::pow(std::max(0.0f, dot(n, hh)), shin) * (shin + 8.0f) / (8.0f * kPi);
                                col += (diffCol * (1.0f / kPi) * 3.0f + specCol * s) * lc * ndl;
                            }
                            // Environment reflection (metals and glancing dielectrics).
                            float cosT = clampf(dot(n, v), 0.0f, 1.0f);
                            float fres = std::pow(1.0f - cosT, 5.0f);
                            Vec3 envW = (specCol + (Vec3(1.0f) - specCol) * fres) * (1.0f - 0.75f * m.roughness);
                            col += envW * skyColor(reflect(-v, n)) * 0.8f;
                            col += base * m.emission;
                            break;
                        }
                    }
                    bool sel = refSelected[t.nodeIndex] != 0;
                    bool wire = opt.wireframe || sel;
                    if (wire) {
                        float px = x + 0.5f, py = y + 0.5f, dmin = 1e9f;
                        for (int e = 0; e < 3; ++e) {
                            int a = (e + 1) % 3, b = (e + 2) % 3;
                            float ex = t.x[b] - t.x[a], ey = t.y[b] - t.y[a];
                            float len = std::sqrt(ex * ex + ey * ey);
                            if (len < 1e-6f) continue;
                            float d = std::fabs(edgeFn(t.x[a], t.y[a], t.x[b], t.y[b], px, py)) / len;
                            dmin = std::min(dmin, d);
                        }
                        float wv = clampf(1.0f - dmin * 0.9f, 0.0f, 1.0f);
                        Vec3 wc = sel ? Vec3(1.0f, 0.45f, 0.08f) : Vec3(0.02f, 0.02f, 0.02f);
                        col = lerp(col, wc, wv * (sel ? 0.45f : 0.6f));
                    }
                }
                if (opt.grid) {
                    // Analytic ground grid on y = 0, depth tested against the surface distance.
                    Ray r = viewportRay(scene.camera, x + 0.5f, static_cast<float>(y) + 0.5f, W, H);
                    if (std::fabs(r.d.y) > 1e-5f) {
                        float tg = -r.o.y / r.d.y;
                        if (tg > 0 && tg < surfDist) {
                            Vec3 g = r.o + r.d * tg;
                            float fw = tg * pixelWorld / std::max(std::fabs(r.d.y), 0.15f) * 1.2f;
                            auto lineAA = [&](float coord, float spacing, float width) {
                                float c = coord / spacing;
                                float d = std::fabs(c - std::round(c)) * spacing;
                                return clampf(1.0f - (d - width) / std::max(fw, 1e-5f), 0.0f, 1.0f);
                            };
                            float fade = clampf(1.0f - tg / 40.0f, 0.0f, 1.0f);
                            float cells = std::max(lineAA(g.x, 1.0f, 0.0f), lineAA(g.z, 1.0f, 0.0f));
                            // Axis lines: x-axis lies on z == 0 (red), z-axis on x == 0 (blue).
                            float ax = clampf(1.0f - std::fabs(g.z) / (fw * 1.5f), 0.0f, 1.0f);
                            float az = clampf(1.0f - std::fabs(g.x) / (fw * 1.5f), 0.0f, 1.0f);
                            col = lerp(col, Vec3(0.55f, 0.55f, 0.58f), cells * 0.35f * fade);
                            col = lerp(col, Vec3(0.75f, 0.12f, 0.12f), ax * 0.8f * fade);
                            col = lerp(col, Vec3(0.15f, 0.35f, 0.85f), az * 0.8f * fade);
                        }
                    }
                }
                uint8_t* o = rgba + p * 4;
                o[0] = linearToSrgbByte(col.x);
                o[1] = linearToSrgbByte(col.y);
                o[2] = linearToSrgbByte(col.z);
                o[3] = 255;
            }
        }
    });

    // ---- 7. selection outline
    if (anySelected) {
        auto isSel = [&](int x, int y) {
            if (x < 0 || y < 0 || x >= W || y >= H) return false;
            uint32_t ti = triId[static_cast<size_t>(y) * W + x];
            return ti != kNone && refSelected[tris[ti].nodeIndex] != 0;
        };
        parallelFor(0, static_cast<size_t>(H), 16, [&](size_t lo, size_t hi) {
            for (size_t yy = lo; yy < hi; ++yy) {
                int y = static_cast<int>(yy);
                for (int x = 0; x < W; ++x) {
                    if (isSel(x, y)) continue;
                    if (isSel(x - 1, y) || isSel(x + 1, y) || isSel(x, y - 1) || isSel(x, y + 1) ||
                        isSel(x - 2, y) || isSel(x + 2, y) || isSel(x, y - 2) || isSel(x, y + 2)) {
                        uint8_t* o = rgba + (static_cast<size_t>(y) * W + x) * 4;
                        o[0] = 255; o[1] = 140; o[2] = 26;
                    }
                }
            }
        });
    }
}

PickResult pick(const Scene3D& scene, const Ray& ray, int64_t onlyNode) {
    PickResult best;
    best.t = std::numeric_limits<float>::infinity();
    for (const auto& n : scene.nodes) {
        if (!n.visible) continue;
        if (onlyNode >= 0 && n.id != static_cast<uint32_t>(onlyNode)) continue;
        const Mesh* m = scene.meshOf(n);
        if (!m || m->indices.empty()) continue;
        Mat4 M = n.worldMatrix();
        Mat4 Minv = M.inverse();
        Ray lr;
        lr.o = Minv.transformPoint(ray.o);
        lr.d = Minv.transformDir(ray.d);  // unnormalized keeps t in world units of ray
        const size_t nt = m->triangleCount();
        const size_t grain = 4096;
        const size_t chunks = (nt + grain - 1) / grain;
        struct Hit { float t; size_t tri; float u, v; };
        std::vector<Hit> hits(chunks, Hit{std::numeric_limits<float>::infinity(), 0, 0, 0});
        parallelFor(0, nt, grain, [&](size_t lo, size_t hi) {
            Hit h{std::numeric_limits<float>::infinity(), 0, 0, 0};
            for (size_t t = lo; t < hi; ++t) {
                const Vec3& a = m->positions[m->indices[3 * t]];
                const Vec3& b = m->positions[m->indices[3 * t + 1]];
                const Vec3& c = m->positions[m->indices[3 * t + 2]];
                float tt, u, v;
                if (intersectTriangle(lr, a, b, c, 1e-6f, h.t, tt, u, v)) h = {tt, t, u, v};
            }
            hits[lo / grain] = h;
        });
        for (const auto& h : hits) {
            if (h.t < best.t) {
                best.hit = true;
                best.t = h.t;
                best.nodeId = n.id;
                best.position = ray.o + ray.d * h.t;
                uint32_t i0 = m->indices[3 * h.tri], i1 = m->indices[3 * h.tri + 1], i2 = m->indices[3 * h.tri + 2];
                Vec3 ln;
                if (m->normals.size() == m->positions.size())
                    ln = m->normals[i0] * (1 - h.u - h.v) + m->normals[i1] * h.u + m->normals[i2] * h.v;
                else
                    ln = cross(m->positions[i1] - m->positions[i0], m->positions[i2] - m->positions[i0]);
                Vec3 wn = normalize(Minv.transposed().transformDir(ln));
                if (dot(wn, ray.d) > 0) wn = -wn;
                best.normal = wn;
            }
        }
    }
    return best;
}

} // namespace hg
