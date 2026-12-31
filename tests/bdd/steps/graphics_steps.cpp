// Steps for graphics_documents.feature and animation.feature (engine C API, Session, TimelineModel).
#include "common.h"
#include "Session.h"
#include "TimelineModel.h"
#include "habagfx_c.h"
#include <fstream>
#include <iterator>
#include <memory>

using bdd::Args;
using bdd::Context;
namespace fs = std::filesystem;

namespace {
struct GfxWorld {
    std::unique_ptr<haba::Session> session;
    HgDoc* loaded = nullptr;
    fs::path dir, file;
    ~GfxWorld() { if (loaded) hg_doc_free(loaded); }
    HgDoc* doc() const { return session->doc(); }
};

GfxWorld& world(Context& ctx) { return *ctx.get<std::shared_ptr<GfxWorld>>("gfx"); }

int docType(const std::string& kind) {
    if (kind == "2D") return HG_DOC_2D;
    if (kind == "3D") return HG_DOC_3D;
    if (kind == "2D animation") return HG_DOC_ANIM2D;
    if (kind == "3D animation") return HG_DOC_ANIM3D;
    bdd::fail("unknown document kind " + kind);
    return 0;
}

int primitive(const std::string& name) {
    const char* names[] = {"Cube", "Plane", "UV Sphere", "Ico Sphere", "Cylinder", "Cone", "Torus"};
    for (int i = 0; i < 7; ++i) if (name == names[i]) return i;
    bdd::fail("unknown primitive " + name);
    return 0;
}

int nodeByName(HgDoc* doc, const std::string& name) {
    for (int i = 0; i < hg3_node_count(doc); ++i) {
        int id = hg3_node_id_at(doc, i);
        char buf[256] = {0};
        hg3_node_get_name(doc, id, buf, sizeof buf);
        if (name == buf) return id;
    }
    bdd::fail("no object named " + name);
    return 0;
}

float nodeX(HgDoc* doc, int id) {
    float t[9];
    hg3_node_get_transform(doc, id, t);
    return t[0];
}

float evalX(HgDoc* doc, int id, float frame) {
    float v = 0;
    if (hg_eval_property(doc, HG_TARGET_NODE, id, 0 /* TX */, frame, &v) < 0) bdd::fail(hg_last_error());
    return v;
}

std::string readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
}  // namespace

BDD_STEP("^a new (2D|3D|2D animation|3D animation) document$", [](Context& ctx, const Args& a) {
    auto w = std::make_shared<GfxWorld>();
    HgDoc* d = hg_doc_new(docType(a.s(0)));
    if (!d) bdd::fail(hg_last_error());
    w->session.reset(new haba::Session(d));
    w->dir = steps::scratchDir(ctx, "gfx");
    w->file = w->dir / "document.habab";
    ctx.set<std::shared_ptr<GfxWorld>>("gfx", w);
});

BDD_STEP("^an? \"(.*)\" named \"(.*)\" at x (-?[0-9.]+)$", [](Context& ctx, const Args& a) {
    GfxWorld& w = world(ctx);
    int id = hg3_add_primitive(w.doc(), primitive(a.s(0)), 2, a.s(1).c_str());
    if (id <= 0) bdd::fail(hg_last_error());
    float t[9] = {static_cast<float>(a.f(2)), 0, 0, 0, 0, 0, 1, 1, 1};
    hg3_node_set_transform(w.doc(), id, t);
});

BDD_STEP("^\"(.*)\" has (?:a|a linear) key on x of (-?[0-9.]+) at frame (-?[0-9.]+)$", [](Context& ctx, const Args& a) {
    GfxWorld& w = world(ctx);
    int id = nodeByName(w.doc(), a.s(0));
    if (hg_key_set(w.doc(), HG_TARGET_NODE, id, 0, static_cast<float>(a.f(2)), static_cast<float>(a.f(1)), HG_INTERP_LINEAR) < 0)
        bdd::fail(hg_last_error());
});

BDD_STEP("the document is saved", [](Context& ctx, const Args&) {
    GfxWorld& w = world(ctx);
    if (hg_doc_save(w.doc(), w.file.string().c_str()) != 0) bdd::fail(hg_last_error());
});

BDD_STEP("the document is saved and loaded again", [](Context& ctx, const Args&) {
    GfxWorld& w = world(ctx);
    if (hg_doc_save(w.doc(), w.file.string().c_str()) != 0) bdd::fail(hg_last_error());
    w.loaded = hg_doc_load(w.file.string().c_str());
    if (!w.loaded) bdd::fail(std::string("load failed: ") + hg_last_error());
});

BDD_STEP("^the loaded document is a (2D|3D|2D animation|3D animation) document$", [](Context& ctx, const Args& a) {
    bdd::expectEq(hg_doc_type(world(ctx).loaded), docType(a.s(0)), "document type");
});

BDD_STEP("the loaded document has {int} objects", [](Context& ctx, const Args& a) {
    bdd::expectEq(hg3_node_count(world(ctx).loaded), a.i(0), "objects");
});

BDD_STEP("{string} in the loaded document is at x {float}", [](Context& ctx, const Args& a) {
    HgDoc* d = world(ctx).loaded;
    bdd::expectNear(nodeX(d, nodeByName(d, a.s(0))), a.f(1), 1e-5, "x of " + a.s(0));
});

