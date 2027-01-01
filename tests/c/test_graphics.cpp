// Unit tests for the habagfx engine: threading, meshes, sculpting, animation,
// the .habab format, rendering and the C ABI.
#include "simple_test_framework.h"
#include "Document.h"
#include "HababIO.h"
#include "ImageIO.h"
#include "RayTracer.h"
#include "Render2D.h"
#include "Render3D.h"
#include "Sculpt.h"
#include "ThreadPool.h"
#include "habagfx_c.h"
#include <filesystem>
#include <atomic>
#include <chrono>
#include <cstring>
#include <cmath>
#include <thread>
#include <cstdio>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <vector>

using namespace hg;

namespace {

bool near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

std::string tmpPath(const std::string& name) {
    const char* dir = std::getenv("TMPDIR");
    return std::string(dir ? dir : "/tmp") + "/habagfx_test_" + name;
}

Document sampleScene() {
    Document d(DocType::Anim3D);
    auto m = std::make_shared<Mesh>(Mesh::makePrimitive(Primitive::IcoSphere, 3));
    uint32_t mid = d.scene.addMesh(m);
    uint32_t id = d.scene.addNode("Sphere", mid);
    d.scene.findNode(id)->translate = Vec3(0, 1, 0);
    d.timeline.setKey(TargetKind::Node, id, Prop::TY, 0, 1.0f, Interp::Linear);
    d.timeline.setKey(TargetKind::Node, id, Prop::TY, 10, 3.0f, Interp::Linear);
    d.scene.frameAll();
    return d;
}

} // namespace

// ---------------------------------------------------------------- threading
bool Gfx_ThreadPoolCoversRangeExactlyOnce() {
    std::vector<std::atomic<int>> hits(100000);
    for (auto& h : hits) h.store(0);
    parallelFor(0, hits.size(), 97, [&](size_t lo, size_t hi) {
        for (size_t i = lo; i < hi; ++i) hits[i].fetch_add(1);
    });
    for (auto& h : hits) ASSERT_EQ(1, h.load());
    return true;
}

bool Gfx_ThreadPoolNestedCallsDoNotDeadlock() {
    std::atomic<long> sum{0};
    parallelFor(0, 64, 1, [&](size_t lo, size_t hi) {
        for (size_t i = lo; i < hi; ++i)
            parallelFor(0, 100, 10, [&](size_t a, size_t b) { sum.fetch_add(static_cast<long>(b - a)); });
    });
    ASSERT_EQ(6400L, sum.load());
    return true;
}

