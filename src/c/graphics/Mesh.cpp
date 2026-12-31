#include "Mesh.h"
#include "PathUtf8.h"
#include "ThreadPool.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace hg {

void Mesh::recomputeNormals() {
    const size_t nv = positions.size();
    const size_t nt = triangleCount();
    normals.assign(nv, Vec3(0, 0, 0));
    if (nv == 0) return;
    // Face normals computed in parallel, then accumulated per vertex using a
    // vertex->triangle incidence list so each vertex is written by one thread only.
    std::vector<Vec3> faceN(nt);
    parallelFor(0, nt, 4096, [&](size_t lo, size_t hi) {
        for (size_t t = lo; t < hi; ++t) {
            const Vec3& a = positions[indices[3 * t]];
            const Vec3& b = positions[indices[3 * t + 1]];
            const Vec3& c = positions[indices[3 * t + 2]];
            faceN[t] = cross(b - a, c - a);  // length = 2*area (area weighting)
        }
    });
    std::vector<uint32_t> counts(nv + 1, 0);
    for (uint32_t idx : indices) counts[idx + 1]++;
    for (size_t i = 1; i <= nv; ++i) counts[i] += counts[i - 1];
    std::vector<uint32_t> incident(indices.size());
    std::vector<uint32_t> fill(counts.begin(), counts.end() - 1);
    for (size_t i = 0; i < indices.size(); ++i) incident[fill[indices[i]]++] = static_cast<uint32_t>(i / 3);
    parallelFor(0, nv, 4096, [&](size_t lo, size_t hi) {
        for (size_t v = lo; v < hi; ++v) {
            Vec3 n(0, 0, 0);
            for (uint32_t k = counts[v]; k < counts[v + 1]; ++k) n += faceN[incident[k]];
            normals[v] = normalize(n);
            if (length(normals[v]) == 0.0f) normals[v] = Vec3(0, 1, 0);
        }
    });
}

void Mesh::bounds(Vec3& bmin, Vec3& bmax) const {
    bmin = Vec3(1e30f);
    bmax = Vec3(-1e30f);
    for (const auto& p : positions) { bmin = vmin(bmin, p); bmax = vmax(bmax, p); }
    if (positions.empty()) { bmin = Vec3(0.0f); bmax = Vec3(0.0f); }
}

void Mesh::subdivide() {
    const size_t nt = triangleCount();
    std::unordered_map<uint64_t, uint32_t> edgeMid;
    edgeMid.reserve(nt * 2);
    auto key = [](uint32_t a, uint32_t b) {
        if (a > b) std::swap(a, b);
        return (static_cast<uint64_t>(a) << 32) | b;
    };
    std::vector<uint32_t> out;
    out.reserve(nt * 12);
    auto mid = [&](uint32_t a, uint32_t b) {
        uint64_t k = key(a, b);
        auto it = edgeMid.find(k);
        if (it != edgeMid.end()) return it->second;
        uint32_t id = static_cast<uint32_t>(positions.size());
        positions.push_back((positions[a] + positions[b]) * 0.5f);
        edgeMid.emplace(k, id);
        return id;
    };
    for (size_t t = 0; t < nt; ++t) {
        uint32_t a = indices[3 * t], b = indices[3 * t + 1], c = indices[3 * t + 2];
        uint32_t ab = mid(a, b), bc = mid(b, c), ca = mid(c, a);
        uint32_t tri[12] = {a, ab, ca, ab, b, bc, ca, bc, c, ab, bc, ca};
        out.insert(out.end(), tri, tri + 12);
    }
    indices.swap(out);
    invalidateTopology();
    recomputeNormals();
}

void Mesh::buildAdjacency() {
    const size_t nv = positions.size();
    std::vector<std::vector<uint32_t>> tmp(nv);
    for (size_t t = 0; t + 2 < indices.size(); t += 3) {
        for (int e = 0; e < 3; ++e) {
            uint32_t a = indices[t + e], b = indices[t + (e + 1) % 3];
            tmp[a].push_back(b);
            tmp[b].push_back(a);
        }
    }
    adjOffsets_.assign(nv + 1, 0);
    adjList_.clear();
    for (size_t v = 0; v < nv; ++v) {
        auto& l = tmp[v];
        std::sort(l.begin(), l.end());
        l.erase(std::unique(l.begin(), l.end()), l.end());
        adjOffsets_[v] = static_cast<uint32_t>(adjList_.size());
        adjList_.insert(adjList_.end(), l.begin(), l.end());
    }
    adjOffsets_[nv] = static_cast<uint32_t>(adjList_.size());
    adjacencyValid_ = true;
}

