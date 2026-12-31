#include "Render2D.h"
#include "ThreadPool.h"
#include <algorithm>
#include <cmath>

namespace hg {

namespace {

struct Edge {
    float x0, y0, x1, y1;  // y0 < y1
    float dxdy;
    int dir;
};

struct PreparedPath {
    std::vector<Edge> edges;  // sorted by y0
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    float r = 0, g = 0, b = 0, a = 0;  // premultiplied colour
    bool empty() const { return edges.empty() || a <= 0.0f; }
};

float signedArea(const std::vector<Vec2>& p) {
    float s = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const Vec2& a = p[i];
        const Vec2& b = p[(i + 1) % p.size()];
        s += a.x * b.y - b.x * a.y;
    }
    return s * 0.5f;
}

void addPolygon(PreparedPath& path, const std::vector<Vec2>& poly) {
    if (poly.size() < 3) return;
    // Non-finite geometry (from corrupt data or API misuse) is skipped; huge values are
    // far outside any viewport and are left to the clamped scan conversion below.
    for (const auto& p : poly)
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) return;
    for (size_t i = 0; i < poly.size(); ++i) {
        Vec2 a = poly[i], b = poly[(i + 1) % poly.size()];
        path.x0 = std::min(path.x0, a.x); path.x1 = std::max(path.x1, a.x);
        path.y0 = std::min(path.y0, a.y); path.y1 = std::max(path.y1, a.y);
        if (a.y == b.y) continue;
        Edge e;
        e.dir = a.y < b.y ? 1 : -1;
        if (a.y > b.y) std::swap(a, b);
        e.x0 = a.x; e.y0 = a.y; e.x1 = b.x; e.y1 = b.y;
        e.dxdy = (b.x - a.x) / (b.y - a.y);
        path.edges.push_back(e);
    }
}

void finalize(PreparedPath& p, const Color4& c, float alpha) {
    std::sort(p.edges.begin(), p.edges.end(), [](const Edge& a, const Edge& b) { return a.y0 < b.y0; });
    p.a = clampf(c.a * alpha, 0.0f, 1.0f);
    p.r = c.r * p.a; p.g = c.g * p.a; p.b = c.b * p.a;
}

std::vector<Vec2> circle(const Vec2& c, float r) {
    int seg = toIntClamped(r * 1.5f, 8, 48);
    std::vector<Vec2> out(seg);
    for (int i = 0; i < seg; ++i) {
        float a = 2 * kPi * i / seg;
        out[i] = {c.x + r * std::cos(a), c.y + r * std::sin(a)};
    }
    return out;
}

// Accumulates coverage of a path over rows [ry0, ry1) into `cov` (row-major, width W).
constexpr int kSub = 4;

void coverageRow(const PreparedPath& p, int y, int W, std::vector<float>& acc, std::vector<std::pair<float, int>>& xs,
                 int& xmin, int& xmax) {
    // `acc` must be zero on entry; the caller re-zeroes [xmin, xmax] after use.
    xmin = W; xmax = -1;
    for (int s = 0; s < kSub; ++s) {
        float sy = y + (s + 0.5f) / kSub;
        xs.clear();
        for (const Edge& e : p.edges) {
            if (e.y0 > sy) break;  // sorted by y0
            if (sy >= e.y1) continue;
            xs.emplace_back(e.x0 + (sy - e.y0) * e.dxdy, e.dir);
        }
        if (xs.size() < 2) continue;
        std::sort(xs.begin(), xs.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        int wind = 0;
        for (size_t i = 0; i + 1 < xs.size(); ++i) {
            wind += xs[i].second;
            if (wind == 0) continue;
            float xa = std::max(0.0f, xs[i].first), xb = std::min(static_cast<float>(W), xs[i + 1].first);
            if (xb <= xa) continue;
            const float wgt = 1.0f / kSub;
            int ia = static_cast<int>(xa), ib = static_cast<int>(xb);  // ib <= W (acc has W+1 slots)
            xmin = std::min(xmin, ia); xmax = std::max(xmax, std::min(ib, W - 1));
            if (ia == ib) { acc[ia] += (xb - xa) * wgt; continue; }
            acc[ia] += (ia + 1 - xa) * wgt;
            for (int k = ia + 1; k < ib; ++k) acc[k] += wgt;
            if (xb > ib) acc[ib] += (xb - ib) * wgt;
        }
    }
}

} // namespace