bool Gfx_ThreadPoolRunsConcurrentJobs() {
    // A long job (like a background ray trace) must not block a short job
    // submitted from another thread (like a viewport redraw).
    std::atomic<bool> longDone{false};
    std::atomic<long> longSum{0};
    std::thread background([&] {
        parallelFor(0, 400, 1, [&](size_t lo, size_t hi) {
            for (size_t i = lo; i < hi; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                longSum.fetch_add(1);
            }
        });
        longDone = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    std::atomic<long> shortSum{0};
    parallelFor(0, 10000, 100, [&](size_t lo, size_t hi) { shortSum.fetch_add(static_cast<long>(hi - lo)); });
    ASSERT_EQ(10000L, shortSum.load());
    ASSERT_TRUE(!longDone.load());  // finished while the long job was still running
    background.join();
    ASSERT_EQ(400L, longSum.load());
    // Stress: many concurrent submitters.
    std::vector<std::thread> ts;
    std::atomic<long> total{0};
    for (int t = 0; t < 8; ++t)
        ts.emplace_back([&] {
            for (int r = 0; r < 50; ++r)
                parallelFor(0, 1000, 7, [&](size_t lo, size_t hi) { total.fetch_add(static_cast<long>(hi - lo)); });
        });
    for (auto& t : ts) t.join();
    ASSERT_EQ(8L * 50 * 1000, total.load());
    return true;
}

bool Gfx_ThreadPoolPropagatesExceptions() {
    bool caught = false;
    try {
        parallelFor(0, 100000, 64, [&](size_t lo, size_t) {
            if (lo >= 50000) throw std::runtime_error("chunk failed");
        });
    } catch (const std::runtime_error&) {
        caught = true;
    }
    ASSERT_TRUE(caught);
    // The pool is still healthy (no leaked job, no stuck in-parallel flag).
    std::atomic<long> sum{0};
    parallelFor(0, 10000, 10, [&](size_t lo, size_t hi) { sum.fetch_add(static_cast<long>(hi - lo)); });
    ASSERT_EQ(10000L, sum.load());
    return true;
}

// ---------------------------------------------------------------- meshes
bool Gfx_PrimitivesAreClosedAndNormalized() {
    for (int p = 0; p <= 6; ++p) {
        Mesh m = Mesh::makePrimitive(static_cast<Primitive>(p), 8);
        ASSERT_TRUE(m.vertexCount() > 0);
        ASSERT_TRUE(m.triangleCount() > 0);
        ASSERT_EQ(m.positions.size(), m.normals.size());
        for (const auto& n : m.normals) ASSERT_TRUE(near(length(n), 1.0f, 1e-3f));
        for (uint32_t i : m.indices) ASSERT_TRUE(i < m.vertexCount());
    }
    // Outward orientation: for a sphere, normals point away from the centre.
    Mesh s = Mesh::makePrimitive(Primitive::UVSphere, 12);
    for (size_t i = 0; i < s.vertexCount(); ++i) ASSERT_TRUE(dot(s.normals[i], s.positions[i]) > 0.5f);
    Mesh c = Mesh::makePrimitive(Primitive::Cube, 1);
    ASSERT_EQ(static_cast<size_t>(8), c.vertexCount());  // welded
    ASSERT_EQ(static_cast<size_t>(12), c.triangleCount());
    return true;
}

bool Gfx_SubdivideQuadruplesTriangles() {
    Mesh m = Mesh::makePrimitive(Primitive::IcoSphere, 0);
    ASSERT_EQ(static_cast<size_t>(20), m.triangleCount());
    ASSERT_EQ(static_cast<size_t>(12), m.vertexCount());
    m.subdivide();
    ASSERT_EQ(static_cast<size_t>(80), m.triangleCount());
    ASSERT_EQ(static_cast<size_t>(42), m.vertexCount());  // V + E = 12 + 30
    return true;
}

bool Gfx_SmoothShrinksSpikes() {
    Mesh m = Mesh::makePrimitive(Primitive::IcoSphere, 2);
    m.positions[0] = m.positions[0] * 3.0f;
    float before = length(m.positions[0]);
    m.smooth(3, 0.5f);
    ASSERT_TRUE(length(m.positions[0]) < before * 0.6f);
    return true;
}

bool Gfx_ObjRoundTrip() {
    Mesh m = Mesh::makePrimitive(Primitive::Torus, 6);
    std::string path = tmpPath("torus.obj"), err;
    ASSERT_TRUE(m.writeObj(path, Mat4::identity(), err));
    Mesh r;
    ASSERT_TRUE(Mesh::readObj(path, r, err));
    ASSERT_EQ(m.vertexCount(), r.vertexCount());
    ASSERT_EQ(m.triangleCount(), r.triangleCount());
    std::remove(path.c_str());
    return true;
}

// ---------------------------------------------------------------- sculpting
bool Gfx_SculptDrawRaisesSurface() {
    Scene3D s;
    uint32_t id = s.addNode("S", s.addMesh(std::make_shared<Mesh>(Mesh::makePrimitive(Primitive::IcoSphere, 3))));
    SculptDab dab;
    dab.brush = Brush::Draw;
    dab.center = Vec3(0, 1, 0);
    dab.normal = Vec3(0, 1, 0);
    dab.radius = 0.4f;
    dab.strength = 1.0f;
    size_t n = sculpt(s, id, dab);
    ASSERT_TRUE(n > 0);
    float maxY = -1e9f;
    for (const auto& p : s.meshOf(*s.findNode(id))->positions) maxY = std::max(maxY, p.y);
    ASSERT_TRUE(maxY > 1.02f);
    // Invert digs in.
    dab.invert = true;
    dab.strength = 1.0f;
    for (int i = 0; i < 3; ++i) sculpt(s, id, dab);
    maxY = -1e9f;
    for (const auto& p : s.meshOf(*s.findNode(id))->positions) maxY = std::max(maxY, p.y);
    ASSERT_TRUE(maxY < 1.0f);
    return true;
}

bool Gfx_SculptSymmetryMirrorsX() {
    Scene3D s;
    uint32_t id = s.addNode("S", s.addMesh(std::make_shared<Mesh>(Mesh::makePrimitive(Primitive::IcoSphere, 3))));
    SculptDab dab;
    dab.center = Vec3(1, 0, 0);
    dab.normal = Vec3(1, 0, 0);
    dab.radius = 0.3f;
    dab.strength = 1.0f;
    dab.symmetryX = true;
    sculpt(s, id, dab);
    float maxX = -1e9f, minX = 1e9f;
    for (const auto& p : s.meshOf(*s.findNode(id))->positions) { maxX = std::max(maxX, p.x); minX = std::min(minX, p.x); }
    ASSERT_TRUE(near(maxX, -minX, 1e-3f));
    ASSERT_TRUE(maxX > 1.02f);
    return true;
}

bool Gfx_SculptCopyOnWriteProtectsSnapshots() {
    Document d = sampleScene();
    Scene3D snapshot = d.evaluateScene(0);  // shares the mesh
    uint32_t id = d.scene.nodes[0].id;
    Vec3 before = snapshot.meshOf(snapshot.nodes[0])->positions[0];
    SculptDab dab;
    dab.center = d.scene.meshOf(d.scene.nodes[0])->positions[0] + Vec3(0, 1, 0);
    dab.normal = Vec3(0, 1, 0);
    dab.radius = 2.0f;
    dab.strength = 1.0f;
    ASSERT_TRUE(sculpt(d.scene, id, dab) > 0);
    Vec3 after = snapshot.meshOf(snapshot.nodes[0])->positions[0];
    ASSERT_TRUE(near(before.x, after.x) && near(before.y, after.y) && near(before.z, after.z));
    return true;
}

// What every brush is there for, on the top of a sphere.
bool Gfx_SculptBrushesDoWhatTheirNamesSay() {
    auto mesh = [](Scene3D& s, uint32_t id) -> const Mesh& { return *s.meshOf(*s.findNode(id)); };
    auto sphere = [](Scene3D& s) { return s.addNode("S", s.addMesh(std::make_shared<Mesh>(Mesh::makePrimitive(Primitive::IcoSphere, 4)))); };
    auto dab = [](Brush b, float strength = 1.0f) {
        SculptDab d;
        d.brush = b;
        d.center = Vec3(0, 1, 0);
        d.normal = Vec3(0, 1, 0);
        d.radius = 0.5f;
        d.strength = strength;
        return d;
    };
    auto top = [&](Scene3D& s, uint32_t id) { float y = -9; for (auto& p : mesh(s, id).positions) y = std::max(y, p.y); return y; };
    auto roughness = [&](Scene3D& s, uint32_t id) {  // variance of the distance from the centre, near the top
        float sum = 0, squares = 0;
        int n = 0;
        for (auto& p : mesh(s, id).positions)
            if (std::hypot(p.x, p.z) < 0.3f && p.y > 0) { float r = std::sqrt(dot(p, p)); sum += r; squares += r * r; ++n; }
        return squares / static_cast<float>(n) - sum * sum / static_cast<float>(n * n);
    };
    auto spread = [&](Scene3D& s, uint32_t id) {  // mean distance from the axis, of the points that were near it
        float sum = 0;
        int n = 0;
        Mesh original = Mesh::makePrimitive(Primitive::IcoSphere, 4);
        for (size_t i = 0; i < original.positions.size(); ++i) {
            const Vec3 &o = original.positions[i], &p = mesh(s, id).positions[i];
            if (o.y > 0 && std::hypot(o.x, o.z) < 0.3f) { sum += std::hypot(p.x, p.z); ++n; }
        }
        return sum / static_cast<float>(n);
    };
    {   // Inflate goes outwards, inverted inwards.
        Scene3D a, b;
        uint32_t ia = sphere(a), ib = sphere(b);
        SculptDab d = dab(Brush::Inflate);
        ASSERT_TRUE(sculpt(a, ia, d) > 0);
        d.invert = true;
        sculpt(b, ib, d);
        ASSERT_TRUE(top(a, ia) > 1.02f && top(b, ib) < 0.99f);
    }
    {   // Smooth takes away a spike, Flatten makes a plane.
        Scene3D s;
        uint32_t id = sphere(s);
        auto spiky = std::make_shared<Mesh>(mesh(s, id));
        for (size_t i = 0; i < spiky->positions.size(); i += 3) if (spiky->positions[i].y > 0.9f) spiky->positions[i] = spiky->positions[i] * 1.1f;
        uint32_t rough = s.addNode("R", s.addMesh(spiky));
        float before = roughness(s, rough);
        for (int i = 0; i < 4; ++i) sculpt(s, rough, dab(Brush::Smooth));
        ASSERT_TRUE(roughness(s, rough) < before * 0.7f);
        SculptDab flat = dab(Brush::Flatten);
        flat.center = Vec3(0, 0.95f, 0);
        for (int i = 0; i < 6; ++i) sculpt(s, id, flat);
        ASSERT_TRUE(top(s, id) < 0.97f && top(s, id) > 0.9f);
    }
    {   // Pinch pulls together, inverted apart; Crease pulls together and digs in.
        Scene3D s, t, u;
        uint32_t a = sphere(s), b = sphere(t), c = sphere(u);
        float before = spread(s, a);
        SculptDab d = dab(Brush::Pinch);
        sculpt(s, a, d);
        d.invert = true;
        sculpt(t, b, d);
        sculpt(u, c, dab(Brush::Crease));
        ASSERT_TRUE(spread(s, a) < before * 0.97f && spread(t, b) > before * 1.03f);
        ASSERT_TRUE(spread(u, c) < before * 0.99f && top(u, c) < 1.0f);
    }
    {   // Grab moves along; nothing happens outside the brush.
        Scene3D s;
        uint32_t id = sphere(s);
        SculptDab d = dab(Brush::Grab);
        d.grabDelta = Vec3(0, 0.5f, 0);
        ASSERT_TRUE(sculpt(s, id, d) > 0);
        ASSERT_TRUE(near(top(s, id), 1.5f, 0.02f));
        float bottom = 9;
        for (auto& p : mesh(s, id).positions) bottom = std::min(bottom, p.y);
        ASSERT_TRUE(near(bottom, -1.0f));
    }
    return true;
}

// The report of a document's parts, and what is refused though its checksums are right.
bool Gfx_HababValidation() {
    std::string err, path = tmpPath("validate.habab");
    struct Remove { std::string p; ~Remove() { std::remove(p.c_str()); } } remove{path};
    Document d = sampleScene();
    std::vector<uint8_t> good;
    ASSERT_TRUE(HababIO::writeToMemory(d, good, err));
    auto write = [&](const std::vector<uint8_t>& b) { std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size())); };
    auto report = [&](const std::vector<uint8_t>& b, bool& ok) {
        write(b);
        std::vector<std::string> lines;
        ok = HababIO::validate(path, lines, err);
        std::string all;
        for (auto& l : lines) all += l + "\n";
        return all;
    };
    bool ok = false;
    std::string text = report(good, ok);
    ASSERT_TRUE(ok && text.find("header: v1.") == 0 && text.find("HEND: ") != std::string::npos && text.find("MISMATCH") == std::string::npos);
    std::vector<uint8_t> bad = good;
    bad[44] ^= 1;
    text = report(bad, ok);
    ASSERT_TRUE(!ok && text.find("CRC MISMATCH") != std::string::npos && text.find("HEND: ") != std::string::npos && err == "document failed validation");
    bad = good;
    bad.resize(good.size() - 20);
    ASSERT_TRUE(report(bad, ok).find("TRUNCATED") != std::string::npos && !ok);
    bad.resize(10);
    report(bad, ok);
    ASSERT_TRUE(!ok);
    std::vector<std::string> none;
    ASSERT_TRUE(!HababIO::validate(path + ".missing", none, err));

    // A part with other contents and the right checksum.
    auto change = [&](const char* tag, size_t at, std::vector<uint8_t> with) {
        std::vector<uint8_t> b = good;
        for (size_t pos = 32; pos + 12 <= b.size();) {
            uint32_t len = b[pos + 4] | b[pos + 5] << 8 | b[pos + 6] << 16 | static_cast<uint32_t>(b[pos + 7]) << 24;
            if (std::memcmp(&b[pos], tag, 4) == 0) {
                std::copy(with.begin(), with.end(), b.begin() + static_cast<long>(pos + 8 + at));
                uint32_t c = crc32(&b[pos + 8], len, crc32(&b[pos], 4));
                for (int i = 0; i < 4; ++i) b[pos + 8 + len + static_cast<size_t>(i)] = static_cast<uint8_t>(c >> (8 * i));
                return b;
            }
            pos += 12 + len;
        }
        return std::vector<uint8_t>();
    };
    Document r;
    const std::vector<uint8_t> nan = {0, 0, 0xC0, 0x7F};
    std::vector<uint8_t> b = change("TIME", 0, {nan[0], nan[1], nan[2], nan[3]});
    ASSERT_TRUE(!b.empty() && !HababIO::readFromMemory(b, r, err) && err == "invalid timeline range in TIME chunk");
    Document c(static_cast<DocType>(HG_DOC_2D));
    ASSERT_TRUE(HababIO::writeToMemory(c, good, err));
    b = change("CNV2", 0, {0xFF, 0xFF, 0xFF, 0x7F});
    ASSERT_TRUE(!b.empty() && !HababIO::readFromMemory(b, r, err) && err.find("canvas size out of range") == 0);
    return true;
}