BDD_STEP("{string} in the loaded document has x {float} at frame {float}", [](Context& ctx, const Args& a) {
    HgDoc* d = world(ctx).loaded;
    bdd::expectNear(evalX(d, nodeByName(d, a.s(0)), static_cast<float>(a.f(2))), a.f(1), 1e-4, "animated x");
});

BDD_STEP("{string} has x {float} at frame {float}", [](Context& ctx, const Args& a) {
    HgDoc* d = world(ctx).doc();
    bdd::expectNear(evalX(d, nodeByName(d, a.s(0)), static_cast<float>(a.f(2))), a.f(1), 1e-4, "x at frame " + a.s(2));
});

BDD_STEP("the file starts with the habab signature", [](Context& ctx, const Args&) {
    std::string bytes = readFile(world(ctx).file);
    BDD_EXPECT(bytes.size() >= 8 && bytes.compare(0, 8, std::string("\x89HABAB\r\n", 8)) == 0);
});

BDD_STEP("^the saved file is (corrupted in the middle|truncated to two thirds|emptied)$", [](Context& ctx, const Args& a) {
    GfxWorld& w = world(ctx);
    std::string bytes = readFile(w.file);
    if (a.s(0) == "corrupted in the middle") bytes[bytes.size() / 2] = static_cast<char>(bytes[bytes.size() / 2] ^ 0x5A);
    else if (a.s(0) == "truncated to two thirds") bytes.resize(bytes.size() * 2 / 3);
    else bytes.clear();
    std::ofstream(w.file, std::ios::binary | std::ios::trunc) << bytes;
});

BDD_STEP("loading the file fails", [](Context& ctx, const Args&) {
    HgDoc* d = hg_doc_load(world(ctx).file.string().c_str());
    if (d) {
        hg_doc_free(d);
        bdd::fail("the damaged file was loaded");
    }
});

BDD_STEP("{string} is moved to x {float} with undo", [](Context& ctx, const Args& a) {
    GfxWorld& w = world(ctx);
    int id = nodeByName(w.doc(), a.s(0));
    w.session->pushUndo();
    float t[9];
    hg3_node_get_transform(w.doc(), id, t);
    t[0] = static_cast<float>(a.f(1));
    hg3_node_set_transform(w.doc(), id, t);
});

BDD_STEP("the last change is undone", [](Context& ctx, const Args&) { BDD_EXPECT(world(ctx).session->undo()); });
BDD_STEP("the last change is redone", [](Context& ctx, const Args&) { BDD_EXPECT(world(ctx).session->redo()); });

BDD_STEP("{string} is at x {float}", [](Context& ctx, const Args& a) {
    HgDoc* d = world(ctx).doc();
    bdd::expectNear(nodeX(d, nodeByName(d, a.s(0))), a.f(1), 1e-5, "x of " + a.s(0));
});

// ------------------------------------------------------------------ timeline
namespace {
haba::TimelineModel& timeline(Context& ctx) {
    GfxWorld& w = world(ctx);
    if (!ctx.has("timeline")) ctx.set<std::shared_ptr<haba::TimelineModel>>("timeline", std::make_shared<haba::TimelineModel>(*w.session));
    return *ctx.get<std::shared_ptr<haba::TimelineModel>>("timeline");
}
}  // namespace

BDD_STEP("^the timeline runs from frame (\\d+) to (\\d+) at (\\d+) fps (with|without) looping$", [](Context& ctx, const Args& a) {
    auto& t = timeline(ctx);
    BDD_EXPECT(t.setRange(static_cast<float>(a.f(2)), a.i(0), a.i(1)));
    t.loop = a.s(3) == "with";
    t.setFrame(a.i(0));
});

BDD_STEP("playback starts at time {float}", [](Context& ctx, const Args& a) {
    timeline(ctx).togglePlay(a.f(0));
    BDD_EXPECT(timeline(ctx).playing());
});

BDD_STEP("^the clock advances to ([0-9.]+) seconds?$", [](Context& ctx, const Args& a) {
    auto& t = timeline(ctx);
    for (double now = 0.01; now <= a.f(0) + 1e-9; now += 0.01) t.tick(now);  // like a UI timer
});

BDD_STEP("the current frame is {int} or later and below {int}", [](Context& ctx, const Args& a) {
    int f = timeline(ctx).frame();
    if (f < a.i(0) || f >= a.i(1)) bdd::fail("frame is " + std::to_string(f));
});

BDD_STEP("the current frame is {int}", [](Context& ctx, const Args& a) { bdd::expectEq(timeline(ctx).frame(), a.i(0), "frame"); });
BDD_STEP("the timeline is still playing", [](Context& ctx, const Args&) { BDD_EXPECT(timeline(ctx).playing()); });
BDD_STEP("the timeline is not playing", [](Context& ctx, const Args&) { BDD_EXPECT(!timeline(ctx).playing()); });

BDD_STEP("the timeline range is set from frame {int} to {int}", [](Context& ctx, const Args& a) {
    auto& t = timeline(ctx);
    ctx.set<bool>("rangeAccepted", t.setRange(t.fps(), a.i(0), a.i(1)));
});

BDD_STEP("the range change is rejected", [](Context& ctx, const Args&) { BDD_EXPECT(!ctx.get<bool>("rangeAccepted")); });