const std::vector<uint32_t>& Mesh::adjacencyOffsets() {
    if (!adjacencyValid_ || adjOffsets_.size() != positions.size() + 1) buildAdjacency();
    return adjOffsets_;
}
const std::vector<uint32_t>& Mesh::adjacencyList() {
    if (!adjacencyValid_ || adjOffsets_.size() != positions.size() + 1) buildAdjacency();
    return adjList_;
}

void Mesh::smooth(int iterations, float factor) {
    const auto& off = adjacencyOffsets();
    const auto& adj = adjacencyList();
    std::vector<Vec3> src;
    for (int it = 0; it < iterations; ++it) {
        src = positions;
        parallelFor(0, positions.size(), 2048, [&](size_t lo, size_t hi) {
            for (size_t v = lo; v < hi; ++v) {
                uint32_t b = off[v], e = off[v + 1];
                if (b == e) continue;
                Vec3 avg(0, 0, 0);
                for (uint32_t k = b; k < e; ++k) avg += src[adj[k]];
                avg = avg / static_cast<float>(e - b);
                positions[v] = lerp(src[v], avg, factor);
            }
        });
    }
    recomputeNormals();
}

void Mesh::weld(float epsilon) {
    const float inv = 1.0f / std::max(epsilon, 1e-9f);
    struct KeyHash {
        size_t operator()(const std::tuple<long long, long long, long long>& k) const {
            return std::hash<long long>()(std::get<0>(k)) ^ (std::hash<long long>()(std::get<1>(k)) << 1) ^
                   (std::hash<long long>()(std::get<2>(k)) << 2);
        }
    };
    std::unordered_map<std::tuple<long long, long long, long long>, uint32_t, KeyHash> map;
    std::vector<Vec3> np;
    std::vector<uint32_t> remap(positions.size());
    for (size_t i = 0; i < positions.size(); ++i) {
        const Vec3& p = positions[i];
        auto k = std::make_tuple(std::llround(p.x * inv), std::llround(p.y * inv), std::llround(p.z * inv));
        auto it = map.find(k);
        if (it == map.end()) {
            uint32_t id = static_cast<uint32_t>(np.size());
            map.emplace(k, id);
            np.push_back(p);
            remap[i] = id;
        } else {
            remap[i] = it->second;
        }
    }
    std::vector<uint32_t> ni;
    ni.reserve(indices.size());
    for (size_t t = 0; t + 2 < indices.size(); t += 3) {
        uint32_t a = remap[indices[t]], b = remap[indices[t + 1]], c = remap[indices[t + 2]];
        if (a == b || b == c || a == c) continue;  // degenerate after welding
        ni.push_back(a); ni.push_back(b); ni.push_back(c);
    }
    positions.swap(np);
    indices.swap(ni);
    invalidateTopology();
    recomputeNormals();
}

// ---------------------------------------------------------------- primitives
namespace {

void addQuad(Mesh& m, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    // a-b-c-d counter-clockwise when seen from outside
    uint32_t t[6] = {a, b, c, a, c, d};
    m.indices.insert(m.indices.end(), t, t + 6);
}

Mesh makeGrid(int n) {
    // Plane in XZ, size 2, facing +Y.
    Mesh m;
    n = std::max(1, n);
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i)
            m.positions.emplace_back(-1.0f + 2.0f * i / n, 0.0f, -1.0f + 2.0f * j / n);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            uint32_t a = j * (n + 1) + i, b = a + 1, c = a + (n + 1) + 1, d = a + (n + 1);
            addQuad(m, a, d, c, b);
        }
    return m;
}

Mesh makeCube(int n) {
    // Subdivided cube built from six grids; welded so it is a closed surface.
    Mesh m;
    n = std::max(1, n);
    struct Face { Vec3 o, u, v; };
    const Face faces[6] = {
        {{-1, -1, 1}, {2, 0, 0}, {0, 2, 0}},   // +Z
        {{1, -1, -1}, {-2, 0, 0}, {0, 2, 0}},  // -Z
        {{1, -1, 1}, {0, 0, -2}, {0, 2, 0}},   // +X
        {{-1, -1, -1}, {0, 0, 2}, {0, 2, 0}},  // -X
        {{-1, 1, 1}, {2, 0, 0}, {0, 0, -2}},   // +Y
        {{-1, -1, -1}, {2, 0, 0}, {0, 0, 2}},  // -Y
    };
    for (const auto& f : faces) {
        uint32_t base = static_cast<uint32_t>(m.positions.size());
        for (int j = 0; j <= n; ++j)
            for (int i = 0; i <= n; ++i)
                m.positions.push_back(f.o + f.u * (float(i) / n) + f.v * (float(j) / n));
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                uint32_t a = base + j * (n + 1) + i;
                addQuad(m, a, a + 1, a + (n + 1) + 1, a + (n + 1));
            }
    }
    m.weld(1e-5f);
    return m;
}