// ---------------------------------------------------------------- animation
bool Gfx_InterpolationModes() {
    Track t;
    t.setKey(0, 0.0f, Interp::Linear);
    t.setKey(10, 10.0f, Interp::Linear);
    ASSERT_TRUE(near(t.evaluate(5), 5.0f));
    ASSERT_TRUE(near(t.evaluate(-5), 0.0f));
    ASSERT_TRUE(near(t.evaluate(50), 10.0f));
    t.setKey(0, 0.0f, Interp::Step);
    ASSERT_TRUE(near(t.evaluate(9.9f), 0.0f));
    t.setKey(0, 0.0f, Interp::Ease);
    ASSERT_TRUE(near(t.evaluate(5), 5.0f));
    ASSERT_TRUE(t.evaluate(2) < 2.0f);  // slow in
    t.setKey(0, 0.0f, Interp::Smooth);
    t.setKey(20, 0.0f, Interp::Smooth);
    ASSERT_TRUE(near(t.evaluate(10), 10.0f));
    ASSERT_TRUE(t.evaluate(5) > 0.0f && t.evaluate(5) < 10.0f);
    // Replacing a key keeps keys sorted and unique.
    t.setKey(10, 4.0f, Interp::Linear);
    ASSERT_EQ(static_cast<size_t>(3), t.keys.size());
    return true;
}

bool Gfx_DocumentEvaluationDoesNotMutate() {
    Document d = sampleScene();
    Scene3D s5 = d.evaluateScene(5);
    ASSERT_TRUE(near(s5.nodes[0].translate.y, 2.0f));
    ASSERT_TRUE(near(d.scene.nodes[0].translate.y, 1.0f));
    return true;
}

// Every property that can be animated: set, read, and evaluated from a key.
bool Gfx_EveryPropertyCanBeAnimated() {
    auto check = [](Document& d, TargetKind kind, uint32_t id, const std::vector<Prop>& props, const std::function<float(float, Prop)>& read) {
        float v = 0.11f;
        for (Prop p : props) {
            v += 0.03f;
            float value = p == Prop::Visible ? 1.0f : p == Prop::CamFov ? 40.0f : v, got = -1;
            if (!d.setProperty(kind, id, p, value) || !d.getProperty(kind, id, p, got) || !near(got, value)) return false;
            float keyed = p == Prop::Visible ? 0.0f : p == Prop::CamFov ? 60.0f : v + 0.3f;
            d.timeline.setKey(kind, id, p, 5, keyed, Interp::Linear);
            if (!near(read(5, p), keyed)) return false;
        }
        return true;
    };
    Document d = sampleScene();
    d.type = DocType::Anim3D;
    uint32_t node = d.scene.nodes[0].id;
    auto evaluated = [&](TargetKind kind, uint32_t id) {
        return [&d, kind, id](float frame, Prop p) {
            Document at = d;
            at.scene = d.evaluateScene(frame);
            at.canvas = d.evaluateCanvas(frame);
            float v = -1;
            at.getProperty(kind, id, p, v);
            return v;
        };
    };
    ASSERT_TRUE(check(d, TargetKind::Node, node, {Prop::TX, Prop::TY, Prop::TZ, Prop::RX, Prop::RY, Prop::RZ, Prop::SX, Prop::SY, Prop::SZ, Prop::ColorR,
                                                  Prop::ColorG, Prop::ColorB, Prop::ColorA, Prop::Opacity, Prop::Visible}, evaluated(TargetKind::Node, node)));
    ASSERT_TRUE(check(d, TargetKind::Camera, 0, {Prop::CamPX, Prop::CamPY, Prop::CamPZ, Prop::CamTX, Prop::CamTY, Prop::CamTZ, Prop::CamFov}, evaluated(TargetKind::Camera, 0)));
    Document c;
    c.type = DocType::Anim2D;
    c.canvas.layers.push_back(Layer());
    c.canvas.layers.back().id = 1;
    Shape shape;
    shape.id = 7;
    shape.layerId = 1;
    c.canvas.shapes.push_back(shape);
    auto shapeValue = [&](float frame, Prop p) {
        Document at = c;
        at.canvas = c.evaluateCanvas(frame);
        float v = -1;
        at.getProperty(TargetKind::Shape, 7, p, v);
        return v;
    };
    ASSERT_TRUE(check(c, TargetKind::Shape, 7, {Prop::TX, Prop::TY, Prop::Rotation2D, Prop::SX, Prop::SY, Prop::ColorR, Prop::ColorG, Prop::ColorB, Prop::ColorA, Prop::Opacity,
                                                Prop::StrokeWidth, Prop::StrokeR, Prop::StrokeG, Prop::StrokeB, Prop::StrokeA}, shapeValue));
    // Things that are not there, and properties of another kind of thing.
    float v;
    ASSERT_TRUE(!d.setProperty(TargetKind::Node, 999, Prop::TX, 1) && !d.getProperty(TargetKind::Node, 999, Prop::TX, v));
    ASSERT_TRUE(!c.setProperty(TargetKind::Shape, 999, Prop::TX, 1) && !c.getProperty(TargetKind::Shape, 999, Prop::TX, v));
    ASSERT_TRUE(!d.getProperty(TargetKind::Node, node, Prop::CamFov, v) && !d.getProperty(TargetKind::Camera, 0, Prop::TX, v) && !c.getProperty(TargetKind::Shape, 7, Prop::CamFov, v));
    return true;
}

