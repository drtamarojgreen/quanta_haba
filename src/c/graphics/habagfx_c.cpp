// habagfx_c.cpp - C ABI implementation (see habagfx_c.h).
#include "habagfx_c.h"
#include "PathUtf8.h"
#include "Document.h"
#include "HababIO.h"
#include "ImageIO.h"
#include "RayTracer.h"
#include "Render2D.h"
#include "Render3D.h"
#include "Sculpt.h"
#include "ThreadPool.h"
#include <atomic>
#include <cmath>
#include <new>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

struct HgDoc {
    hg::Document doc;
    std::atomic<int> cancel{0};
    std::atomic<int> progress{0};
    std::atomic<int> total{0};
};

using namespace hg;

namespace {

thread_local std::string t_error;

int fail(const std::string& msg, int code = -1) {
    t_error = msg;
    return code;
}

int copyString(const std::string& s, char* buf, int len) {
    if (buf && len > 0) {
        size_t n = std::min(s.size(), static_cast<size_t>(len - 1));
        std::memcpy(buf, s.data(), n);
        buf[n] = '\0';
    }
    return static_cast<int>(s.size());
}

#define REQUIRE_DOC(d) do { if (!(d)) return fail("null document"); } while (0)
#define REQUIRE_3D(d) do { REQUIRE_DOC(d); if (!is3D((d)->doc.type)) return fail("not a 3D document"); } while (0)
#define REQUIRE_2D(d) do { REQUIRE_DOC(d); if (is3D((d)->doc.type)) return fail("not a 2D document"); } while (0)

Node* nodeOr(HgDoc* d, int id) { return id > 0 ? d->doc.scene.findNode(static_cast<uint32_t>(id)) : nullptr; }
Shape* shapeOr(HgDoc* d, int id) { return id > 0 ? d->doc.canvas.findShape(static_cast<uint32_t>(id)) : nullptr; }

const char* typeName(DocType t) {
    switch (t) {
        case DocType::Image2D: return "2D";
        case DocType::Scene3D: return "3D";
        case DocType::Anim2D: return "2D Animation";
        case DocType::Anim3D: return "3D Animation";
    }
    return "unknown";
}

std::string jsonEscape(const std::string& s) {
    std::string o;
    for (char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char b[8];
                    std::snprintf(b, sizeof b, "\\u%04x", c);
                    o += b;
                } else {
                    o += c;
                }
        }
    }
    return o;
}

Canvas2D evalCanvas(HgDoc* d, float frame) { return d->doc.evaluateCanvas(frame); }

// All inputs that end up in the document must be finite: NaN/inf would make the
// document unsavable (the .habab reader rejects them) and break rendering.
bool finiteAll(const float* v, int n) {
    for (int i = 0; i < n; ++i)
        if (!std::isfinite(v[i])) return false;
    return true;
}
#define REQUIRE_FINITE(ptr, n) do { if (!finiteAll((ptr), (n))) return fail("non-finite value (NaN or infinity)"); } while (0)

// No C++ exception may cross the C ABI (it would terminate the Python host).
template <class F>
int guarded(F&& f) {
    try {
        return f();
    } catch (const std::bad_alloc&) {
        return fail("out of memory");
    } catch (const std::exception& e) {
        return fail(std::string("internal error: ") + e.what());
    } catch (...) {
        return fail("internal error");
    }
}

} // namespace