Mesh makeUVSphere(int seg) {
    Mesh m;
    int rings = std::max(3, seg);
    int sectors = std::max(3, seg * 2);
    m.positions.emplace_back(0, 1, 0);
    for (int r = 1; r < rings; ++r) {
        float phi = kPi * r / rings;
        for (int s = 0; s < sectors; ++s) {
            float th = 2 * kPi * s / sectors;
            m.positions.emplace_back(std::sin(phi) * std::cos(th), std::cos(phi), -std::sin(phi) * std::sin(th));
        }
    }
    uint32_t bottom = static_cast<uint32_t>(m.positions.size());
    m.positions.emplace_back(0, -1, 0);
    auto ring = [&](int r, int s) { return 1u + static_cast<uint32_t>((r - 1) * sectors + (s % sectors)); };
    for (int s = 0; s < sectors; ++s) {
        uint32_t t[3] = {0, ring(1, s), ring(1, s + 1)};
        m.indices.insert(m.indices.end(), t, t + 3);
    }
    for (int r = 1; r < rings - 1; ++r)
        for (int s = 0; s < sectors; ++s) addQuad(m, ring(r, s), ring(r + 1, s), ring(r + 1, s + 1), ring(r, s + 1));
    for (int s = 0; s < sectors; ++s) {
        uint32_t t[3] = {bottom, ring(rings - 1, s + 1), ring(rings - 1, s)};
        m.indices.insert(m.indices.end(), t, t + 3);
    }
    return m;
}