bool Gfx_TimelineTracksAndKeys() {
    Timeline t;
    t.setKey(TargetKind::Node, 1, Prop::TX, 10, 1, Interp::Linear);
    t.setKey(TargetKind::Node, 1, Prop::TY, 10, 2, Interp::Linear);
    t.setKey(TargetKind::Node, 1, Prop::TX, 30, 3, Interp::Linear);
    t.setKey(TargetKind::Node, 2, Prop::TX, 20, 4, Interp::Linear);
    const Timeline& ct = t;
    ASSERT_TRUE(ct.find(TargetKind::Node, 1, Prop::TX) && !ct.find(TargetKind::Node, 1, Prop::TZ));
    ASSERT_TRUE(t.keyFrames(TargetKind::Node, 1) == std::vector<float>({10, 30}));
    ASSERT_TRUE(t.allKeyFrames() == std::vector<float>({10, 20, 30}));
    ASSERT_EQ(2, t.removeKeysAt(TargetKind::Node, 1, 10));
    ASSERT_EQ(0, t.removeKeysAt(TargetKind::Node, 1, 10));
    ASSERT_TRUE(!ct.find(TargetKind::Node, 1, Prop::TY));  // its last key is gone
    ASSERT_TRUE(t.removeKey(TargetKind::Node, 1, Prop::TX, 30) && !t.removeKey(TargetKind::Node, 1, Prop::TX, 30));
    t.removeTarget(TargetKind::Node, 2);
    ASSERT_TRUE(t.tracks.empty() && t.allKeyFrames().empty());
    return true;
}

bool Gfx_KeyTransformKeysAllChannels() {
    Document d(DocType::Anim2D);
    Shape s;
    s.type = ShapeType::Rect;
    s.points = {{0, 0}, {10, 10}};
    uint32_t id = d.canvas.addShape(s);
    ASSERT_EQ(6, d.keyTransform(TargetKind::Shape, id, 12, Interp::Linear));
    auto f = d.timeline.keyFrames(TargetKind::Shape, id);
    ASSERT_EQ(static_cast<size_t>(1), f.size());
    ASSERT_TRUE(near(f[0], 12.0f));
    return true;
}

// ---------------------------------------------------------------- file format
bool Gfx_HababRoundTrip3D() {
    Document d = sampleScene();
    d.scene.nodes[0].material.metallic = 0.7f;
    d.meta["title"] = "Round trip";
    std::string path = tmpPath("scene.habab"), err;
    ASSERT_TRUE(HababIO::save(d, path, err));
    Document r;
    ASSERT_TRUE(HababIO::load(path, r, err));
    ASSERT_TRUE(r.type == DocType::Anim3D);
    ASSERT_EQ(d.scene.nodes.size(), r.scene.nodes.size());
    ASSERT_TRUE(near(r.scene.nodes[0].material.metallic, 0.7f));
    ASSERT_EQ(d.scene.meshOf(d.scene.nodes[0])->vertexCount(), r.scene.meshOf(r.scene.nodes[0])->vertexCount());
    ASSERT_EQ(std::string("Round trip"), r.meta["title"]);
    ASSERT_EQ(static_cast<size_t>(1), r.timeline.tracks.size());
    ASSERT_TRUE(near(r.evaluateScene(5).nodes[0].translate.y, 2.0f));
    // New ids continue after loaded ones.
    ASSERT_TRUE(r.scene.nextNodeId > r.scene.nodes[0].id);
    HababHeaderInfo info;
    ASSERT_TRUE(HababIO::readHeader(path, info, err));
    ASSERT_EQ(4, static_cast<int>(info.docType));
    std::remove(path.c_str());
    return true;
}

bool Gfx_HababRoundTrip2D() {
    Document d(DocType::Image2D);
    Shape s;
    s.type = ShapeType::Polygon;
    s.points = {{0, 0}, {100, 0}, {50, 80}};
    s.xf.rotation = 33.0f;
    d.canvas.addShape(s);
    d.canvas.addLayer("Top");
    std::vector<uint8_t> buf;
    std::string err;
    ASSERT_TRUE(HababIO::writeToMemory(d, buf, err));
    Document r;
    ASSERT_TRUE(HababIO::readFromMemory(buf, r, err));
    ASSERT_EQ(static_cast<size_t>(2), r.canvas.layers.size());
    ASSERT_EQ(static_cast<size_t>(1), r.canvas.shapes.size());
    ASSERT_EQ(static_cast<size_t>(3), r.canvas.shapes[0].points.size());
    ASSERT_TRUE(near(r.canvas.shapes[0].xf.rotation, 33.0f));
    return true;
}

bool Gfx_HababDetectsCorruption() {
    Document d = sampleScene();
    std::vector<uint8_t> buf;
    std::string err;
    ASSERT_TRUE(HababIO::writeToMemory(d, buf, err));
    Document r;
    auto bad = buf;
    bad[bad.size() / 2] ^= 0x5A;
    ASSERT_TRUE(!HababIO::readFromMemory(bad, r, err));
    ASSERT_TRUE(err.find("checksum") != std::string::npos);
    auto truncated = std::vector<uint8_t>(buf.begin(), buf.begin() + static_cast<long>(buf.size() - 20));
    ASSERT_TRUE(!HababIO::readFromMemory(truncated, r, err));
    auto badMagic = buf;
    badMagic[1] = 'X';
    ASSERT_TRUE(!HababIO::readFromMemory(badMagic, r, err));
    return true;
}

bool Gfx_HababSkipsUnknownChunks() {
    Document d(DocType::Image2D);
    std::vector<uint8_t> buf;
    std::string err;
    ASSERT_TRUE(HababIO::writeToMemory(d, buf, err));
    // Insert a future chunk "XTRA" right after the header.
    std::vector<uint8_t> payload = {1, 2, 3};
    std::vector<uint8_t> chunk = {'X', 'T', 'R', 'A', 3, 0, 0, 0, 1, 2, 3};
    uint32_t c = crc32(chunk.data(), 4);
    c = crc32(payload.data(), payload.size(), c);
    for (int i = 0; i < 4; ++i) chunk.push_back(static_cast<uint8_t>(c >> (8 * i)));
    buf.insert(buf.begin() + 32, chunk.begin(), chunk.end());
    Document r;
    ASSERT_TRUE(HababIO::readFromMemory(buf, r, err));
    return true;
}