extern "C" {

const char* hg_version(void) { return "habagfx 1.0.0 (habab 1.0)"; }
int hg_thread_count(void) { return static_cast<int>(ThreadPool::instance().concurrency()); }
void hg_set_thread_count(int threads) {
    ThreadPool::instance().resize(threads > 1 ? static_cast<unsigned>(threads - 1) : 0u);
}
const char* hg_last_error(void) { return t_error.c_str(); }

// ------------------------------------------------------------------ documents
HgDoc* hg_doc_new(int type) {
    if (!isValidDocType(type)) { fail("invalid document type " + std::to_string(type)); return nullptr; }
    try {
        HgDoc* d = new HgDoc();
        d->doc = Document(static_cast<DocType>(type));
        return d;
    } catch (...) {
        fail("out of memory");
        return nullptr;
    }
}

HgDoc* hg_doc_load(const char* path) {
    if (!path) { fail("null path"); return nullptr; }
    HgDoc* d = nullptr;
    try {
        d = new HgDoc();
        std::string err;
        if (!HababIO::load(path, d->doc, err)) {
            delete d;
            fail(err);
            return nullptr;
        }
        return d;
    } catch (...) {
        delete d;
        fail("out of memory while loading");
        return nullptr;
    }
}

HgDoc* hg_doc_clone(HgDoc* src) {
    if (!src) { fail("null document"); return nullptr; }
    HgDoc* d = nullptr;
    try {
        d = new HgDoc();
        d->doc.type = src->doc.type;
        d->doc.meta = src->doc.meta;
        d->doc.scene = src->doc.scene;  // meshes shared, copy-on-write on edit
        d->doc.canvas = src->doc.canvas;
        d->doc.timeline = src->doc.timeline;
        return d;
    } catch (...) {
        delete d;
        fail("out of memory");
        return nullptr;
    }
}

void hg_doc_free(HgDoc* doc) { delete doc; }

int hg_doc_save(HgDoc* d, const char* path) {
    return guarded([&]() -> int {
    REQUIRE_DOC(d);
    if (!path) return fail("null path");
    std::string err;
    return HababIO::save(d->doc, path, err) ? 0 : fail(err);
    });
}

int hg_doc_type(HgDoc* d) {
    REQUIRE_DOC(d);
    return static_cast<int>(d->doc.type);
}

int hg_file_type(const char* path) {
    if (!path) return fail("null path");
    HababHeaderInfo info;
    std::string err;
    if (!HababIO::readHeader(path, info, err)) return fail(err);
    return info.docType;
}

int hg_doc_info_json(HgDoc* d, char* buf, int len) {
    return guarded([&]() -> int {
    REQUIRE_DOC(d);
    const Document& doc = d->doc;
    std::ostringstream o;
    size_t verts = 0, tris = 0;
    for (const auto& kv : doc.scene.meshes) { verts += kv.second->vertexCount(); tris += kv.second->triangleCount(); }
    size_t keys = 0;
    for (const auto& t : doc.timeline.tracks) keys += t.keys.size();
    o << "{\"type\":" << static_cast<int>(doc.type) << ",\"typeName\":\"" << typeName(doc.type) << "\"";
    if (is3D(doc.type))
        o << ",\"nodes\":" << doc.scene.nodes.size() << ",\"meshes\":" << doc.scene.meshes.size()
          << ",\"vertices\":" << verts << ",\"triangles\":" << tris << ",\"lights\":" << doc.scene.lights.size();
    else
        o << ",\"width\":" << doc.canvas.width << ",\"height\":" << doc.canvas.height
          << ",\"layers\":" << doc.canvas.layers.size() << ",\"shapes\":" << doc.canvas.shapes.size();
    o << ",\"fps\":" << doc.timeline.fps << ",\"startFrame\":" << doc.timeline.startFrame
      << ",\"endFrame\":" << doc.timeline.endFrame << ",\"tracks\":" << doc.timeline.tracks.size()
      << ",\"keys\":" << keys << ",\"meta\":{";
    bool first = true;
    for (const auto& kv : doc.meta) {
        if (!first) o << ',';
        first = false;
        o << '"' << jsonEscape(kv.first) << "\":\"" << jsonEscape(kv.second) << '"';
    }
    o << "}}";
    return copyString(o.str(), buf, len);
    });
}

int hg_doc_set_meta(HgDoc* d, const char* key, const char* value) {
    REQUIRE_DOC(d);
    if (!key) return fail("null key");
    if (!value) d->doc.meta.erase(key);
    else d->doc.meta[key] = value;
    return 0;
}

int hg_undo_push(HgDoc* d) {
    REQUIRE_DOC(d);
    return guarded([&]() -> int { d->doc.pushUndo(); return static_cast<int>(d->doc.undoDepth()); });
}
int hg_undo(HgDoc* d) {
    REQUIRE_DOC(d);
    return guarded([&]() -> int { return d->doc.undo() ? 1 : 0; });
}
int hg_redo(HgDoc* d) {
    REQUIRE_DOC(d);
    return guarded([&]() -> int { return d->doc.redo() ? 1 : 0; });
}

void hg_job_cancel(HgDoc* d) { if (d) d->cancel.store(1); }
void hg_job_reset(HgDoc* d) {
    if (!d) return;
    d->cancel.store(0);
    d->progress.store(0);
    d->total.store(0);
}
void hg_job_progress(HgDoc* d, int* done, int* total) {
    if (!d) return;
    if (done) *done = d->progress.load();
    if (total) *total = d->total.load();
}

// ------------------------------------------------------------------ 3D nodes
int hg3_add_primitive(HgDoc* d, int primitive, int detail, const char* name) {
    return guarded([&]() -> int {
    REQUIRE_3D(d);
    if (primitive < 0 || primitive > 6) return fail("unknown primitive");
    static const char* names[] = {"Cube", "Plane", "Sphere", "IcoSphere", "Cylinder", "Cone", "Torus"};
    auto mesh = std::make_shared<Mesh>(Mesh::makePrimitive(static_cast<Primitive>(primitive), detail));
    uint32_t mid = d->doc.scene.addMesh(mesh);
    std::string nm = (name && *name) ? name : names[primitive];
    // Unique names help the outliner.
    int suffix = 1;
    std::string candidate = nm;
    auto taken = [&](const std::string& s) {
        for (const auto& n : d->doc.scene.nodes) if (n.name == s) return true;
        return false;
    };
    while (taken(candidate)) candidate = nm + "." + std::to_string(suffix++);
    return static_cast<int>(d->doc.scene.addNode(candidate, mid));
    });
}

int hg3_node_count(HgDoc* d) { REQUIRE_3D(d); return static_cast<int>(d->doc.scene.nodes.size()); }

int hg3_node_id_at(HgDoc* d, int index) {
    REQUIRE_3D(d);
    if (index < 0 || index >= static_cast<int>(d->doc.scene.nodes.size())) return fail("index out of range");
    return static_cast<int>(d->doc.scene.nodes[index].id);
}

int hg3_node_get_name(HgDoc* d, int id, char* buf, int len) {
    REQUIRE_3D(d);
    Node* n = nodeOr(d, id);
    if (!n) return fail("no such node");
    return copyString(n->name, buf, len);
}

int hg3_node_set_name(HgDoc* d, int id, const char* name) {
    REQUIRE_3D(d);
    Node* n = nodeOr(d, id);
    if (!n || !name) return fail("no such node");
    n->name = name;
    return 0;
}

int hg3_node_get_transform(HgDoc* d, int id, float out[9]) {
    REQUIRE_3D(d);
    Node* n = nodeOr(d, id);
    if (!n || !out) return fail("no such node");
    const Vec3 v[3] = {n->translate, n->rotate, n->scale};
    for (int i = 0; i < 3; ++i) for (int k = 0; k < 3; ++k) out[i * 3 + k] = v[i][k];
    return 0;
}

int hg3_node_eval_transform(HgDoc* d, int id, float frame, float out[9]) {
    return guarded([&]() -> int {
    REQUIRE_3D(d);
    if (!nodeOr(d, id) || !out) return fail("no such node");
    static const Prop props[9] = {Prop::TX, Prop::TY, Prop::TZ, Prop::RX, Prop::RY, Prop::RZ, Prop::SX, Prop::SY, Prop::SZ};
    for (int i = 0; i < 9; ++i) {
        const Track* t = d->doc.timeline.find(TargetKind::Node, static_cast<uint32_t>(id), props[i]);
        if (t && isAnimated(d->doc.type) && !t->keys.empty()) out[i] = t->evaluate(frame);
        else d->doc.getProperty(TargetKind::Node, static_cast<uint32_t>(id), props[i], out[i]);
    }
    return 0;
    });
}

int hg3_node_set_transform(HgDoc* d, int id, const float in[9]) {
    REQUIRE_3D(d);
    if (in) REQUIRE_FINITE(in, 9);
    Node* n = nodeOr(d, id);
    if (!n || !in) return fail("no such node");
    n->translate = Vec3(in[0], in[1], in[2]);
    n->rotate = Vec3(in[3], in[4], in[5]);
    n->scale = Vec3(in[6], in[7], in[8]);
    return 0;
}

int hg3_node_get_material(HgDoc* d, int id, float out[7]) {
    REQUIRE_3D(d);
    Node* n = nodeOr(d, id);
    if (!n || !out) return fail("no such node");
    const Material& m = n->material;
    float v[7] = {m.baseColor.r, m.baseColor.g, m.baseColor.b, m.baseColor.a, m.roughness, m.metallic, m.emission};
    std::memcpy(out, v, sizeof v);
    return 0;
}

int hg3_node_set_material(HgDoc* d, int id, const float in[7]) {
    REQUIRE_3D(d);
    if (in) REQUIRE_FINITE(in, 7);
    Node* n = nodeOr(d, id);
    if (!n || !in) return fail("no such node");
    Material& m = n->material;
    m.baseColor = Color4(clampf(in[0], 0, 1), clampf(in[1], 0, 1), clampf(in[2], 0, 1), clampf(in[3], 0, 1));
    m.roughness = clampf(in[4], 0.0f, 1.0f);
    m.metallic = clampf(in[5], 0.0f, 1.0f);
    m.emission = std::max(0.0f, in[6]);
    return 0;
}

int hg3_node_get_visible(HgDoc* d, int id) {
    REQUIRE_3D(d);
    Node* n = nodeOr(d, id);
    if (!n) return fail("no such node");
    return n->visible ? 1 : 0;
}

int hg3_node_set_visible(HgDoc* d, int id, int visible) {
    REQUIRE_3D(d);
    Node* n = nodeOr(d, id);
    if (!n) return fail("no such node");
    n->visible = visible != 0;
    return 0;
}

int hg3_node_delete(HgDoc* d, int id) {
    REQUIRE_3D(d);
    if (!d->doc.scene.removeNode(static_cast<uint32_t>(id))) return fail("no such node");
    d->doc.timeline.removeTarget(TargetKind::Node, static_cast<uint32_t>(id));
    return 0;
}

int hg3_node_duplicate(HgDoc* d, int id) {
    return guarded([&]() -> int {
    REQUIRE_3D(d);
    int64_t nid = d->doc.scene.duplicateNode(static_cast<uint32_t>(id));
    if (nid < 0) return fail("no such node");
    return static_cast<int>(nid);
    });
}

int hg3_mesh_stats(HgDoc* d, int id, int* vertices, int* triangles) {
    REQUIRE_3D(d);
    Node* n = nodeOr(d, id);
    if (!n) return fail("no such node");
    const Mesh* m = d->doc.scene.meshOf(*n);
    if (vertices) *vertices = m ? static_cast<int>(m->vertexCount()) : 0;
    if (triangles) *triangles = m ? static_cast<int>(m->triangleCount()) : 0;
    return 0;
}

int hg3_subdivide(HgDoc* d, int id) {
    return guarded([&]() -> int {
    REQUIRE_3D(d);
    Node* n = nodeOr(d, id);
    if (!n) return fail("no such node");
    Mesh* m = d->doc.scene.uniqueMeshOf(*n);
    if (!m) return fail("node has no mesh");
    if (m->triangleCount() > 2000000) return fail("mesh too dense to subdivide further (>2M triangles)");
    m->subdivide();
    return static_cast<int>(m->triangleCount());
    });
}

int hg3_smooth(HgDoc* d, int id, int iterations, float factor) {
    return guarded([&]() -> int {
    REQUIRE_3D(d);
    Node* n = nodeOr(d, id);
    if (!n) return fail("no such node");
    Mesh* m = d->doc.scene.uniqueMeshOf(*n);
    if (!m) return fail("node has no mesh");
    m->smooth(std::max(1, iterations), clampf(factor, 0.0f, 1.0f));
    return 0;
    });
}

int hg3_export_obj(HgDoc* d, const char* path, int id) {
    return guarded([&]() -> int {
    REQUIRE_3D(d);
    if (!path) return fail("null path");
    std::ofstream f(u8(path));
    if (!f) return fail(std::string("cannot write ") + path);
    f << "# Exported by QuantaHaba habagfx\n";
    size_t base = 1;
    char line[160];
    int written = 0;
    for (const auto& n : d->doc.scene.nodes) {
        if (id > 0 ? n.id != static_cast<uint32_t>(id) : !n.visible) continue;
        const Mesh* m = d->doc.scene.meshOf(n);
        if (!m) continue;
        Mat4 M = n.worldMatrix();
        Mat4 N = M.inverse().transposed();
        f << "o " << n.name << '\n';
        for (const auto& p : m->positions) {
            Vec3 q = M.transformPoint(p);
            std::snprintf(line, sizeof line, "v %.6f %.6f %.6f\n", q.x, q.y, q.z);
            f << line;
        }
        for (size_t i = 0; i < m->positions.size(); ++i) {
            Vec3 q = i < m->normals.size() ? normalize(N.transformDir(m->normals[i])) : Vec3(0, 1, 0);
            std::snprintf(line, sizeof line, "vn %.6f %.6f %.6f\n", q.x, q.y, q.z);
            f << line;
        }
        for (size_t t = 0; t + 2 < m->indices.size(); t += 3) {
            size_t a = m->indices[t] + base, b = m->indices[t + 1] + base, c = m->indices[t + 2] + base;
            f << "f " << a << "//" << a << ' ' << b << "//" << b << ' ' << c << "//" << c << '\n';
        }
        base += m->positions.size();
        ++written;
    }
    if (!f) return fail("write failed");
    return written;
    });
}

int hg3_import_obj(HgDoc* d, const char* path, const char* name) {
    return guarded([&]() -> int {
    REQUIRE_3D(d);
    if (!path) return fail("null path");
    auto mesh = std::make_shared<Mesh>();
    std::string err;
    if (!Mesh::readObj(path, *mesh, err)) return fail(err);
    uint32_t mid = d->doc.scene.addMesh(mesh);
    std::string nm = (name && *name) ? name : "Imported";
    return static_cast<int>(d->doc.scene.addNode(nm, mid));
    });
}

// ------------------------------------------------------------------ camera & lights
int hg3_camera_get(HgDoc* d, float out[10]) {
    REQUIRE_3D(d);
    if (!out) return fail("null output");
    const Camera& c = d->doc.scene.camera;
    float v[10] = {c.position.x, c.position.y, c.position.z, c.target.x, c.target.y, c.target.z, c.up.x, c.up.y, c.up.z, c.fovY};
    std::memcpy(out, v, sizeof v);
    return 0;
}

int hg3_camera_set(HgDoc* d, const float in[10]) {
    REQUIRE_3D(d);
    if (in) REQUIRE_FINITE(in, 10);
    if (!in) return fail("null input");
    Camera& c = d->doc.scene.camera;
    c.position = Vec3(in[0], in[1], in[2]);
    c.target = Vec3(in[3], in[4], in[5]);
    Vec3 up(in[6], in[7], in[8]);
    c.up = length(up) > 1e-6f ? normalize(up) : Vec3(0, 1, 0);
    c.fovY = clampf(in[9], 5.0f, 150.0f);
    return 0;
}

void hg3_camera_orbit(HgDoc* d, float yaw, float pitch) { if (d && is3D(d->doc.type)) d->doc.scene.camera.orbit(yaw, pitch); }
void hg3_camera_pan(HgDoc* d, float dx, float dy) { if (d && is3D(d->doc.type)) d->doc.scene.camera.pan(dx, dy); }
void hg3_camera_dolly(HgDoc* d, float f) { if (d && is3D(d->doc.type) && f > 0) d->doc.scene.camera.dolly(f); }

void hg3_camera_frame(HgDoc* d, int id) {
    if (!d || !is3D(d->doc.type)) return;
    if (id <= 0) { d->doc.scene.frameAll(); return; }
    // Frame a single node: temporarily hide the others.
    std::vector<bool> vis;
    for (auto& n : d->doc.scene.nodes) { vis.push_back(n.visible); n.visible = n.id == static_cast<uint32_t>(id); }
    d->doc.scene.frameAll();
    for (size_t i = 0; i < vis.size(); ++i) d->doc.scene.nodes[i].visible = vis[i];
}

int hg3_light_count(HgDoc* d) { REQUIRE_3D(d); return static_cast<int>(d->doc.scene.lights.size()); }

int hg3_light_get(HgDoc* d, int index, float out[8]) {
    REQUIRE_3D(d);
    if (index < 0 || index >= static_cast<int>(d->doc.scene.lights.size()) || !out) return fail("no such light");
    const Light& l = d->doc.scene.lights[index];
    float v[8] = {static_cast<float>(l.type), l.color.x, l.color.y, l.color.z, l.intensity, l.vector.x, l.vector.y, l.vector.z};
    std::memcpy(out, v, sizeof v);
    return 0;
}

int hg3_light_set(HgDoc* d, int index, const float in[8]) {
    REQUIRE_3D(d);
    if (in) REQUIRE_FINITE(in, 8);
    if (index < 0 || index >= static_cast<int>(d->doc.scene.lights.size()) || !in) return fail("no such light");
    Light& l = d->doc.scene.lights[index];
    l.type = in[0] >= 0.5f ? LightType::Point : LightType::Directional;
    l.color = Vec3(in[1], in[2], in[3]);
    l.intensity = std::max(0.0f, in[4]);
    l.vector = Vec3(in[5], in[6], in[7]);
    return 0;
}

// ------------------------------------------------------------------ 3D render / pick / sculpt
int hg3_render(HgDoc* d, float frame, uint8_t* rgba, int w, int h, int mode, int flags, int selected) {
    return hg3_render_sel(d, frame, rgba, w, h, mode, flags, &selected, selected > 0 ? 1 : 0);
}

int hg3_render_sel(HgDoc* d, float frame, uint8_t* rgba, int w, int h, int mode, int flags, const int* selected, int count) {
    return guarded([&]() -> int {
    REQUIRE_3D(d);
    if (!rgba || w <= 0 || h <= 0) return fail("invalid render target");
    RasterOptions opt;
    opt.width = w;
    opt.height = h;
    opt.mode = static_cast<ShadingMode>(std::clamp(mode, 0, 2));
    opt.wireframe = (flags & HG_FLAG_WIREFRAME) != 0;
    opt.grid = (flags & HG_FLAG_GRID) != 0;
    if (count < 0 || (count > 0 && !selected)) return fail("invalid selection");
    opt.selectedNode = count > 0 && selected[0] > 0 ? selected[0] : -1;
    for (int i = 1; i < count; ++i)
        if (selected[i] > 0) opt.selectedNodes.push_back(static_cast<uint32_t>(selected[i]));
    if (isAnimated(d->doc.type)) {
        Scene3D s = d->doc.evaluateScene(frame);
        s.camera = d->doc.scene.camera;  // viewport navigates freely; camera tracks apply to final renders
        rasterize(s, opt, rgba);
    } else {
        rasterize(d->doc.scene, opt, rgba);
    }
    return 0;
    });
}

int hg3_raytrace(HgDoc* d, float frame, uint8_t* rgba, int w, int h, int samples, int maxDepth, int ao, int ground) {
    return guarded([&]() -> int {
    REQUIRE_3D(d);
    if (!rgba || w <= 0 || h <= 0) return fail("invalid render target");
    RayTraceOptions opt;
    opt.width = w;
    opt.height = h;
    opt.samples = std::clamp(samples, 1, 1024);
    opt.maxDepth = std::clamp(maxDepth, 0, 16);
    opt.aoSamples = std::clamp(ao, 0, 64);
    opt.groundPlane = ground != 0;
    opt.cancel = &d->cancel;
    opt.progress = &d->progress;
    int total = 0;
    opt.totalTiles = &total;
    d->progress.store(0);
    // Total is published before rendering starts so progress bars work immediately.
    int tilesX = (w + 31) / 32, tilesY = (h + 31) / 32;
    d->total.store(tilesX * tilesY);
    Scene3D s = d->doc.evaluateScene(frame);
    bool ok = raytrace(s, opt, rgba);
    return ok ? 0 : fail("render cancelled", -2);
    });
}

int hg3_pick(HgDoc* d, float frame, float x, float y, int w, int h, int onlyNode, float out[7]) {
    return guarded([&]() -> int {
    REQUIRE_3D(d);
    Scene3D s = isAnimated(d->doc.type) ? d->doc.evaluateScene(frame) : d->doc.scene;
    s.camera = d->doc.scene.camera;
    Ray r = viewportRay(s.camera, x, y, w, h);
    PickResult pr = pick(s, r, onlyNode > 0 ? onlyNode : -1);
    if (!pr.hit) return 0;
    if (out) {
        float v[7] = {pr.position.x, pr.position.y, pr.position.z, pr.normal.x, pr.normal.y, pr.normal.z, pr.t};
        std::memcpy(out, v, sizeof v);
    }
    return static_cast<int>(pr.nodeId);
    });
}

int hg3_project(HgDoc* d, float frame, const float p[3], int w, int h, float out[2]) {
    REQUIRE_3D(d);
    (void)frame;
    if (!p || !out) return fail("null argument");
    return project(d->doc.scene.camera, Vec3(p[0], p[1], p[2]), w, h, out[0], out[1]) ? 1 : 0;
}

int hg3_sculpt(HgDoc* d, float frame, int id, int brush, const float center[3], const float normal[3], const float grab[3],
               float radius, float strength, int flags) {
    return guarded([&]() -> int {
    REQUIRE_3D(d);
    Node* n = nodeOr(d, id);
    if (!n || !center || !normal) return fail("invalid sculpt arguments");
    REQUIRE_FINITE(center, 3);
    REQUIRE_FINITE(normal, 3);
    if (grab) REQUIRE_FINITE(grab, 3);
    if (!std::isfinite(radius) || !std::isfinite(strength) || !std::isfinite(frame)) return fail("non-finite sculpt parameter");
    if (brush < 0 || brush > 6) return fail("unknown brush");
    SculptDab dab;
    dab.brush = static_cast<Brush>(brush);
    dab.center = Vec3(center[0], center[1], center[2]);
    dab.normal = Vec3(normal[0], normal[1], normal[2]);
    dab.grabDelta = grab ? Vec3(grab[0], grab[1], grab[2]) : Vec3(0.0f);
    dab.radius = std::max(1e-4f, radius);
    dab.strength = strength;
    dab.invert = (flags & HG_SCULPT_INVERT) != 0;
    dab.symmetryX = (flags & HG_SCULPT_SYMMETRY_X) != 0;
    // Sculpt in the pose the user sees (animated transform), then restore the rest pose.
    Vec3 t = n->translate, r = n->rotate, s = n->scale;
    if (isAnimated(d->doc.type)) {
        float xf[9];
        hg3_node_eval_transform(d, id, frame, xf);
        n->translate = Vec3(xf[0], xf[1], xf[2]);
        n->rotate = Vec3(xf[3], xf[4], xf[5]);
        n->scale = Vec3(xf[6], xf[7], xf[8]);
    }
    size_t count = sculpt(d->doc.scene, static_cast<uint32_t>(id), dab);
    n = nodeOr(d, id);
    n->translate = t; n->rotate = r; n->scale = s;
    return static_cast<int>(count);
    });
}

// ------------------------------------------------------------------ 2D
int hg2_canvas_get(HgDoc* d, float out[6]) {
    REQUIRE_2D(d);
    if (!out) return fail("null output");
    const Canvas2D& c = d->doc.canvas;
    float v[6] = {static_cast<float>(c.width), static_cast<float>(c.height), c.background.r, c.background.g, c.background.b, c.background.a};
    std::memcpy(out, v, sizeof v);
    return 0;
}

int hg2_canvas_set(HgDoc* d, const float in[6]) {
    REQUIRE_2D(d);
    if (in) REQUIRE_FINITE(in, 6);
    if (!in || in[0] < 1 || in[1] < 1 || in[0] > 16384 || in[1] > 16384) return fail("invalid canvas size");
    Canvas2D& c = d->doc.canvas;
    c.width = static_cast<uint32_t>(in[0]);
    c.height = static_cast<uint32_t>(in[1]);
    c.background = Color4(in[2], in[3], in[4], in[5]);
    return 0;
}

int hg2_layer_add(HgDoc* d, const char* name) { REQUIRE_2D(d); return static_cast<int>(d->doc.canvas.addLayer(name ? name : "")); }
int hg2_layer_count(HgDoc* d) { REQUIRE_2D(d); return static_cast<int>(d->doc.canvas.layers.size()); }
int hg2_layer_id_at(HgDoc* d, int index) {
    return guarded([&]() -> int {
    REQUIRE_2D(d);
    if (index < 0 || index >= static_cast<int>(d->doc.canvas.layers.size())) return fail("index out of range");
    return static_cast<int>(d->doc.canvas.layers[index].id);
    });
}
int hg2_layer_get_name(HgDoc* d, int id, char* buf, int len) {
    REQUIRE_2D(d);
    Layer* l = d->doc.canvas.findLayer(static_cast<uint32_t>(id));
    if (!l) return fail("no such layer");
    return copyString(l->name, buf, len);
}
int hg2_layer_set_name(HgDoc* d, int id, const char* name) {
    REQUIRE_2D(d);
    Layer* l = d->doc.canvas.findLayer(static_cast<uint32_t>(id));
    if (!l || !name) return fail("no such layer");
    l->name = name;
    return 0;
}
int hg2_layer_get_props(HgDoc* d, int id, float out[3]) {
    REQUIRE_2D(d);
    Layer* l = d->doc.canvas.findLayer(static_cast<uint32_t>(id));
    if (!l || !out) return fail("no such layer");
    out[0] = l->visible ? 1.0f : 0.0f; out[1] = l->locked ? 1.0f : 0.0f; out[2] = l->opacity;
    return 0;
}
int hg2_layer_set_props(HgDoc* d, int id, const float in[3]) {
    REQUIRE_2D(d);
    if (in) REQUIRE_FINITE(in, 3);
    Layer* l = d->doc.canvas.findLayer(static_cast<uint32_t>(id));
    if (!l || !in) return fail("no such layer");
    l->visible = in[0] >= 0.5f; l->locked = in[1] >= 0.5f; l->opacity = clampf(in[2], 0.0f, 1.0f);
    return 0;
}
int hg2_layer_delete(HgDoc* d, int id) {
    return guarded([&]() -> int {
    REQUIRE_2D(d);
    std::vector<uint32_t> removed;
    for (const auto& s : d->doc.canvas.shapes) if (s.layerId == static_cast<uint32_t>(id)) removed.push_back(s.id);
    if (!d->doc.canvas.removeLayer(static_cast<uint32_t>(id))) return fail("cannot delete layer (missing or last layer)");
    for (uint32_t sid : removed) d->doc.timeline.removeTarget(TargetKind::Shape, sid);
    return 0;
    });
}

int hg2_shape_add(HgDoc* d, int layer, int type, const float* pts, int npts, const float style[10]) {
    return guarded([&]() -> int {
    REQUIRE_2D(d);
    if (type < 0 || type > 4) return fail("unknown shape type");
    if (npts < 0 || (npts > 0 && !pts)) return fail("invalid points");
    if (npts > 0) REQUIRE_FINITE(pts, npts * 2);
    if (style) REQUIRE_FINITE(style, 10);
    Shape s;
    s.type = static_cast<ShapeType>(type);
    s.layerId = static_cast<uint32_t>(std::max(0, layer));
    for (int i = 0; i < npts; ++i) s.points.emplace_back(pts[2 * i], pts[2 * i + 1]);
    if ((s.type == ShapeType::Rect || s.type == ShapeType::Ellipse) && s.points.size() != 2)
        return fail("rect/ellipse need 2 points: (x,y) and (w,h)");
    if (style) {
        s.fill = Color4(style[0], style[1], style[2], style[3]);
        s.stroke = Color4(style[4], style[5], style[6], style[7]);
        s.strokeWidth = std::max(0.0f, style[8]);
        s.opacity = clampf(style[9], 0.0f, 1.0f);
    }
    if (s.type == ShapeType::Line || s.type == ShapeType::Polyline) s.fill.a = 0.0f;
    return static_cast<int>(d->doc.canvas.addShape(s));
    });
}

int hg2_shape_count(HgDoc* d) { REQUIRE_2D(d); return static_cast<int>(d->doc.canvas.shapes.size()); }
int hg2_shape_id_at(HgDoc* d, int index) {
    return guarded([&]() -> int {
    REQUIRE_2D(d);
    auto order = d->doc.canvas.paintOrder();
    if (index < 0 || index >= static_cast<int>(order.size())) return fail("index out of range");
    return static_cast<int>(order[index]->id);
    });
}
int hg2_shape_get_info(HgDoc* d, int id, int out[3]) {
    REQUIRE_2D(d);
    Shape* s = shapeOr(d, id);
    if (!s || !out) return fail("no such shape");
    out[0] = static_cast<int>(s->type); out[1] = static_cast<int>(s->layerId); out[2] = s->closed ? 1 : 0;
    return 0;
}
int hg2_shape_get_style(HgDoc* d, int id, float out[10]) {
    REQUIRE_2D(d);
    Shape* s = shapeOr(d, id);
    if (!s || !out) return fail("no such shape");
    float v[10] = {s->fill.r, s->fill.g, s->fill.b, s->fill.a, s->stroke.r, s->stroke.g, s->stroke.b, s->stroke.a, s->strokeWidth, s->opacity};
    std::memcpy(out, v, sizeof v);
    return 0;
}
int hg2_shape_set_style(HgDoc* d, int id, const float in[10]) {
    REQUIRE_2D(d);
    if (in) REQUIRE_FINITE(in, 10);
    Shape* s = shapeOr(d, id);
    if (!s || !in) return fail("no such shape");
    s->fill = Color4(in[0], in[1], in[2], in[3]);
    s->stroke = Color4(in[4], in[5], in[6], in[7]);
    s->strokeWidth = std::max(0.0f, in[8]);
    s->opacity = clampf(in[9], 0.0f, 1.0f);
    return 0;
}
int hg2_shape_get_transform(HgDoc* d, int id, float out[5]) {
    REQUIRE_2D(d);
    Shape* s = shapeOr(d, id);
    if (!s || !out) return fail("no such shape");
    float v[5] = {s->xf.tx, s->xf.ty, s->xf.rotation, s->xf.sx, s->xf.sy};
    std::memcpy(out, v, sizeof v);
    return 0;
}
int hg2_shape_eval_transform(HgDoc* d, int id, float frame, float out[5]) {
    return guarded([&]() -> int {
    REQUIRE_2D(d);
    if (!shapeOr(d, id) || !out) return fail("no such shape");
    Canvas2D c = evalCanvas(d, frame);
    const Shape* s = c.findShape(static_cast<uint32_t>(id));
    float v[5] = {s->xf.tx, s->xf.ty, s->xf.rotation, s->xf.sx, s->xf.sy};
    std::memcpy(out, v, sizeof v);
    return 0;
    });
}
int hg2_shape_set_transform(HgDoc* d, int id, const float in[5]) {
    REQUIRE_2D(d);
    if (in) REQUIRE_FINITE(in, 5);
    Shape* s = shapeOr(d, id);
    if (!s || !in) return fail("no such shape");
    s->xf.tx = in[0]; s->xf.ty = in[1]; s->xf.rotation = in[2]; s->xf.sx = in[3]; s->xf.sy = in[4];
    return 0;
}
int hg2_shape_get_points(HgDoc* d, int id, float* out, int maxPoints) {
    REQUIRE_2D(d);
    Shape* s = shapeOr(d, id);
    if (!s) return fail("no such shape");
    int n = static_cast<int>(s->points.size());
    for (int i = 0; out && i < n && i < maxPoints; ++i) { out[2 * i] = s->points[i].x; out[2 * i + 1] = s->points[i].y; }
    return n;
}
int hg2_shape_set_points(HgDoc* d, int id, const float* pts, int npts) {
    return guarded([&]() -> int {
    REQUIRE_2D(d);
    Shape* s = shapeOr(d, id);
    if (!s || npts < 0 || (npts && !pts)) return fail("invalid shape or points");
    if (npts > 0) REQUIRE_FINITE(pts, npts * 2);
    if ((s->type == ShapeType::Rect || s->type == ShapeType::Ellipse) && npts != 2) return fail("rect/ellipse need 2 points");
    s->points.clear();
    for (int i = 0; i < npts; ++i) s->points.emplace_back(pts[2 * i], pts[2 * i + 1]);
    return 0;
    });
}
int hg2_shape_set_closed(HgDoc* d, int id, int closed) {
    REQUIRE_2D(d);
    Shape* s = shapeOr(d, id);
    if (!s) return fail("no such shape");
    s->closed = closed != 0;
    return 0;
}
int hg2_shape_set_layer(HgDoc* d, int id, int layer) {
    REQUIRE_2D(d);
    Shape* s = shapeOr(d, id);
    if (!s || !d->doc.canvas.findLayer(static_cast<uint32_t>(layer))) return fail("no such shape or layer");
    s->layerId = static_cast<uint32_t>(layer);
    return 0;
}
int hg2_shape_delete(HgDoc* d, int id) {
    REQUIRE_2D(d);
    if (!d->doc.canvas.removeShape(static_cast<uint32_t>(id))) return fail("no such shape");
    d->doc.timeline.removeTarget(TargetKind::Shape, static_cast<uint32_t>(id));
    return 0;
}
int hg2_shape_move(HgDoc* d, int id, int delta) {
    REQUIRE_2D(d);
    if (!shapeOr(d, id)) return fail("no such shape");
    return d->doc.canvas.moveShape(static_cast<uint32_t>(id), delta) ? 1 : 0;
}
int hg2_shape_duplicate(HgDoc* d, int id) {
    return guarded([&]() -> int {
    REQUIRE_2D(d);
    Shape* s = shapeOr(d, id);
    if (!s) return fail("no such shape");
    Shape copy = *s;
    copy.xf.tx += 12; copy.xf.ty += 12;
    return static_cast<int>(d->doc.canvas.addShape(copy));
    });
}

int hg2_hit_test(HgDoc* d, float frame, float x, float y, float tol) {
    return guarded([&]() -> int {
    REQUIRE_2D(d);
    Canvas2D c = evalCanvas(d, frame);
    return static_cast<int>(hitTest2D(c, x, y, std::max(0.0f, tol)));
    });
}

int hg2_shape_bounds(HgDoc* d, float frame, int id, float out[4]) {
    return guarded([&]() -> int {
    REQUIRE_2D(d);
    if (!out) return fail("null output");
    Canvas2D c = evalCanvas(d, frame);
    const Shape* s = c.findShape(static_cast<uint32_t>(id));
    if (!s) return fail("no such shape");
    return c.shapeBounds(*s, out) ? 0 : fail("shape has no geometry");
    });
}

int hg2_render(HgDoc* d, float frame, uint8_t* rgba, int w, int h, const float view[3], int before, int after, int step) {
    return guarded([&]() -> int {
    REQUIRE_2D(d);
    if (!rgba || w <= 0 || h <= 0) return fail("invalid render target");
    View2D v;
    if (view) { v.zoom = std::max(1e-3f, view[0]); v.panX = view[1]; v.panY = view[2]; }
    step = std::clamp(step, 1, 1000);
    if (!std::isfinite(frame)) return fail("non-finite frame");
    std::vector<Canvas2D> onion;
    std::vector<CanvasPass> passes;
    if (isAnimated(d->doc.type)) {
        before = std::clamp(before, 0, 8);
        after = std::clamp(after, 0, 8);
        onion.reserve(static_cast<size_t>(before + after));
        for (int i = before; i >= 1; --i) onion.push_back(d->doc.evaluateCanvas(frame - i * step));
        for (int i = 1; i <= after; ++i) onion.push_back(d->doc.evaluateCanvas(frame + i * step));
        for (int i = 0; i < before; ++i)
            passes.push_back({&onion[i], 0.35f * (i + 1) / (before + 1), Color4(0.85f, 0.2f, 0.2f, 0.6f)});
        for (int i = 0; i < after; ++i)
            passes.push_back({&onion[before + i], 0.35f * (after - i) / (after + 1), Color4(0.2f, 0.55f, 0.9f, 0.6f)});
    }
    Canvas2D cur = d->doc.evaluateCanvas(frame);
    passes.push_back({&cur, 1.0f, Color4(0, 0, 0, 0)});
    render2D(cur, passes, v, w, h, rgba);
    return 0;
    });
}

// ------------------------------------------------------------------ animation
int hg_time_get(HgDoc* d, float out[3]) {
    REQUIRE_DOC(d);
    if (!out) return fail("null output");
    out[0] = d->doc.timeline.fps;
    out[1] = static_cast<float>(d->doc.timeline.startFrame);
    out[2] = static_cast<float>(d->doc.timeline.endFrame);
    return 0;
}

int hg_time_set(HgDoc* d, const float in[3]) {
    REQUIRE_DOC(d);
    if (in) REQUIRE_FINITE(in, 3);
    if (!in || !(in[0] > 0 && in[0] <= 240) || !(in[2] >= in[1]) || std::fabs(in[1]) > HababIO::kMaxFrameSpan ||
        std::fabs(in[2]) > HababIO::kMaxFrameSpan || in[2] - in[1] > HababIO::kMaxFrameSpan)
        return fail("invalid timeline settings");
    d->doc.timeline.fps = in[0];
    d->doc.timeline.startFrame = static_cast<int32_t>(in[1]);
    d->doc.timeline.endFrame = static_cast<int32_t>(in[2]);
    return 0;
}

static bool targetExists(HgDoc* d, int kind, int target) {
    switch (kind) {
        case HG_TARGET_NODE: return is3D(d->doc.type) && nodeOr(d, target);
        case HG_TARGET_CAMERA: return is3D(d->doc.type);
        case HG_TARGET_SHAPE: return !is3D(d->doc.type) && shapeOr(d, target);
    }
    return false;
}

int hg_key_set(HgDoc* d, int kind, int target, int prop, float frame, float value, int interp) {
    return guarded([&]() -> int {
    REQUIRE_DOC(d);
    if (!targetExists(d, kind, target)) return fail("no such animation target");
    if (interp < 0 || interp > 3) return fail("invalid interpolation");
    if (!std::isfinite(frame) || !std::isfinite(value)) return fail("non-finite frame or value");
    uint32_t id = kind == HG_TARGET_CAMERA ? 0u : static_cast<uint32_t>(target);
    d->doc.timeline.setKey(static_cast<TargetKind>(kind), id, static_cast<Prop>(prop), frame, value, static_cast<Interp>(interp));
    return 0;
    });
}

int hg_key_delete(HgDoc* d, int kind, int target, int prop, float frame) {
    REQUIRE_DOC(d);
    uint32_t id = kind == HG_TARGET_CAMERA ? 0u : static_cast<uint32_t>(target);
    if (prop < 0) return d->doc.timeline.removeKeysAt(static_cast<TargetKind>(kind), id, frame);
    return d->doc.timeline.removeKey(static_cast<TargetKind>(kind), id, static_cast<Prop>(prop), frame) ? 1 : 0;
}

int hg_key_transform(HgDoc* d, int kind, int target, float frame, int interp) {
    return guarded([&]() -> int {
    REQUIRE_DOC(d);
    if (!targetExists(d, kind, target)) return fail("no such animation target");
    return d->doc.keyTransform(static_cast<TargetKind>(kind), static_cast<uint32_t>(std::max(0, target)), frame,
                               static_cast<Interp>(std::clamp(interp, 0, 3)));
    });
}

int hg_key_frames(HgDoc* d, int kind, int target, float* out, int maxFrames) {
    return guarded([&]() -> int {
    REQUIRE_DOC(d);
    std::vector<float> f = target < 0 ? d->doc.timeline.allKeyFrames()
                                      : d->doc.timeline.keyFrames(static_cast<TargetKind>(kind),
                                                                  kind == HG_TARGET_CAMERA ? 0u : static_cast<uint32_t>(target));
    for (int i = 0; out && i < static_cast<int>(f.size()) && i < maxFrames; ++i) out[i] = f[i];
    return static_cast<int>(f.size());
    });
}

int hg_track_exists(HgDoc* d, int kind, int target, int prop) {
    REQUIRE_DOC(d);
    uint32_t id = kind == HG_TARGET_CAMERA ? 0u : static_cast<uint32_t>(target);
    return d->doc.timeline.find(static_cast<TargetKind>(kind), id, static_cast<Prop>(prop)) ? 1 : 0;
}

int hg_track_count(HgDoc* d) { REQUIRE_DOC(d); return static_cast<int>(d->doc.timeline.tracks.size()); }

int hg_eval_property(HgDoc* d, int kind, int target, int prop, float frame, float* out) {
    return guarded([&]() -> int {
    REQUIRE_DOC(d);
    if (!out) return fail("null output");
    uint32_t id = kind == HG_TARGET_CAMERA ? 0u : static_cast<uint32_t>(target);
    const Track* t = d->doc.timeline.find(static_cast<TargetKind>(kind), id, static_cast<Prop>(prop));
    if (t && !t->keys.empty()) { *out = t->evaluate(frame); return 1; }
    if (!d->doc.getProperty(static_cast<TargetKind>(kind), id, static_cast<Prop>(prop), *out)) return fail("unknown property");
    return 0;
    });
}

int hg_set_property(HgDoc* d, int kind, int target, int prop, float value) {
    REQUIRE_DOC(d);
    if (!std::isfinite(value)) return fail("non-finite value");
    uint32_t id = kind == HG_TARGET_CAMERA ? 0u : static_cast<uint32_t>(target);
    return d->doc.setProperty(static_cast<TargetKind>(kind), id, static_cast<Prop>(prop), value) ? 0 : fail("unknown target or property");
}

// ------------------------------------------------------------------ output
int hg_write_png(const char* path, const uint8_t* rgba, int w, int h) {
    return guarded([&]() -> int {
    if (!path || !rgba) return fail("null argument");
    std::string err;
    return writePng(path, rgba, w, h, err) ? 0 : fail(err);
    });
}

int hg_rgba_to_ppm(const uint8_t* rgba, int w, int h, uint8_t* out, int outLen) {
    return guarded([&]() -> int {
    if (!rgba || w <= 0 || h <= 0) return fail("invalid image");
    char header[32];
    int hl = std::snprintf(header, sizeof header, "P6 %d %d 255\n", w, h);
    const size_t npix = static_cast<size_t>(w) * h;
    const long long need = hl + static_cast<long long>(npix) * 3;
    if (need > 0x7fffffff) return fail("image too large");
    if (!out || outLen < need) return static_cast<int>(need);
    std::memcpy(out, header, static_cast<size_t>(hl));
    uint8_t* dst = out + hl;
    parallelFor(0, npix, 65536, [&](size_t lo, size_t hi) {
        for (size_t i = lo; i < hi; ++i) {
            dst[3 * i] = rgba[4 * i];
            dst[3 * i + 1] = rgba[4 * i + 1];
            dst[3 * i + 2] = rgba[4 * i + 2];
        }
    });
    return static_cast<int>(need);
    });
}

int hg_render_sequence(HgDoc* d, const char* dir, const char* prefix, int w, int h, int ray, int samples) {
    return guarded([&]() -> int {
    REQUIRE_DOC(d);
    if (!dir) return fail("null directory");
    const Timeline& tl = d->doc.timeline;
    int64_t first = isAnimated(d->doc.type) ? tl.startFrame : 0;
    int64_t last = isAnimated(d->doc.type) ? tl.endFrame : 0;
    if (last < first || last - first > HababIO::kMaxFrameSpan) return fail("invalid frame range");
    d->cancel.store(0);
    d->progress.store(0);
    d->total.store(static_cast<int>(last - first + 1));
    const bool is2d = !is3D(d->doc.type);
    if (is2d) { w = static_cast<int>(d->doc.canvas.width); h = static_cast<int>(d->doc.canvas.height); }
    if (w <= 0 || h <= 0) return fail("invalid frame size");
    std::vector<uint8_t> buf(static_cast<size_t>(w) * h * 4);
    std::string pre = prefix ? prefix : "frame";
    int written = 0;
    for (int64_t f = first; f <= last; ++f) {
        if (d->cancel.load()) return fail("render cancelled", -2);
        float fr = static_cast<float>(f);
        if (is2d) {
            Canvas2D c = d->doc.evaluateCanvas(fr);
            View2D v;
            render2D(c, {{&c, 1.0f, Color4(0, 0, 0, 0)}}, v, w, h, buf.data());
        } else {
            Scene3D s = d->doc.evaluateScene(fr);
            if (ray) {
                RayTraceOptions opt;
                opt.width = w; opt.height = h; opt.samples = std::clamp(samples, 1, 1024);
                opt.cancel = &d->cancel;
                if (!raytrace(s, opt, buf.data())) return fail("render cancelled", -2);
            } else {
                RasterOptions opt;
                opt.width = w; opt.height = h; opt.mode = ShadingMode::Lit; opt.grid = false;
                rasterize(s, opt, buf.data());
            }
        }
        char name[64];
        std::snprintf(name, sizeof name, "_%04lld.png", static_cast<long long>(f));
        std::string path = std::string(dir) + "/" + pre + name;
        std::string err;
        if (!writePng(path, buf.data(), w, h, err)) return fail(err);
        ++written;
        d->progress.fetch_add(1);
    }
    return written;
    });
}

} // extern "C"