void strokePolygons(const std::vector<Vec2>& pts, bool closed, float width, std::vector<std::vector<Vec2>>& out) {
    out.clear();
    if (pts.empty() || width <= 0) return;
    const float hw = width * 0.5f;
    size_t n = pts.size();
    size_t segs = closed ? n : n - 1;
    for (size_t i = 0; i < segs; ++i) {
        Vec2 a = pts[i], b = pts[(i + 1) % n];
        Vec2 d = b - a;
        float len = length(d);
        if (len < 1e-6f) continue;
        Vec2 nn(-d.y / len * hw, d.x / len * hw);
        std::vector<Vec2> q = {a + nn, b + nn, b - nn, a - nn};
        if (signedArea(q) < 0) std::reverse(q.begin(), q.end());
        out.push_back(q);
    }
    // Round joins and caps: discs at every vertex (unioned by non-zero winding).
    if (width > 1.5f || n == 1)
        for (size_t i = 0; i < n; ++i) {
            auto c = circle(pts[i], hw);
            if (signedArea(c) < 0) std::reverse(c.begin(), c.end());
            out.push_back(std::move(c));
        }
}

void render2D(const Canvas2D& base, const std::vector<CanvasPass>& passes, const View2D& view, int W, int H,
              uint8_t* rgba) {
    W = std::max(1, W);
    H = std::max(1, H);
    std::vector<float> img(static_cast<size_t>(W) * H * 4);
    // Background: workspace grey outside the page, checkerboard under transparent page colour.
    const float cx0 = view.panX, cy0 = view.panY;
    const float cx1 = view.panX + base.width * view.zoom, cy1 = view.panY + base.height * view.zoom;
    const Color4 bg = base.background;
    parallelFor(0, static_cast<size_t>(H), 16, [&](size_t lo, size_t hi) {
        for (size_t y = lo; y < hi; ++y)
            for (int x = 0; x < W; ++x) {
                float* px = &img[(y * W + x) * 4];
                float fx = x + 0.5f, fy = y + 0.5f;
                bool inside = fx >= cx0 && fx < cx1 && fy >= cy0 && fy < cy1;
                if (!inside) {
                    bool shadow = fx >= cx0 + 4 && fx < cx1 + 4 && fy >= cy0 + 4 && fy < cy1 + 4;
                    float g = shadow ? 0.55f : 0.70f;
                    px[0] = g; px[1] = g * 1.01f; px[2] = g * 1.03f; px[3] = 1.0f;
                    continue;
                }
                float chk = (((x / 8) + (y / 8)) & 1) ? 0.92f : 0.78f;
                px[0] = bg.r * bg.a + chk * (1 - bg.a);
                px[1] = bg.g * bg.a + chk * (1 - bg.a);
                px[2] = bg.b * bg.a + chk * (1 - bg.a);
                px[3] = 1.0f;
            }
    });

    // Prepare geometry for all passes (parallel over shapes).
    std::vector<PreparedPath> paths;
    for (const auto& pass : passes) {
        if (!pass.canvas) continue;
        auto order = pass.canvas->paintOrder();
        std::vector<PreparedPath> local(order.size() * 2);
        parallelFor(0, order.size(), 4, [&](size_t lo, size_t hi) {
            std::vector<Vec2> outline;
            std::vector<std::vector<Vec2>> strokes;
            for (size_t i = lo; i < hi; ++i) {
                const Shape& s = *order[i];
                const Layer* layer = pass.canvas->findLayer(s.layerId);
                if (layer && !layer->visible) continue;
                float alpha = s.opacity * (layer ? layer->opacity : 1.0f) * pass.alpha;
                if (alpha <= 0) continue;
                bool closed = s.outline(outline);
                for (auto& p : outline) p = Vec2(p.x * view.zoom + view.panX, p.y * view.zoom + view.panY);
                auto tinted = [&](Color4 c) {
                    if (pass.tint.a > 0) {
                        c.r = lerpf(c.r, pass.tint.r, pass.tint.a);
                        c.g = lerpf(c.g, pass.tint.g, pass.tint.a);
                        c.b = lerpf(c.b, pass.tint.b, pass.tint.a);
                    }
                    return c;
                };
                if (closed && s.fill.a > 0 && outline.size() >= 3) {
                    addPolygon(local[2 * i], outline);
                    finalize(local[2 * i], tinted(s.fill), alpha);
                }
                if (s.stroke.a > 0 && s.strokeWidth > 0 && !outline.empty()) {
                    strokePolygons(outline, closed, std::max(0.75f, s.strokeWidth * view.zoom), strokes);
                    for (const auto& poly : strokes) addPolygon(local[2 * i + 1], poly);
                    finalize(local[2 * i + 1], tinted(s.stroke), alpha);
                }
            }
        });
        for (auto& p : local)
            if (!p.empty()) paths.push_back(std::move(p));
    }

    // Rasterize: row bands in parallel; every band composites all paths in order.
    parallelFor(0, static_cast<size_t>(H), 8, [&](size_t lo, size_t hi) {
        std::vector<float> acc(static_cast<size_t>(W) + 1);
        std::vector<std::pair<float, int>> xs;
        for (const auto& p : paths) {
            int py0 = std::max(static_cast<int>(lo), toIntClamped(std::floor(p.y0), -kIntRange, kIntRange));
            int py1 = std::min(static_cast<int>(hi) - 1, toIntClamped(std::ceil(p.y1), -kIntRange, kIntRange));
            if (p.x1 < 0 || p.x0 >= W) continue;
            for (int y = py0; y <= py1; ++y) {
                int xmin, xmax;
                coverageRow(p, y, W, acc, xs, xmin, xmax);
                acc[static_cast<size_t>(W)] = 0.0f;
                for (int x = xmin; x <= xmax; ++x) {
                    float c = std::min(1.0f, acc[x]);
                    acc[x] = 0.0f;
                    if (c <= 0) continue;
                    float* px = &img[(static_cast<size_t>(y) * W + x) * 4];
                    float ia = 1.0f - p.a * c;
                    px[0] = p.r * c + px[0] * ia;
                    px[1] = p.g * c + px[1] * ia;
                    px[2] = p.b * c + px[2] * ia;
                }
            }
        }
        for (size_t y = lo; y < hi; ++y)
            for (int x = 0; x < W; ++x) {
                const float* s = &img[(y * W + x) * 4];
                uint8_t* o = rgba + (y * W + x) * 4;
                o[0] = toByte(s[0]); o[1] = toByte(s[1]); o[2] = toByte(s[2]); o[3] = 255;
            }
    });
}