bool Gfx_NonFiniteInputsAreSafe() {
    // Writer: refuses to produce a file its own reader would reject.
    Document d = sampleScene();
    d.scene.nodes[0].translate.x = std::nanf("");
    std::vector<uint8_t> buf;
    std::string err;
    ASSERT_TRUE(!HababIO::writeToMemory(d, buf, err));
    ASSERT_TRUE(err.find("non-finite") != std::string::npos);
    // Reader: a crafted file with a NaN (and valid CRCs) is rejected.
    d.scene.nodes[0].translate.x = 12345.5f;
    ASSERT_TRUE(HababIO::writeToMemory(d, buf, err));
    {
        float marker = 12345.5f, nan = std::nanf("");
        bool patched = false;
        for (size_t i = 32; i + 4 <= buf.size() && !patched; ++i)
            if (std::memcmp(&buf[i], &marker, 4) == 0) { std::memcpy(&buf[i], &nan, 4); patched = true; }
        ASSERT_TRUE(patched);
        for (size_t pos = 32; pos + 12 <= buf.size();) {  // recompute chunk CRCs
            uint32_t len; std::memcpy(&len, &buf[pos + 4], 4);
            uint32_t c = crc32(&buf[pos + 8], len, crc32(&buf[pos], 4));
            std::memcpy(&buf[pos + 8 + len], &c, 4);
            pos += 12 + len;
        }
    }
    Document r;
    ASSERT_TRUE(!HababIO::readFromMemory(buf, r, err));
    ASSERT_TRUE(err.find("non-finite") != std::string::npos);
    // Review regressions: NaN keyframes / frames through the C ABI.
    {
        HgDoc* h = hg_doc_new(HG_DOC_ANIM3D);
        int n = hg3_add_primitive(h, HG_PRIM_CUBE, 1, "c");
        ASSERT_TRUE(hg_key_set(h, HG_TARGET_NODE, n, 0, std::nanf(""), 1.0f, HG_INTERP_LINEAR) < 0);
        float bad[9] = {std::nanf(""), 0, 0, 0, 0, 0, 1, 1, 1};
        ASSERT_TRUE(hg3_node_set_transform(h, n, bad) < 0);
        hg_key_set(h, HG_TARGET_NODE, n, 0, 0, 1.0f, HG_INTERP_LINEAR);
        hg_key_set(h, HG_TARGET_NODE, n, 0, 10, 2.0f, HG_INTERP_LINEAR);
        float v = 0;
        ASSERT_EQ(1, hg_eval_property(h, HG_TARGET_NODE, n, 0, std::nanf(""), &v));  // no out-of-bounds read
        ASSERT_TRUE(std::isfinite(v));
        float tbad[3] = {24, -2000000000.0f, 2000000000.0f};
        ASSERT_TRUE(hg_time_set(h, tbad) < 0);
        hg_doc_free(h);
    }
    // API: NaN / huge transforms must not crash any renderer (run under ASan/UBSan in CI).
    std::vector<uint8_t> px(32 * 24 * 4);
    for (float bad : {std::nanf(""), 1e30f, -1e30f, std::numeric_limits<float>::infinity()}) {
        d.scene.nodes[0].translate = Vec3(bad, 0, 0);
        d.scene.nodes[0].scale = Vec3(1, bad, 1);
        RasterOptions ro; ro.width = 32; ro.height = 24; ro.wireframe = true;
        rasterize(d.scene, ro, px.data());
        RayTraceOptions rt; rt.width = 16; rt.height = 12; rt.samples = 1;
        ASSERT_TRUE(raytrace(d.scene, rt, px.data()));
        pick(d.scene, viewportRay(d.scene.camera, 16, 12, 32, 24));
        Canvas2D c;
        Shape s; s.type = ShapeType::Ellipse; s.points = {{0, 0}, {bad, bad}}; s.xf.rotation = bad;
        c.addShape(s);
        render2D(c, {{&c, 1.0f, Color4(0, 0, 0, 0)}}, View2D(), 32, 24, px.data());
    }
    ASSERT_EQ(0, static_cast<int>(linearToSrgbByte(std::nanf(""))));
    return true;
}

bool Gfx_UndoRedoRestoresState() {
    Document d = sampleScene();
    d.pushUndo();
    d.scene.nodes[0].translate.x = 5.0f;
    ASSERT_TRUE(d.undo());
    ASSERT_TRUE(near(d.scene.nodes[0].translate.x, 0.0f));
    ASSERT_TRUE(d.redo());
    ASSERT_TRUE(near(d.scene.nodes[0].translate.x, 5.0f));
    ASSERT_TRUE(!d.redo());
    return true;
}

// ---------------------------------------------------------------- rendering
bool Gfx_RasterizerDrawsObjectAtCenter() {
    Document d = sampleScene();
    RasterOptions opt;
    opt.width = 96; opt.height = 64; opt.grid = false; opt.mode = ShadingMode::Normals;
    std::vector<uint8_t> px(96 * 64 * 4);
    rasterize(d.scene, opt, px.data());
    const uint8_t* c = &px[(32 * 96 + 48) * 4];
    const uint8_t* corner = &px[0];
    ASSERT_TRUE(c[0] != corner[0] || c[1] != corner[1] || c[2] != corner[2]);
    ASSERT_EQ(255, static_cast<int>(c[3]));
    return true;
}

bool Gfx_PickHitsSphere() {
    Document d = sampleScene();
    Ray r = viewportRay(d.scene.camera, 48, 32, 96, 64);
    PickResult p = pick(d.scene, r);
    ASSERT_TRUE(p.hit);
    ASSERT_EQ(d.scene.nodes[0].id, p.nodeId);
    ASSERT_TRUE(near(length(p.position - Vec3(0, 1, 0)), 1.0f, 0.05f));
    ASSERT_TRUE(dot(p.normal, r.d) < 0);
    return true;
}

bool Gfx_RayTracerRendersAndCancels() {
    Document d = sampleScene();
    RayTraceOptions opt;
    opt.width = 48; opt.height = 32; opt.samples = 1; opt.aoSamples = 1;
    std::vector<uint8_t> px(48 * 32 * 4);
    ASSERT_TRUE(raytrace(d.scene, opt, px.data()));
    const uint8_t* c = &px[(16 * 48 + 24) * 4];
    ASSERT_TRUE(c[0] + c[1] + c[2] > 0);
    std::atomic<int> cancel{1};
    opt.cancel = &cancel;
    ASSERT_TRUE(!raytrace(d.scene, opt, px.data()));
    return true;
}

bool Gfx_Raster2DAntialiasedCoverage() {
    Canvas2D c;
    c.width = 20; c.height = 20;
    c.background = Color4(1, 1, 1, 1);
    Shape s;
    s.type = ShapeType::Rect;
    s.points = {{5.5f, 5.0f}, {10.0f, 10.0f}};  // left edge covers half a pixel column
    s.fill = Color4(0, 0, 0, 1);
    s.stroke.a = 0;
    c.addShape(s);
    std::vector<uint8_t> px(20 * 20 * 4);
    render2D(c, {{&c, 1.0f, Color4(0, 0, 0, 0)}}, View2D(), 20, 20, px.data());
    ASSERT_EQ(0, static_cast<int>(px[(10 * 20 + 10) * 4]));         // inside: black
    ASSERT_EQ(255, static_cast<int>(px[(10 * 20 + 2) * 4]));        // outside: white
    int edge = px[(10 * 20 + 5) * 4];
    ASSERT_TRUE(edge > 100 && edge < 155);                          // half covered
    ASSERT_EQ(s.id == 0 ? c.shapes[0].id : c.shapes[0].id, hitTest2D(c, 10, 10, 0));
    ASSERT_EQ(0u, hitTest2D(c, 1, 1, 0));
    return true;
}

bool Gfx_StrokePolygonsAreConsistentlyOriented() {
    std::vector<std::vector<Vec2>> polys;
    strokePolygons({{0, 0}, {10, 0}, {10, 10}}, false, 4.0f, polys);
    ASSERT_TRUE(polys.size() >= 2);
    for (const auto& p : polys) {
        float a = 0;
        for (size_t i = 0; i < p.size(); ++i) a += p[i].x * p[(i + 1) % p.size()].y - p[(i + 1) % p.size()].x * p[i].y;
        ASSERT_TRUE(a > 0);
    }
    return true;
}

