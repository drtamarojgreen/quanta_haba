#include "HababIO.h"
#include "PathUtf8.h"
#include "Document.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>

namespace hg {

const uint8_t HababIO::kMagic[8] = {0x89, 'H', 'A', 'B', 'A', 'B', 0x0D, 0x0A};

uint32_t crc32(const uint8_t* data, size_t len, uint32_t crc) {
    static uint32_t table[256];
    static bool init = [] {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        return true;
    }();
    (void)init;
    crc = ~crc;
    for (size_t i = 0; i < len; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

namespace {

// ------------------------------------------------------------- byte writer
class Writer {
public:
    std::vector<uint8_t> buf;
    void u8(uint8_t v) { buf.push_back(v); }
    void u16(uint16_t v) { for (int i = 0; i < 2; ++i) buf.push_back(static_cast<uint8_t>(v >> (8 * i))); }
    void u32(uint32_t v) { for (int i = 0; i < 4; ++i) buf.push_back(static_cast<uint8_t>(v >> (8 * i))); }
    void i32(int32_t v) { u32(static_cast<uint32_t>(v)); }
    void f32(float f) {
        if (!std::isfinite(f)) finite = false;
        uint32_t v;
        std::memcpy(&v, &f, 4);
        u32(v);
    }
    bool finite = true;
    void vec3(const Vec3& v) { f32(v.x); f32(v.y); f32(v.z); }
    void color(const Color4& c) { f32(c.r); f32(c.g); f32(c.b); f32(c.a); }
    void str(const std::string& s) { u32(static_cast<uint32_t>(s.size())); buf.insert(buf.end(), s.begin(), s.end()); }
    void f32array(const float* p, size_t n) {
        size_t off = buf.size();
        if (n == 0) return;
        buf.resize(off + n * 4);
        for (size_t i = 0; i < n; ++i) {
            if (!std::isfinite(p[i])) finite = false;
            uint32_t v; std::memcpy(&v, &p[i], 4);
            for (int k = 0; k < 4; ++k) buf[off + i * 4 + k] = static_cast<uint8_t>(v >> (8 * k));
        }
    }
};

// ------------------------------------------------------------- byte reader
class Reader {
public:
    Reader(const uint8_t* d, size_t n) : d_(d), n_(n) {}
    bool ok() const { return ok_; }
    size_t remaining() const { return n_ - p_; }
    bool need(size_t k) { if (!ok_ || n_ - p_ < k) { ok_ = false; return false; } return true; }
    uint8_t u8() { if (!need(1)) return 0; return d_[p_++]; }
    uint16_t u16() { if (!need(2)) return 0; uint16_t v = d_[p_] | (d_[p_ + 1] << 8); p_ += 2; return v; }
    uint32_t u32() {
        if (!need(4)) return 0;
        uint32_t v = static_cast<uint32_t>(d_[p_]) | (static_cast<uint32_t>(d_[p_ + 1]) << 8) |
                     (static_cast<uint32_t>(d_[p_ + 2]) << 16) | (static_cast<uint32_t>(d_[p_ + 3]) << 24);
        p_ += 4;
        return v;
    }
    int32_t i32() { return static_cast<int32_t>(u32()); }
    float f32() {
        uint32_t v = u32();
        float f;
        std::memcpy(&f, &v, 4);
        if (!std::isfinite(f)) finite_ = false;
        return f;
    }
    bool finite() const { return finite_; }
    Vec3 vec3() { Vec3 v; v.x = f32(); v.y = f32(); v.z = f32(); return v; }
    Color4 color() { Color4 c; c.r = f32(); c.g = f32(); c.b = f32(); c.a = f32(); return c; }
    std::string str() {
        uint32_t n = u32();
        if (!need(n)) return {};
        std::string s(reinterpret_cast<const char*>(d_ + p_), n);
        p_ += n;
        return s;
    }
    // Count-prefixed arrays: check the declared size fits before allocating.
    bool fits(uint64_t count, uint64_t elemSize) {
        if (!ok_ || count * elemSize > remaining()) { ok_ = false; return false; }
        return true;
    }
private:
    const uint8_t* d_;
    size_t n_;
    size_t p_ = 0;
    bool ok_ = true;
    bool finite_ = true;
};

void putChunk(Writer& file, const char tag[4], const std::vector<uint8_t>& payload) {
    file.buf.insert(file.buf.end(), tag, tag + 4);
    file.u32(static_cast<uint32_t>(payload.size()));
    file.buf.insert(file.buf.end(), payload.begin(), payload.end());
    uint32_t c = crc32(reinterpret_cast<const uint8_t*>(tag), 4);
    c = crc32(payload.data(), payload.size(), c);
    file.u32(c);
}

bool parseHeader(const uint8_t* d, size_t n, HababHeaderInfo& info, std::string& err) {
    if (n < 32) { err = "file too small to be a .habab document"; return false; }
    if (std::memcmp(d, HababIO::kMagic, 8) != 0) { err = "not a .habab file (bad magic)"; return false; }
    Reader r(d + 8, 24);
    info.major = r.u16();
    info.minor = r.u16();
    info.docType = r.u8();
    r.u8(); r.u16();
    info.chunkCount = r.u32();
    uint32_t hcrc = r.u32();
    if (crc32(d, 20) != hcrc) { err = "header checksum mismatch (file corrupted)"; return false; }
    if (info.major != HababIO::kMajor) {
        err = "unsupported .habab major version " + std::to_string(info.major);
        return false;
    }
    if (!isValidDocType(info.docType)) { err = "unknown document type " + std::to_string(info.docType); return false; }
    return true;
}

} // namespace

bool HababIO::writeToMemory(const Document& doc, std::vector<uint8_t>& out, std::string& err) {
    Writer file;
    std::vector<std::pair<std::string, std::vector<uint8_t>>> chunks;
    bool allFinite = true;
    auto add = [&](const char* tag, Writer& w) {
        allFinite = allFinite && w.finite;
        chunks.emplace_back(tag, std::move(w.buf));
    };

    { Writer w; w.u32(static_cast<uint32_t>(doc.meta.size()));
      for (const auto& kv : doc.meta) { w.str(kv.first); w.str(kv.second); }
      add("META", w); }

    if (is3D(doc.type)) {
        for (const auto& kv : doc.scene.meshes) {
            const Mesh& m = *kv.second;
            Writer w;
            w.u32(kv.first);
            w.str("mesh" + std::to_string(kv.first));
            w.u32(static_cast<uint32_t>(m.positions.size()));
            w.f32array(reinterpret_cast<const float*>(m.positions.data()), m.positions.size() * 3);
            std::vector<Vec3> normals = m.normals;
            normals.resize(m.positions.size(), Vec3(0, 1, 0));
            w.f32array(reinterpret_cast<const float*>(normals.data()), normals.size() * 3);
            w.u32(static_cast<uint32_t>(m.triangleCount()));
            for (uint32_t i : m.indices) w.u32(i);
            add("MESH", w);
        }
        for (const auto& n : doc.scene.nodes) {
            Writer w;
            w.u32(n.id); w.str(n.name); w.i32(n.meshId);
            w.vec3(n.translate); w.vec3(n.rotate); w.vec3(n.scale);
            w.u8(n.visible ? 1 : 0);
            w.color(n.material.baseColor);
            w.f32(n.material.roughness); w.f32(n.material.metallic); w.f32(n.material.emission);
            add("NODE", w);
        }
        { const Camera& c = doc.scene.camera; Writer w;
          w.vec3(c.position); w.vec3(c.target); w.vec3(c.up); w.f32(c.fovY); w.f32(c.zNear); w.f32(c.zFar);
          add("CAMR", w); }
        { Writer w; w.u32(static_cast<uint32_t>(doc.scene.lights.size()));
          for (const auto& l : doc.scene.lights) {
              w.u8(static_cast<uint8_t>(l.type)); w.vec3(l.color); w.f32(l.intensity); w.vec3(l.vector);
          }
          add("LITE", w); }
    } else {
        { Writer w; w.u32(doc.canvas.width); w.u32(doc.canvas.height); w.color(doc.canvas.background); add("CNV2", w); }
        for (const auto& l : doc.canvas.layers) {
            Writer w; w.u32(l.id); w.str(l.name); w.u8(l.visible); w.u8(l.locked); w.f32(l.opacity);
            add("LAYR", w);
        }
        for (const auto& s : doc.canvas.shapes) {
            Writer w;
            w.u32(s.id); w.u32(s.layerId); w.u8(static_cast<uint8_t>(s.type)); w.u8(s.closed ? 1 : 0);
            w.color(s.fill); w.color(s.stroke); w.f32(s.strokeWidth); w.f32(s.opacity);
            w.f32(s.xf.tx); w.f32(s.xf.ty); w.f32(s.xf.rotation); w.f32(s.xf.sx); w.f32(s.xf.sy);
            w.u32(static_cast<uint32_t>(s.points.size()));
            w.f32array(reinterpret_cast<const float*>(s.points.data()), s.points.size() * 2);
            add("SHP2", w);
        }
    }
    { Writer w; w.f32(doc.timeline.fps); w.i32(doc.timeline.startFrame); w.i32(doc.timeline.endFrame); add("TIME", w); }
    for (const auto& t : doc.timeline.tracks) {
        Writer w;
        w.u8(static_cast<uint8_t>(t.kind)); w.u32(t.targetId); w.u16(static_cast<uint16_t>(t.prop));
        w.u32(static_cast<uint32_t>(t.keys.size()));
        for (const auto& k : t.keys) { w.f32(k.frame); w.f32(k.value); w.u8(static_cast<uint8_t>(k.interp)); }
        add("TRAK", w);
    }

    if (!allFinite) {
        // The reader rejects NaN/inf, so never produce a file that cannot be opened again.
        err = "document contains non-finite numbers (NaN or infinity)";
        return false;
    }
    // Header
    file.buf.insert(file.buf.end(), kMagic, kMagic + 8);
    file.u16(kMajor); file.u16(kMinor);
    file.u8(static_cast<uint8_t>(doc.type)); file.u8(0); file.u16(0);
    file.u32(static_cast<uint32_t>(chunks.size()));
    file.u32(crc32(file.buf.data(), 20));
    for (int i = 0; i < 8; ++i) file.u8(0);
    for (const auto& c : chunks) putChunk(file, c.first.c_str(), c.second);
    putChunk(file, "HEND", {});
    out.swap(file.buf);
    return true;
}

bool HababIO::readFromMemory(const std::vector<uint8_t>& data, Document& doc, std::string& err) {
    HababHeaderInfo info;
    if (!parseHeader(data.data(), data.size(), info, err)) return false;
    Document d(static_cast<DocType>(info.docType));
    d.meta.clear();
    d.scene.nodes.clear();
    d.scene.meshes.clear();
    d.canvas.layers.clear();
    d.canvas.shapes.clear();
    d.timeline.tracks.clear();
    bool sawLights = false, sawEnd = false;

    size_t pos = 32;
    while (pos < data.size()) {
        if (data.size() - pos < 12) { err = "truncated chunk header at offset " + std::to_string(pos); return false; }
        char tag[5] = {0};
        std::memcpy(tag, &data[pos], 4);
        Reader lr(&data[pos + 4], 4);
        uint32_t len = lr.u32();
        if (static_cast<uint64_t>(len) + 12 > data.size() - pos) { err = std::string("truncated chunk ") + tag; return false; }
        const uint8_t* payload = &data[pos + 8];
        Reader cr(payload + len, 4);
        uint32_t stored = cr.u32();
        uint32_t c = crc32(&data[pos], 4);
        c = crc32(payload, len, c);
        if (c != stored) { err = std::string("checksum mismatch in chunk ") + tag + " (file corrupted)"; return false; }
        pos += 12 + len;

        Reader r(payload, len);
        std::string t(tag);
        if (t == "HEND") { sawEnd = true; break; }
        if (t == "META") {
            uint32_t n = r.u32();
            for (uint32_t i = 0; i < n && r.ok(); ++i) { std::string k = r.str(); d.meta[k] = r.str(); }
        } else if (t == "MESH") {
            auto m = std::make_shared<Mesh>();
            uint32_t id = r.u32();
            r.str();
            uint32_t nv = r.u32();
            if (!r.fits(nv, 24)) { err = "bad MESH vertex count"; return false; }
            m->positions.resize(nv);
            for (auto& p : m->positions) p = r.vec3();
            m->normals.resize(nv);
            for (auto& nn : m->normals) nn = r.vec3();
            uint32_t nt = r.u32();
            if (!r.fits(nt, 12)) { err = "bad MESH triangle count"; return false; }
            m->indices.resize(static_cast<size_t>(nt) * 3);
            for (auto& i : m->indices) {
                i = r.u32();
                if (i >= nv) { err = "MESH index out of range"; return false; }
            }
            d.scene.meshes[id] = m;
            d.scene.nextMeshId = std::max(d.scene.nextMeshId, id + 1);
        } else if (t == "NODE") {
            Node n;
            n.id = r.u32(); n.name = r.str(); n.meshId = r.i32();
            n.translate = r.vec3(); n.rotate = r.vec3(); n.scale = r.vec3();
            n.visible = r.u8() != 0;
            n.material.baseColor = r.color();
            n.material.roughness = r.f32(); n.material.metallic = r.f32(); n.material.emission = r.f32();
            d.scene.nodes.push_back(n);
            d.scene.nextNodeId = std::max(d.scene.nextNodeId, n.id + 1);
        } else if (t == "CAMR") {
            Camera& cam = d.scene.camera;
            cam.position = r.vec3(); cam.target = r.vec3(); cam.up = r.vec3();
            cam.fovY = r.f32(); cam.zNear = r.f32(); cam.zFar = r.f32();
            // Keep the projection well defined whatever the file says.
            cam.fovY = clampf(cam.fovY, 5.0f, 150.0f);
            cam.zNear = clampf(cam.zNear, 1e-4f, 1e4f);
            cam.zFar = clampf(cam.zFar, cam.zNear * 2.0f, 1e7f);
            if (length(cam.up) < 1e-6f) cam.up = Vec3(0, 1, 0);
        } else if (t == "LITE") {
            uint32_t n = r.u32();
            if (!r.fits(n, 29)) { err = "bad LITE count"; return false; }
            d.scene.lights.clear();
            for (uint32_t i = 0; i < n; ++i) {
                Light l;
                l.type = r.u8() == 1 ? LightType::Point : LightType::Directional; l.color = r.vec3(); l.intensity = r.f32(); l.vector = r.vec3();
                d.scene.lights.push_back(l);
            }
            sawLights = true;
        } else if (t == "CNV2") {
            d.canvas.width = r.u32(); d.canvas.height = r.u32(); d.canvas.background = r.color();
            if (d.canvas.width < 1 || d.canvas.height < 1 || d.canvas.width > kMaxCanvas || d.canvas.height > kMaxCanvas) {
                err = "canvas size out of range (1.." + std::to_string(kMaxCanvas) + ")";
                return false;
            }
        } else if (t == "LAYR") {
            Layer l;
            l.id = r.u32(); l.name = r.str(); l.visible = r.u8() != 0; l.locked = r.u8() != 0; l.opacity = r.f32();
            d.canvas.layers.push_back(l);
            d.canvas.nextLayerId = std::max(d.canvas.nextLayerId, l.id + 1);
        } else if (t == "SHP2") {
            Shape s;
            s.id = r.u32(); s.layerId = r.u32(); s.type = static_cast<ShapeType>(r.u8()); s.closed = r.u8() != 0;
            s.fill = r.color(); s.stroke = r.color(); s.strokeWidth = r.f32(); s.opacity = r.f32();
            s.xf.tx = r.f32(); s.xf.ty = r.f32(); s.xf.rotation = r.f32(); s.xf.sx = r.f32(); s.xf.sy = r.f32();
            uint32_t n = r.u32();
            if (!r.fits(n, 8)) { err = "bad SHP2 point count"; return false; }
            s.points.resize(n);
            for (auto& p : s.points) { p.x = r.f32(); p.y = r.f32(); }
            if (static_cast<uint8_t>(s.type) > 4) { err = "unknown shape type"; return false; }
            d.canvas.shapes.push_back(s);
            d.canvas.nextShapeId = std::max(d.canvas.nextShapeId, s.id + 1);
        } else if (t == "TIME") {
            d.timeline.fps = r.f32(); d.timeline.startFrame = r.i32(); d.timeline.endFrame = r.i32();
            if (!(d.timeline.fps > 0.0f && d.timeline.fps <= 240.0f) || d.timeline.startFrame > d.timeline.endFrame ||
                static_cast<int64_t>(d.timeline.endFrame) - d.timeline.startFrame > kMaxFrameSpan ||
                std::abs(static_cast<int64_t>(d.timeline.startFrame)) > kMaxFrameSpan) {
                err = "invalid timeline range in TIME chunk";
                return false;
            }
        } else if (t == "TRAK") {
            Track tr;
            tr.kind = static_cast<TargetKind>(r.u8()); tr.targetId = r.u32(); tr.prop = static_cast<Prop>(r.u16());
            uint32_t n = r.u32();
            if (!r.fits(n, 9)) { err = "bad TRAK key count"; return false; }
            for (uint32_t i = 0; i < n; ++i) {
                Key k; k.frame = r.f32(); k.value = r.f32(); k.interp = static_cast<Interp>(std::min<uint8_t>(r.u8(), 3));
                tr.keys.push_back(k);
            }
            std::sort(tr.keys.begin(), tr.keys.end(), [](const Key& a, const Key& b) { return a.frame < b.frame; });
            // Tracks for unknown target kinds (newer writers) are skipped, not rejected.
            if (static_cast<uint8_t>(tr.kind) <= static_cast<uint8_t>(TargetKind::Shape)) d.timeline.tracks.push_back(tr);
        }
        // Unknown chunks are skipped for forward compatibility.
        if (!r.ok()) { err = std::string("malformed chunk ") + tag; return false; }
        if (!r.finite()) { err = std::string("non-finite number in chunk ") + tag; return false; }
    }
    if (!sawEnd) { err = "missing HEND chunk (file truncated)"; return false; }
    if (!sawLights) d.scene.setDefaultLights();
    if (!is3D(d.type) && d.canvas.layers.empty()) d.canvas.addLayer("Layer 1");
    for (auto& n : d.scene.nodes)
        if (n.meshId >= 0 && !d.scene.meshes.count(static_cast<uint32_t>(n.meshId))) n.meshId = -1;
    doc = std::move(d);
    return true;
}

bool HababIO::save(const Document& doc, const std::string& path, std::string& err) {
    std::vector<uint8_t> data;
    if (!writeToMemory(doc, data, err)) return false;
    std::string tmp = path + ".tmp";
    {
        std::ofstream f(u8(tmp), std::ios::binary | std::ios::trunc);
        if (!f) { err = "cannot write " + tmp; return false; }
        f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        if (!f) { err = "write failed for " + tmp; return false; }
    }
    if (!replaceFile(tmp, path)) { err = "cannot replace " + path; return false; }
    return true;
}

static bool readFile(const std::string& path, std::vector<uint8_t>& data, std::string& err) {
    std::ifstream f(u8(path), std::ios::binary);
    if (!f) { err = "cannot open " + path; return false; }
    data.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

bool HababIO::load(const std::string& path, Document& doc, std::string& err) {
    std::vector<uint8_t> data;
    return readFile(path, data, err) && readFromMemory(data, doc, err);
}

bool HababIO::readHeader(const std::string& path, HababHeaderInfo& info, std::string& err) {
    std::ifstream f(u8(path), std::ios::binary);
    if (!f) { err = "cannot open " + path; return false; }
    uint8_t h[32];
    f.read(reinterpret_cast<char*>(h), 32);
    return parseHeader(h, static_cast<size_t>(f.gcount()), info, err);
}

bool HababIO::validate(const std::string& path, std::vector<std::string>& report, std::string& err) {
    std::vector<uint8_t> data;
    if (!readFile(path, data, err)) return false;
    HababHeaderInfo info;
    if (!parseHeader(data.data(), data.size(), info, err)) return false;
    report.push_back("header: v" + std::to_string(info.major) + "." + std::to_string(info.minor) +
                     " type=" + std::to_string(info.docType) + " chunks=" + std::to_string(info.chunkCount));
    size_t pos = 32;
    bool ok = true;
    while (pos + 12 <= data.size()) {
        std::string tag(reinterpret_cast<const char*>(&data[pos]), 4);
        Reader lr(&data[pos + 4], 4);
        uint32_t len = lr.u32();
        if (static_cast<uint64_t>(len) + 12 > data.size() - pos) { report.push_back(tag + ": TRUNCATED"); ok = false; break; }
        Reader cr(&data[pos + 8 + len], 4);
        uint32_t stored = cr.u32();
        uint32_t c = crc32(&data[pos + 8], len, crc32(&data[pos], 4));
        report.push_back(tag + ": " + std::to_string(len) + " bytes " + (c == stored ? "ok" : "CRC MISMATCH"));
        if (c != stored) ok = false;
        pos += 12 + len;
        if (tag == "HEND") break;
    }
    if (!ok) err = "document failed validation";
    return ok;
}

} // namespace hg