namespace {

bool pointInPolygon(const std::vector<Vec2>& poly, float x, float y) {
    int wind = 0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const Vec2& a = poly[i];
        const Vec2& b = poly[(i + 1) % poly.size()];
        if (a.y <= y) {
            if (b.y > y && (b.x - a.x) * (y - a.y) - (x - a.x) * (b.y - a.y) > 0) ++wind;
        } else if (b.y <= y && (b.x - a.x) * (y - a.y) - (x - a.x) * (b.y - a.y) < 0) {
            --wind;
        }
    }
    return wind != 0;
}

float distToSegment(const Vec2& p, const Vec2& a, const Vec2& b) {
    Vec2 ab = b - a;
    float l2 = dot(ab, ab);
    float t = l2 > 0 ? clampf(dot(p - a, ab) / l2, 0.0f, 1.0f) : 0.0f;
    return length(p - (a + ab * t));
}

} // namespace

uint32_t hitTest2D(const Canvas2D& canvas, float x, float y, float tol) {
    auto order = canvas.paintOrder();
    std::vector<Vec2> outline;
    Vec2 p(x, y);
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        const Shape& s = **it;
        const Layer* l = canvas.findLayer(s.layerId);
        if (l && (!l->visible || l->locked)) continue;
        bool closed = s.outline(outline);
        if (outline.empty()) continue;
        if (closed && s.fill.a > 0 && outline.size() >= 3 && pointInPolygon(outline, x, y)) return s.id;
        float reach = (s.stroke.a > 0 ? s.strokeWidth * 0.5f : 0.0f) + tol;
        size_t segs = closed ? outline.size() : outline.size() - 1;
        if (outline.size() == 1 && length(p - outline[0]) <= reach) return s.id;
        for (size_t i = 0; i < segs; ++i)
            if (distToSegment(p, outline[i], outline[(i + 1) % outline.size()]) <= reach) return s.id;
    }
    return 0;
}

} // namespace hg