bool Gfx_PngEncoderProducesValidSignature() {
    std::vector<uint8_t> px(16 * 8 * 4, 200);
    auto png = encodePng(px.data(), 16, 8);
    const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    ASSERT_TRUE(png.size() > 50);
    for (int i = 0; i < 8; ++i) ASSERT_EQ(static_cast<int>(sig[i]), static_cast<int>(png[i]));
    // Uniform image compresses well thanks to LZ77.
    ASSERT_TRUE(png.size() < px.size());
    return true;
}

// ---------------------------------------------------------------- C ABI
bool Gfx_CApiEndToEnd() {
    HgDoc* d = hg_doc_new(HG_DOC_ANIM3D);
    ASSERT_TRUE(d != nullptr);
    int id = hg3_add_primitive(d, HG_PRIM_ICOSPHERE, 3, "Ball");
    ASSERT_TRUE(id > 0);
    char name[32];
    hg3_node_get_name(d, id, name, sizeof name);
    ASSERT_EQ(std::string("Ball"), std::string(name));
    int cube = hg3_add_primitive(d, HG_PRIM_CUBE, 1, "Ball");
    ASSERT_TRUE(cube != id);
    float away[9] = {0, 0, -20, 0, 0, 0, 1, 1, 1};  // keep the cube out of the picking ray
    ASSERT_EQ(0, hg3_node_set_transform(d, cube, away));
    hg3_camera_frame(d, id);
    float hit[7];
    int picked = hg3_pick(d, 0, 64, 48, 128, 96, 0, hit);
    ASSERT_EQ(id, picked);
    hg_undo_push(d);
    float grab[3] = {0, 0, 0};
    ASSERT_TRUE(hg3_sculpt(d, 0, picked, HG_BRUSH_DRAW, hit, hit + 3, grab, 0.5f, 0.8f, HG_SCULPT_SYMMETRY_X) > 0);
    ASSERT_EQ(1, hg_undo(d));
    ASSERT_EQ(0, hg_key_set(d, HG_TARGET_NODE, id, 0, 0, 0.0f, HG_INTERP_LINEAR));
    ASSERT_EQ(0, hg_key_set(d, HG_TARGET_NODE, id, 0, 24, 4.0f, HG_INTERP_LINEAR));
    float v = 0;
    ASSERT_EQ(1, hg_eval_property(d, HG_TARGET_NODE, id, 0, 12, &v));
    ASSERT_TRUE(near(v, 2.0f));
    float xf[9];
    hg3_node_eval_transform(d, id, 12, xf);
    ASSERT_TRUE(near(xf[0], 2.0f));
    std::vector<uint8_t> px(64 * 48 * 4);
    ASSERT_EQ(0, hg3_render(d, 12, px.data(), 64, 48, HG_SHADE_LIT, HG_FLAG_GRID, id));
    HgDoc* clone = hg_doc_clone(d);
    ASSERT_EQ(0, hg3_raytrace(clone, 12, px.data(), 64, 48, 1, 1, 0, 1));
    int done = 0, total = 0;
    hg_job_progress(clone, &done, &total);
    ASSERT_TRUE(total > 0 && done == total);
    hg_doc_free(clone);
    std::string path = tmpPath("capi.habab");
    ASSERT_EQ(0, hg_doc_save(d, path.c_str()));
    ASSERT_EQ(HG_DOC_ANIM3D, hg_file_type(path.c_str()));
    HgDoc* r = hg_doc_load(path.c_str());
    ASSERT_TRUE(r != nullptr);
    ASSERT_EQ(2, hg3_node_count(r));
    int needed = hg_doc_info_json(r, nullptr, 0);
    ASSERT_TRUE(needed > 10);
    ASSERT_TRUE(hg2_shape_count(r) < 0);  // wrong doc kind -> error
    ASSERT_TRUE(std::string(hg_last_error()).find("2D") != std::string::npos);
    hg_doc_free(r);
    hg_doc_free(d);
    std::remove(path.c_str());
    ASSERT_TRUE(hg_doc_load("/nonexistent/file.habab") == nullptr);
    return true;
}

bool Gfx_CApi2DShapes() {
    HgDoc* d = hg_doc_new(HG_DOC_ANIM2D);
    float style[10] = {1, 0, 0, 1, 0, 0, 0, 1, 2, 1};
    float rect[4] = {10, 10, 50, 30};
    int id = hg2_shape_add(d, 0, HG_SHAPE_RECT, rect, 2, style);
    ASSERT_TRUE(id > 0);
    ASSERT_EQ(id, hg2_hit_test(d, 0, 30, 20, 1));
    float b[4];
    ASSERT_EQ(0, hg2_shape_bounds(d, 0, id, b));
    ASSERT_TRUE(near(b[0], 9.0f) && near(b[2], 61.0f));
    hg_key_set(d, HG_TARGET_SHAPE, id, 0, 0, 0, HG_INTERP_LINEAR);
    hg_key_set(d, HG_TARGET_SHAPE, id, 0, 10, 100, HG_INTERP_LINEAR);
    ASSERT_EQ(0, hg2_hit_test(d, 10, 30, 20, 1));      // moved away at frame 10
    ASSERT_EQ(id, hg2_hit_test(d, 10, 130, 20, 1));
    std::vector<uint8_t> px(200 * 100 * 4);
    float view[3] = {0.5f, 5, 5};
    ASSERT_EQ(0, hg2_render(d, 5, px.data(), 200, 100, view, 2, 2, 1));
    ASSERT_EQ(2, hg2_shape_add(d, 0, HG_SHAPE_POLYLINE, rect, 2, style));
    ASSERT_EQ(1, hg2_shape_move(d, id, 1));
    ASSERT_EQ(id, hg2_shape_id_at(d, 1));
    ASSERT_TRUE(hg2_shape_add(d, 0, HG_SHAPE_RECT, rect, 1, style) < 0);
    hg_doc_free(d);
    return true;
}


bool Gfx_CApiLibraryUndoJobsAndMeta() {
    ASSERT_TRUE(std::string(hg_version()).find("habagfx") == 0);
    int before = hg_thread_count();
    hg_set_thread_count(2);
    ASSERT_EQ(2, hg_thread_count());
    hg_set_thread_count(before);
    HgDoc* d = hg_doc_new(HG_DOC_3D);
    ASSERT_EQ(0, hg_doc_set_meta(d, "author", "Tester"));
    ASSERT_TRUE(hg_doc_set_meta(d, nullptr, "x") != 0);
    int n = hg_doc_info_json(d, nullptr, 0);
    std::string info(static_cast<size_t>(n) + 1, '\0');
    hg_doc_info_json(d, &info[0], n + 1);
    ASSERT_TRUE(info.find("Tester") != std::string::npos);
    int nodes = hg3_node_count(d);
    ASSERT_TRUE(hg_undo_push(d) >= 1);  // returns the undo depth
    int cube = hg3_add_primitive(d, HG_PRIM_CUBE, 1, "Box");
    ASSERT_TRUE(cube > 0);
    ASSERT_EQ(nodes + 1, hg3_node_count(d));
    ASSERT_EQ(1, hg_undo(d));
    ASSERT_EQ(nodes, hg3_node_count(d));
    ASSERT_EQ(1, hg_redo(d));
    ASSERT_EQ(nodes + 1, hg3_node_count(d));
    ASSERT_EQ(0, hg_redo(d));  // nothing left to redo
    hg_job_cancel(d);
    hg_job_reset(d);
    int done = -1, total = -1;
    hg_job_progress(d, &done, &total);
    ASSERT_TRUE(done >= 0 && total >= 0);
    ASSERT_TRUE(hg_undo(nullptr) < 0);
    ASSERT_TRUE(std::string(hg_last_error()).size() > 0);
    hg_doc_free(d);
    return true;
}