Mesh makeIcoSphere(int level) {
    Mesh m;
    const float t = (1.0f + std::sqrt(5.0f)) / 2.0f;
    Vec3 v[12] = {{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t},
                  {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
    for (auto& p : v) m.positions.push_back(normalize(p));
    uint32_t f[60] = {0, 11, 5, 0, 5, 1, 0, 1, 7, 0, 7, 10, 0, 10, 11, 1, 5, 9, 5, 11, 4, 11, 10, 2, 10, 7, 6, 7, 1, 8,
                      3, 9, 4, 3, 4, 2, 3, 2, 6, 3, 6, 8, 3, 8, 9, 4, 9, 5, 2, 4, 11, 6, 2, 10, 8, 6, 7, 9, 8, 1};
    m.indices.assign(f, f + 60);
    level = std::clamp(level, 0, 7);
    for (int i = 0; i < level; ++i) {
        m.subdivide();
        for (auto& p : m.positions) p = normalize(p);
    }
    return m;
}

Mesh makeCylinder(int seg, bool cone) {
    Mesh m;
    int s = std::max(3, seg * 2);
    int rings = std::max(1, seg / 2);
    // side rings
    for (int r = 0; r <= rings; ++r) {
        float y = -1.0f + 2.0f * r / rings;
        float rad = cone ? (1.0f - float(r) / rings) : 1.0f;
        for (int i = 0; i < s; ++i) {
            float th = 2 * kPi * i / s;
            m.positions.emplace_back(rad * std::cos(th), y, -rad * std::sin(th));
        }
    }
    for (int r = 0; r < rings; ++r)
        for (int i = 0; i < s; ++i) {
            uint32_t a = r * s + i, b = r * s + (i + 1) % s;
            addQuad(m, a, b, b + s, a + s);
        }
    uint32_t bc = static_cast<uint32_t>(m.positions.size());
    m.positions.emplace_back(0, -1, 0);
    for (int i = 0; i < s; ++i) {
        uint32_t t[3] = {bc, static_cast<uint32_t>((i + 1) % s), static_cast<uint32_t>(i)};
        m.indices.insert(m.indices.end(), t, t + 3);
    }
    if (!cone) {
        uint32_t tc = static_cast<uint32_t>(m.positions.size());
        m.positions.emplace_back(0, 1, 0);
        uint32_t top = rings * s;
        for (int i = 0; i < s; ++i) {
            uint32_t t[3] = {tc, top + i, top + (i + 1) % s};
            m.indices.insert(m.indices.end(), t, t + 3);
        }
    }
    m.weld(1e-5f);  // collapses the cone apex ring into a single vertex
    return m;
}

Mesh makeTorus(int seg) {
    Mesh m;
    int major = std::max(6, seg * 2), minor = std::max(4, seg);
    const float R = 0.7f, r = 0.3f;
    for (int i = 0; i < major; ++i) {
        float u = 2 * kPi * i / major;
        for (int j = 0; j < minor; ++j) {
            float v = 2 * kPi * j / minor;
            float cx = (R + r * std::cos(v));
            m.positions.emplace_back(cx * std::cos(u), r * std::sin(v), -cx * std::sin(u));
        }
    }
    for (int i = 0; i < major; ++i)
        for (int j = 0; j < minor; ++j) {
            uint32_t a = i * minor + j, b = ((i + 1) % major) * minor + j;
            uint32_t c = ((i + 1) % major) * minor + (j + 1) % minor, d = i * minor + (j + 1) % minor;
            addQuad(m, a, b, c, d);
        }
    return m;
}

} // namespace

Mesh Mesh::makePrimitive(Primitive p, int detail) {
    Mesh m;
    switch (p) {
        case Primitive::Cube: m = makeCube(std::clamp(detail, 1, 64)); break;
        case Primitive::Plane: m = makeGrid(std::clamp(detail, 1, 256)); break;
        case Primitive::UVSphere: m = makeUVSphere(std::clamp(detail, 3, 256)); break;
        case Primitive::IcoSphere: m = makeIcoSphere(detail); break;
        case Primitive::Cylinder: m = makeCylinder(std::clamp(detail, 3, 256), false); break;
        case Primitive::Cone: m = makeCylinder(std::clamp(detail, 3, 256), true); break;
        case Primitive::Torus: m = makeTorus(std::clamp(detail, 3, 256)); break;
    }
    m.invalidateTopology();
    m.recomputeNormals();
    return m;
}

// ---------------------------------------------------------------- OBJ I/O
bool Mesh::writeObj(const std::string& path, const Mat4& xf, std::string& err) const {
    std::ofstream f(u8(path));
    if (!f) { err = "cannot open " + path + " for writing"; return false; }
    Mat4 nxf = xf.inverse().transposed();
    f << "# Exported by QuantaHaba habagfx\n";
    char buf[128];
    for (const auto& p : positions) {
        Vec3 q = xf.transformPoint(p);
        std::snprintf(buf, sizeof buf, "v %.6f %.6f %.6f\n", q.x, q.y, q.z);
        f << buf;
    }
    for (const auto& n : normals) {
        Vec3 q = normalize(nxf.transformDir(n));
        std::snprintf(buf, sizeof buf, "vn %.6f %.6f %.6f\n", q.x, q.y, q.z);
        f << buf;
    }
    for (size_t t = 0; t + 2 < indices.size(); t += 3) {
        uint32_t a = indices[t] + 1, b = indices[t + 1] + 1, c = indices[t + 2] + 1;
        f << "f " << a << "//" << a << ' ' << b << "//" << b << ' ' << c << "//" << c << '\n';
    }
    return static_cast<bool>(f);
}

bool Mesh::readObj(const std::string& path, Mesh& out, std::string& err) {
    std::ifstream f(u8(path));
    if (!f) { err = "cannot open " + path; return false; }
    out = Mesh();
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream ss(line);
        std::string tag;
        ss >> tag;
        if (tag == "v") {
            Vec3 p; ss >> p.x >> p.y >> p.z;
            out.positions.push_back(p);
        } else if (tag == "f") {
            std::vector<long> poly;
            std::string tok;
            while (ss >> tok) {
                long idx = std::strtol(tok.c_str(), nullptr, 10);  // stops at '/'
                if (idx < 0) idx = static_cast<long>(out.positions.size()) + idx + 1;
                if (idx <= 0 || idx > static_cast<long>(out.positions.size())) { err = "bad face index in OBJ"; return false; }
                poly.push_back(idx - 1);
            }
            for (size_t k = 1; k + 1 < poly.size(); ++k) {  // fan triangulation
                out.indices.push_back(static_cast<uint32_t>(poly[0]));
                out.indices.push_back(static_cast<uint32_t>(poly[k]));
                out.indices.push_back(static_cast<uint32_t>(poly[k + 1]));
            }
        }
    }
    if (out.positions.empty() || out.indices.empty()) { err = "OBJ contains no geometry"; return false; }
    out.weld(1e-6f);
    return true;
}

} // namespace hg