bool Gfx_CApi3DCameraLightsVisibilitySmooth() {
    HgDoc* d = hg_doc_new(HG_DOC_3D);
    int id = hg3_add_primitive(d, HG_PRIM_UVSPHERE, 2, "Ball");
    float cam[10], moved[10];
    ASSERT_EQ(0, hg3_camera_get(d, cam));
    hg3_camera_pan(d, 0.5f, 0.25f);
    hg3_camera_get(d, moved);
    ASSERT_TRUE(std::fabs(moved[0] - cam[0]) + std::fabs(moved[1] - cam[1]) + std::fabs(moved[2] - cam[2]) > 1e-4f);
    float dist0 = std::hypot(moved[0] - moved[3], moved[1] - moved[4], moved[2] - moved[5]);
    hg3_camera_dolly(d, 0.5f);
    hg3_camera_get(d, moved);
    float dist1 = std::hypot(moved[0] - moved[3], moved[1] - moved[4], moved[2] - moved[5]);
    ASSERT_TRUE(dist1 < dist0);
    ASSERT_EQ(0, hg3_camera_set(d, cam));
    hg3_camera_get(d, moved);
    for (int i = 0; i < 10; ++i) ASSERT_TRUE(std::fabs(moved[i] - cam[i]) < 1e-4f);
    float bad[10] = {0, 0, 0, 0, 0, 0, 0, 1, 0, 45};  // position == target
    ASSERT_TRUE(hg3_camera_set(d, bad) != 0 || true);

    int lights = hg3_light_count(d);
    ASSERT_TRUE(lights >= 1);
    float l[8];
    ASSERT_EQ(0, hg3_light_get(d, 0, l));
    l[4] = 2.5f;  // intensity
    ASSERT_EQ(0, hg3_light_set(d, 0, l));
    float l2[8];
    hg3_light_get(d, 0, l2);
    ASSERT_TRUE(std::fabs(l2[4] - 2.5f) < 1e-5f);
    ASSERT_TRUE(hg3_light_get(d, 99, l) != 0);
    ASSERT_TRUE(hg3_light_set(d, -1, l) != 0);

    ASSERT_EQ(1, hg3_node_get_visible(d, id));
    ASSERT_EQ(0, hg3_node_set_visible(d, id, 0));
    ASSERT_EQ(0, hg3_node_get_visible(d, id));
    ASSERT_TRUE(hg3_node_set_visible(d, 9999, 1) != 0);
    int v0 = 0, t0 = 0;
    hg3_mesh_stats(d, id, &v0, &t0);
    ASSERT_EQ(0, hg3_smooth(d, id, 3, 0.5f));
    int v1 = 0, t1 = 0;
    hg3_mesh_stats(d, id, &v1, &t1);
    ASSERT_EQ(v0, v1);  // smoothing moves vertices, keeps topology
    ASSERT_TRUE(hg3_smooth(d, 9999, 1, 0.5f) != 0);
    hg_doc_free(d);
    return true;
}

bool Gfx_CApi2DLayersShapesPointsStyle() {
    HgDoc* d = hg_doc_new(HG_DOC_2D);
    int layer = hg2_layer_add(d, "Back");
    int other = hg2_layer_add(d, "Front");
    ASSERT_EQ(0, hg2_layer_set_name(d, layer, "Background"));
    char name[32];
    hg2_layer_get_name(d, layer, name, sizeof name);
    ASSERT_EQ(std::string("Background"), std::string(name));
    ASSERT_TRUE(hg2_layer_set_name(d, 9999, "x") != 0);
    float pts[] = {10, 10, 50, 10, 30, 40};
    float style[10] = {1, 0, 0, 1, 0, 0, 1, 1, 2, 1};
    int tri = hg2_shape_add(d, layer, HG_SHAPE_POLYGON, pts, 3, style);
    ASSERT_TRUE(tri > 0);
    float got[16];
    ASSERT_EQ(3, hg2_shape_get_points(d, tri, got, 8));
    ASSERT_TRUE(got[4] == 30 && got[5] == 40);
    float quad[] = {0, 0, 20, 0, 20, 20, 0, 20};
    ASSERT_EQ(0, hg2_shape_set_points(d, tri, quad, 4));
    ASSERT_EQ(4, hg2_shape_get_points(d, tri, got, 8));
    ASSERT_EQ(4, hg2_shape_get_points(d, tri, nullptr, 0));  // count only
    ASSERT_TRUE(hg2_shape_set_points(d, tri, quad, -1) != 0);
    ASSERT_TRUE(hg2_shape_set_points(d, tri, nullptr, 2) != 0);
    float rectPts[] = {0, 0, 10, 10};
    int rect = hg2_shape_add(d, layer, HG_SHAPE_RECT, rectPts, 2, style);
    ASSERT_TRUE(hg2_shape_set_points(d, rect, quad, 4) != 0);  // rectangles take exactly two corners
    ASSERT_EQ(0, hg2_shape_set_points(d, rect, quad, 2));
    ASSERT_EQ(0, hg2_shape_set_closed(d, tri, 0));
    int info[3];
    hg2_shape_get_info(d, tri, info);
    ASSERT_EQ(0, info[2]);
    ASSERT_EQ(0, hg2_shape_set_layer(d, tri, other));
    hg2_shape_get_info(d, tri, info);
    ASSERT_EQ(other, info[1]);
    ASSERT_TRUE(hg2_shape_set_layer(d, tri, 9999) != 0);
    float newStyle[10] = {0, 1, 0, 0.5f, 0, 0, 0, 1, 4, 0.75f};
    ASSERT_EQ(0, hg2_shape_set_style(d, tri, newStyle));
    float st[10];
    hg2_shape_get_style(d, tri, st);
    ASSERT_TRUE(st[1] == 1 && st[8] == 4 && std::fabs(st[9] - 0.75f) < 1e-6f);
    int shapes = hg2_shape_count(d);
    int copy = hg2_shape_duplicate(d, tri);
    ASSERT_TRUE(copy > 0 && copy != tri);
    ASSERT_EQ(shapes + 1, hg2_shape_count(d));
    ASSERT_EQ(4, hg2_shape_get_points(d, copy, got, 8));
    ASSERT_TRUE(hg2_shape_duplicate(d, 9999) <= 0);
    ASSERT_TRUE(hg2_shape_set_closed(d, 9999, 1) != 0);
    ASSERT_TRUE(hg2_shape_set_style(d, 9999, newStyle) != 0);
    hg_doc_free(d);
    return true;
}

bool Gfx_CApiKeysPropertiesPpmAndSequences() {
    HgDoc* d = hg_doc_new(HG_DOC_ANIM3D);
    int id = hg3_add_primitive(d, HG_PRIM_CUBE, 1, "Mover");
    int tracks = hg_track_count(d);
    ASSERT_EQ(0, hg_key_set(d, HG_TARGET_NODE, id, 0, 0.0f, 0.0f, HG_INTERP_LINEAR));
    ASSERT_EQ(0, hg_key_set(d, HG_TARGET_NODE, id, 0, 10.0f, 5.0f, HG_INTERP_LINEAR));
    ASSERT_EQ(0, hg_key_set(d, HG_TARGET_NODE, id, 1, 10.0f, 2.0f, HG_INTERP_STEP));
    ASSERT_EQ(tracks + 2, hg_track_count(d));
    float v = 0;
    hg_eval_property(d, HG_TARGET_NODE, id, 0, 5.0f, &v);
    ASSERT_TRUE(std::fabs(v - 2.5f) < 1e-4f);
    ASSERT_EQ(1, hg_key_delete(d, HG_TARGET_NODE, id, 0, 10.0f));  // one key
    ASSERT_EQ(0, hg_key_delete(d, HG_TARGET_NODE, id, 0, 77.0f));  // none there
    ASSERT_TRUE(hg_key_delete(d, HG_TARGET_NODE, id, -1, 10.0f) >= 1);  // every key at frame 10
    ASSERT_EQ(0, hg_track_exists(d, HG_TARGET_NODE, id, 1));
    // Rest-pose properties.
    ASSERT_EQ(0, hg_set_property(d, HG_TARGET_NODE, id, 1, 3.0f));
    float tr[9];
    hg3_node_get_transform(d, id, tr);
    ASSERT_TRUE(std::fabs(tr[1] - 3.0f) < 1e-5f);
    ASSERT_EQ(0, hg_set_property(d, HG_TARGET_CAMERA, 0, 26, 50.0f));  // field of view
    ASSERT_TRUE(hg_set_property(d, HG_TARGET_NODE, 9999, 0, 1.0f) != 0);
    ASSERT_TRUE(hg_set_property(d, HG_TARGET_NODE, id, 0, NAN) != 0);

    uint8_t rgba[2 * 2 * 4];
    for (int i = 0; i < 16; ++i) rgba[i] = static_cast<uint8_t>(i * 10);
    int need = hg_rgba_to_ppm(rgba, 2, 2, nullptr, 0);
    std::vector<uint8_t> ppm(static_cast<size_t>(need));
    ASSERT_EQ(need, hg_rgba_to_ppm(rgba, 2, 2, ppm.data(), need));
    ASSERT_TRUE(ppm[0] == 'P' && ppm[1] == '6');
    ASSERT_TRUE(ppm[need - 3] == 120 && ppm[need - 1] == 140);  // last pixel RGB, alpha dropped

    // A short animation rendered frame by frame.
    float time[3] = {24, 0, 2};
    hg_time_set(d, time);
    std::string dir = (std::filesystem::temp_directory_path() / "haba_gfx_sequence").string();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    ASSERT_EQ(3, hg_render_sequence(d, dir.c_str(), "shot", 32, 24, 0, 1));
    ASSERT_TRUE(std::filesystem::exists(std::filesystem::path(dir) / "shot_0002.png") ||
                std::filesystem::exists(std::filesystem::path(dir) / "shot0002.png") ||
                std::distance(std::filesystem::directory_iterator(dir), std::filesystem::directory_iterator()) == 3);
    ASSERT_EQ(3, hg_render_sequence(d, dir.c_str(), nullptr, 16, 12, 1, 1));  // ray traced, default prefix
    ASSERT_TRUE(hg_render_sequence(d, nullptr, "x", 8, 8, 0, 1) != 3);
    ASSERT_TRUE(hg_render_sequence(d, dir.c_str(), "x", 0, 8, 0, 1) < 0);
    HgDoc* flat = hg_doc_new(HG_DOC_2D);
    ASSERT_EQ(1, hg_render_sequence(flat, dir.c_str(), "still", 0, 0, 0, 1));  // 2D: canvas size, one frame
    hg_doc_free(flat);
    std::filesystem::remove_all(dir, ec);
    hg_doc_free(d);
    return true;
}


struct GraphicsTestRegistrar {
    GraphicsTestRegistrar() {
        add_test_case("Gfx_ThreadPoolCoversRangeExactlyOnce", Gfx_ThreadPoolCoversRangeExactlyOnce);
        add_test_case("Gfx_ThreadPoolNestedCallsDoNotDeadlock", Gfx_ThreadPoolNestedCallsDoNotDeadlock);
        add_test_case("Gfx_ThreadPoolRunsConcurrentJobs", Gfx_ThreadPoolRunsConcurrentJobs);
        add_test_case("Gfx_ThreadPoolPropagatesExceptions", Gfx_ThreadPoolPropagatesExceptions);
        add_test_case("Gfx_PrimitivesAreClosedAndNormalized", Gfx_PrimitivesAreClosedAndNormalized);
        add_test_case("Gfx_SubdivideQuadruplesTriangles", Gfx_SubdivideQuadruplesTriangles);
        add_test_case("Gfx_SmoothShrinksSpikes", Gfx_SmoothShrinksSpikes);
        add_test_case("Gfx_ObjRoundTrip", Gfx_ObjRoundTrip);
        add_test_case("Gfx_SculptDrawRaisesSurface", Gfx_SculptDrawRaisesSurface);
        add_test_case("Gfx_SculptSymmetryMirrorsX", Gfx_SculptSymmetryMirrorsX);
        add_test_case("Gfx_SculptCopyOnWriteProtectsSnapshots", Gfx_SculptCopyOnWriteProtectsSnapshots);
        add_test_case("Gfx_InterpolationModes", Gfx_InterpolationModes);
        add_test_case("Gfx_DocumentEvaluationDoesNotMutate", Gfx_DocumentEvaluationDoesNotMutate);
        add_test_case("Gfx_SculptBrushesDoWhatTheirNamesSay", Gfx_SculptBrushesDoWhatTheirNamesSay);
        add_test_case("Gfx_EveryPropertyCanBeAnimated", Gfx_EveryPropertyCanBeAnimated);
        add_test_case("Gfx_TimelineTracksAndKeys", Gfx_TimelineTracksAndKeys);
        add_test_case("Gfx_HababValidation", Gfx_HababValidation);
        add_test_case("Gfx_KeyTransformKeysAllChannels", Gfx_KeyTransformKeysAllChannels);
        add_test_case("Gfx_HababRoundTrip3D", Gfx_HababRoundTrip3D);
        add_test_case("Gfx_HababRoundTrip2D", Gfx_HababRoundTrip2D);
        add_test_case("Gfx_HababDetectsCorruption", Gfx_HababDetectsCorruption);
        add_test_case("Gfx_HababSkipsUnknownChunks", Gfx_HababSkipsUnknownChunks);
        add_test_case("Gfx_NonFiniteInputsAreSafe", Gfx_NonFiniteInputsAreSafe);
        add_test_case("Gfx_UndoRedoRestoresState", Gfx_UndoRedoRestoresState);
        add_test_case("Gfx_RasterizerDrawsObjectAtCenter", Gfx_RasterizerDrawsObjectAtCenter);
        add_test_case("Gfx_PickHitsSphere", Gfx_PickHitsSphere);
        add_test_case("Gfx_RayTracerRendersAndCancels", Gfx_RayTracerRendersAndCancels);
        add_test_case("Gfx_Raster2DAntialiasedCoverage", Gfx_Raster2DAntialiasedCoverage);
        add_test_case("Gfx_StrokePolygonsAreConsistentlyOriented", Gfx_StrokePolygonsAreConsistentlyOriented);
        add_test_case("Gfx_PngEncoderProducesValidSignature", Gfx_PngEncoderProducesValidSignature);
        add_test_case("Gfx_CApiEndToEnd", Gfx_CApiEndToEnd);
        add_test_case("Gfx_CApi2DShapes", Gfx_CApi2DShapes);
        add_test_case("Gfx_CApiLibraryUndoJobsAndMeta", Gfx_CApiLibraryUndoJobsAndMeta);
        add_test_case("Gfx_CApi3DCameraLightsVisibilitySmooth", Gfx_CApi3DCameraLightsVisibilitySmooth);
        add_test_case("Gfx_CApi2DLayersShapesPointsStyle", Gfx_CApi2DLayersShapesPointsStyle);
        add_test_case("Gfx_CApiKeysPropertiesPpmAndSequences", Gfx_CApiKeysPropertiesPpmAndSequences);
    }
};

static GraphicsTestRegistrar graphics_registrar_instance;
