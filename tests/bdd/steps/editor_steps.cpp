// Steps for modeling_3d.feature and drawing_2d.feature: the shared interaction controllers
// (src/c/app) that both C++ editors (Win32 and native) drive.
#include "common.h"
#include "Canvas2DEditor.h"
#include "Session.h"
#include "Viewport3D.h"
#include <array>
#include <cmath>
#include <map>
#include <memory>

using bdd::Args;
using bdd::Context;
using haba::Feedback;
using haba::Mods;
using haba::MouseButton;

namespace {
Mods withCtrl() { Mods m; m.ctrl = true; return m; }
Mods withShift() { Mods m; m.shift = true; return m; }

// ------------------------------------------------------------------ 3D world
struct World3D {
    std::unique_ptr<haba::Session> session;
    std::unique_ptr<haba::Viewport3D> view;
    std::map<std::string, int> ids;
    int w = 0, h = 0;
    Feedback last;
    std::map<int, std::array<float, 9>> before;
    float camera[10] = {};
    std::vector<uint8_t> pixelsBefore;
    HgDoc* doc() const { return session->doc(); }
};

World3D& w3(Context& ctx) { return *ctx.get<std::shared_ptr<World3D>>("world3d"); }

void record(Context& ctx, World3D& w, const Feedback& fb) {
    w.last = fb;
    steps::recordStatus(ctx, fb.status);
}

int id3(World3D& w, const std::string& name) {
    auto it = w.ids.find(name);
    if (it == w.ids.end()) bdd::fail("no object called " + name);
    return it->second;
}

std::array<float, 9> transform3(World3D& w, int id) {
    std::array<float, 9> t{};
    hg3_node_get_transform(w.doc(), id, t.data());
    return t;
}

std::pair<int, int> screenOf(World3D& w, int id) {
    auto t = transform3(w, id);
    float p[3] = {t[0], t[1], t[2]}, o[2];
    if (hg3_project(w.doc(), 0, p, w.w, w.h, o) <= 0) bdd::fail("object is behind the camera");
    return {static_cast<int>(std::lround(o[0])), static_cast<int>(std::lround(o[1]))};
}

void click3(Context& ctx, World3D& w, int x, int y, Mods m, MouseButton b = MouseButton::Left) {
    record(ctx, w, w.view->mouseDown(b, x, y, m));
    record(ctx, w, w.view->mouseUp(x, y));
}
}  // namespace

BDD_STEP("a 3D scene with a {string} at x {float} and a {string} at x {float} in a {int} by {int} viewport", [](Context& ctx, const Args& a) {
    auto w = std::make_shared<World3D>();
    w->session.reset(new haba::Session(hg_doc_new(HG_DOC_3D)));
    w->view.reset(new haba::Viewport3D(*w->session));
    w->w = a.i(4);
    w->h = a.i(5);
    w->view->resize(w->w, w->h);
    for (int k = 0; k < 2; ++k) {
        const std::string& name = a.s(k * 2);
        int prim = name == "Cube" ? HG_PRIM_CUBE : HG_PRIM_ICOSPHERE;
        w->view->addPrimitive(prim);
        int id = w->view->selected;
        hg3_node_set_name(w->doc(), id, name.c_str());
        auto t = transform3(*w, id);
        t[0] = static_cast<float>(a.f(k * 2 + 1));
        hg3_node_set_transform(w->doc(), id, t.data());
        w->ids[name] = id;
    }
    w->view->select(0);
    w->view->frameAll();
    w->session->dirty = false;
    ctx.set<std::shared_ptr<World3D>>("world3d", w);
});

BDD_STEP("I click the {string}", [](Context& ctx, const Args& a) {
    World3D& w = w3(ctx);
    auto p = screenOf(w, id3(w, a.s(0)));
    click3(ctx, w, p.first, p.second, Mods());
});

BDD_STEP("I Ctrl+click the {string}", [](Context& ctx, const Args& a) {
    World3D& w = w3(ctx);
    auto p = screenOf(w, id3(w, a.s(0)));
    click3(ctx, w, p.first, p.second, withCtrl());
});

BDD_STEP("I click empty space at {int},{int}", [](Context& ctx, const Args& a) { click3(ctx, w3(ctx), a.i(0), a.i(1), Mods()); });

BDD_STEP("I drag a box from {int},{int} to {int},{int}", [](Context& ctx, const Args& a) {
    World3D& w = w3(ctx);
    record(ctx, w, w.view->mouseDown(MouseButton::Left, a.i(0), a.i(1), Mods()));
    w.view->mouseMove((a.i(0) + a.i(2)) / 2, (a.i(1) + a.i(3)) / 2, Mods(), true);
    int r[4];
    BDD_EXPECT(w.view->boxRect(r));  // the rubber band is visible while dragging
    w.view->mouseMove(a.i(2), a.i(3), Mods(), true);
    record(ctx, w, w.view->mouseUp(a.i(2), a.i(3)));
});

BDD_STEP("^(\\d+) objects? (?:is|are) selected$", [](Context& ctx, const Args& a) {
    bdd::expectEq(w3(ctx).view->selection().size(), static_cast<size_t>(a.i(0)), "selected objects");
});

BDD_STEP("the active object is the {string}", [](Context& ctx, const Args& a) {
    World3D& w = w3(ctx);
    bdd::expectEq(w.view->nodeName(w.view->selected), a.s(0), "active object");
});

BDD_STEP("I select all objects", [](Context& ctx, const Args&) { record(ctx, w3(ctx), w3(ctx).view->selectAll()); });

BDD_STEP("I drag the {string} {int} pixels to the right", [](Context& ctx, const Args& a) {
    World3D& w = w3(ctx);
    for (int id : w.view->nodeIds()) w.before[id] = transform3(w, id);
    auto p = screenOf(w, id3(w, a.s(0)));
    record(ctx, w, w.view->mouseDown(MouseButton::Left, p.first, p.second, Mods()));
    w.view->mouseMove(p.first + a.i(1), p.second, Mods(), true);
    record(ctx, w, w.view->mouseUp(p.first + a.i(1), p.second));
});

BDD_STEP("the {string} and the {string} moved by the same amount", [](Context& ctx, const Args& a) {
    World3D& w = w3(ctx);
    int x = id3(w, a.s(0)), y = id3(w, a.s(1));
    float dx = transform3(w, x)[0] - w.before[x][0], dy = transform3(w, y)[0] - w.before[y][0];
    if (std::fabs(dx) < 0.05f) bdd::fail("the objects did not move");
    bdd::expectNear(dy, dx, 1e-4, "movement of " + a.s(1));
});

BDD_STEP("I duplicate the selection", [](Context& ctx, const Args&) { record(ctx, w3(ctx), w3(ctx).view->duplicate()); });

BDD_STEP("the scene has {int} objects", [](Context& ctx, const Args& a) {
    bdd::expectEq(w3(ctx).view->nodeIds().size(), static_cast<size_t>(a.i(0)), "objects in the scene");
});

BDD_STEP("I right-click the {string}", [](Context& ctx, const Args& a) {
    World3D& w = w3(ctx);
    auto p = screenOf(w, id3(w, a.s(0)));
    click3(ctx, w, p.first, p.second, Mods(), MouseButton::Right);
});

BDD_STEP("I right-click empty space at {int},{int}", [](Context& ctx, const Args& a) {
    click3(ctx, w3(ctx), a.i(0), a.i(1), Mods(), MouseButton::Right);
});

BDD_STEP("the item menu is requested for the {string}", [](Context& ctx, const Args& a) {
    World3D& w = w3(ctx);
    BDD_EXPECT(w.last.contextMenu);
    bdd::expectEq(w.view->contextNode(), id3(w, a.s(0)), "object under the right click");
});

BDD_STEP("the item menu is requested for empty space", [](Context& ctx, const Args&) {
    World3D& w = w3(ctx);
    BDD_EXPECT(w.last.contextMenu);
    bdd::expectEq(w.view->contextNode(), 0, "object under the right click");
});

BDD_STEP("I right-drag from {int},{int} to {int},{int}", [](Context& ctx, const Args& a) {
    World3D& w = w3(ctx);
    hg3_camera_get(w.doc(), w.camera);
    record(ctx, w, w.view->mouseDown(MouseButton::Right, a.i(0), a.i(1), Mods()));
    w.view->mouseMove((a.i(0) + a.i(2)) / 2, (a.i(1) + a.i(3)) / 2, Mods(), true);
    w.view->mouseMove(a.i(2), a.i(3), Mods(), true);
    record(ctx, w, w.view->mouseUp(a.i(2), a.i(3)));
});

BDD_STEP("no item menu is requested", [](Context& ctx, const Args&) { BDD_EXPECT(!w3(ctx).last.contextMenu); });

BDD_STEP("the camera has moved", [](Context& ctx, const Args&) {
    World3D& w = w3(ctx);
    float now[10];
    hg3_camera_get(w.doc(), now);
    BDD_EXPECT(std::fabs(now[0] - w.camera[0]) + std::fabs(now[2] - w.camera[2]) > 1e-3f);
});

BDD_STEP("I hover the ground point x {float} z {float}", [](Context& ctx, const Args& a) {
    World3D& w = w3(ctx);
    float p[3] = {static_cast<float>(a.f(0)), 0, static_cast<float>(a.f(1))}, o[2];
    if (hg3_project(w.doc(), 0, p, w.w, w.h, o) <= 0) bdd::fail("the point is not visible");
    Feedback fb = w.view->mouseMove(static_cast<int>(std::lround(o[0])), static_cast<int>(std::lround(o[1])), Mods(), false);
    BDD_EXPECT(fb.overlay && !fb.render);  // the readout never re-renders the scene
});

BDD_STEP("the grid location is x {float} z {float} within {float}", [](Context& ctx, const Args& a) {
    float gx = 0, gz = 0;
    BDD_EXPECT(w3(ctx).view->hoverGrid(gx, gz));
    bdd::expectNear(gx, a.f(0), a.f(2), "grid x");
    bdd::expectNear(gz, a.f(1), a.f(2), "grid z");
});

BDD_STEP("the location readout starts with {string}", [](Context& ctx, const Args& a) {
    std::string text = w3(ctx).view->locationText();
    if (text.compare(0, a.s(0).size(), a.s(0)) != 0) bdd::fail("readout is \"" + text + "\"");
});

BDD_STEP("the editor is in sculpt mode", [](Context& ctx, const Args&) {
    World3D& w = w3(ctx);
    w.view->setMode(haba::Viewport3D::Mode::Sculpt);
    w.view->frameSelected();
});

BDD_STEP("I sculpt a stroke across the {string}", [](Context& ctx, const Args& a) {
    World3D& w = w3(ctx);
    int id = id3(w, a.s(0));
    hg3_camera_frame(w.doc(), id);
    w.view->render(w.pixelsBefore);
    auto p = screenOf(w, id);
    record(ctx, w, w.view->mouseDown(MouseButton::Left, p.first - 20, p.second, Mods()));
    for (int i = 1; i <= 10; ++i) w.view->mouseMove(p.first - 20 + i * 4, p.second, Mods(), true);
    record(ctx, w, w.view->mouseUp(p.first + 20, p.second));
});

BDD_STEP("the status mentions {string}", [](Context& ctx, const Args& a) {
    std::string status = ctx.getOr<std::string>("status", "");
    if (status.find(a.s(0)) == std::string::npos) bdd::fail("status is \"" + status + "\"");
});

BDD_STEP("undoing once restores the mesh", [](Context& ctx, const Args&) {
    World3D& w = w3(ctx);
    std::vector<uint8_t> after;
    w.view->render(after);
    if (after == w.pixelsBefore) bdd::fail("the stroke did not change the mesh");
    BDD_EXPECT(w.session->undo());
    std::vector<uint8_t> restored;
    w.view->render(restored);
    BDD_EXPECT(restored == w.pixelsBefore);
});

// ------------------------------------------------------------------ 2D world
namespace {
struct World2D {
    std::unique_ptr<haba::Session> session;
    std::unique_ptr<haba::Canvas2DEditor> editor;
    Feedback last;
    std::map<int, std::array<float, 5>> before;
    HgDoc* doc() const { return session->doc(); }
};

World2D& w2(Context& ctx) { return *ctx.get<std::shared_ptr<World2D>>("world2d"); }

void record2(Context& ctx, World2D& w, const Feedback& fb) {
    w.last = fb;
    steps::recordStatus(ctx, fb.status);
}

void drag2(Context& ctx, World2D& w, int x0, int y0, int x1, int y1, Mods m = Mods()) {
    record2(ctx, w, w.editor->mouseDown(MouseButton::Left, x0, y0, m));
    w.editor->mouseMove((x0 + x1) / 2, (y0 + y1) / 2, true);
    w.editor->mouseMove(x1, y1, true);
    record2(ctx, w, w.editor->mouseUp(x1, y1));
}

haba::Canvas2DEditor::Tool toolNamed(const std::string& name) {
    const auto& names = haba::Canvas2DEditor::toolNames();
    for (size_t i = 0; i < names.size(); ++i) if (name == names[i]) return static_cast<haba::Canvas2DEditor::Tool>(i);
    bdd::fail("unknown tool " + name);
    return haba::Canvas2DEditor::Tool::Select;
}
}  // namespace

BDD_STEP("an empty 2D canvas in a {int} by {int} viewport", [](Context& ctx, const Args& a) {
    auto w = std::make_shared<World2D>();
    w->session.reset(new haba::Session(hg_doc_new(HG_DOC_2D)));
    w->editor.reset(new haba::Canvas2DEditor(*w->session));
    if (hg2_layer_count(w->doc()) == 0) hg2_layer_add(w->doc(), "Layer 1");
    w->editor->activeLayer = hg2_layer_id_at(w->doc(), hg2_layer_count(w->doc()) - 1);
    w->editor->resize(a.i(0), a.i(1));
    w->editor->fit();
    ctx.set<std::shared_ptr<World2D>>("world2d", w);
});

BDD_STEP("I draw with the {word} tool from {int},{int} to {int},{int}", [](Context& ctx, const Args& a) {
    World2D& w = w2(ctx);
    w.editor->setTool(toolNamed(a.s(0)));
    drag2(ctx, w, a.i(1), a.i(2), a.i(3), a.i(4));
});

BDD_STEP("^the canvas has (\\d+) shapes?$", [](Context& ctx, const Args& a) {
    bdd::expectEq(hg2_shape_count(w2(ctx).doc()), a.i(0), "shapes on the canvas");
});

BDD_STEP("the last shape is a {word}", [](Context& ctx, const Args& a) {
    World2D& w = w2(ctx);
    int n = hg2_shape_count(w.doc());
    BDD_EXPECT(n > 0);
    int info[3];
    hg2_shape_get_info(w.doc(), hg2_shape_id_at(w.doc(), n - 1), info);
    const char* names[] = {"Rectangle", "Ellipse", "Line", "Polyline", "Polygon"};
    bdd::expectEq(std::string(names[info[0]]), a.s(0), "shape type");
});

BDD_STEP("rectangles drawn at:", [](Context& ctx, const Args&) {
    World2D& w = w2(ctx);
    w.editor->setTool(haba::Canvas2DEditor::Tool::Rectangle);
    for (auto& r : ctx.rows()) drag2(ctx, w, std::stoi(r["x0"]), std::stoi(r["y0"]), std::stoi(r["x1"]), std::stoi(r["y1"]));
});

BDD_STEP("I use the Select tool", [](Context& ctx, const Args&) { w2(ctx).editor->setTool(haba::Canvas2DEditor::Tool::Select); });
BDD_STEP("I click the canvas at {int},{int}", [](Context& ctx, const Args& a) { drag2(ctx, w2(ctx), a.i(0), a.i(1), a.i(0), a.i(1)); });
BDD_STEP("I Shift+click the canvas at {int},{int}", [](Context& ctx, const Args& a) {
    drag2(ctx, w2(ctx), a.i(0), a.i(1), a.i(0), a.i(1), withShift());
});
BDD_STEP("I drag a selection box from {int},{int} to {int},{int}", [](Context& ctx, const Args& a) {
    drag2(ctx, w2(ctx), a.i(0), a.i(1), a.i(2), a.i(3));
});
BDD_STEP("I Ctrl+drag a selection box from {int},{int} to {int},{int}", [](Context& ctx, const Args& a) {
    drag2(ctx, w2(ctx), a.i(0), a.i(1), a.i(2), a.i(3), withCtrl());
});

BDD_STEP("^(\\d+) shapes? (?:is|are) selected$", [](Context& ctx, const Args& a) {
    bdd::expectEq(w2(ctx).editor->selection().size(), static_cast<size_t>(a.i(0)), "selected shapes");
});

BDD_STEP("I select all shapes", [](Context& ctx, const Args&) { record2(ctx, w2(ctx), w2(ctx).editor->selectAll()); });

BDD_STEP("I nudge the selection {int} units to the right", [](Context& ctx, const Args& a) {
    World2D& w = w2(ctx);
    for (int id : w.editor->selection()) {
        std::array<float, 5> t{};
        hg2_shape_get_transform(w.doc(), id, t.data());
        w.before[id] = t;
    }
    record2(ctx, w, w.editor->nudge(1, 0, static_cast<float>(a.i(0))));
});

BDD_STEP("every selected shape moved {int} units to the right", [](Context& ctx, const Args& a) {
    World2D& w = w2(ctx);
    BDD_EXPECT(!w.before.empty());
    for (auto& b : w.before) {
        std::array<float, 5> t{};
        hg2_shape_get_transform(w.doc(), b.first, t.data());
        bdd::expectNear(t[0] - b.second[0], a.i(0), 1e-4, "movement of shape " + std::to_string(b.first));
    }
});

BDD_STEP("the active layer is locked", [](Context& ctx, const Args&) { w2(ctx).editor->toggleLayerLock(); });

BDD_STEP("I right-click the canvas at {int},{int}", [](Context& ctx, const Args& a) {
    World2D& w = w2(ctx);
    record2(ctx, w, w.editor->mouseDown(MouseButton::Right, a.i(0), a.i(1), Mods()));
    record2(ctx, w, w.editor->mouseUp(a.i(0), a.i(1)));
});

BDD_STEP("the item menu is requested for a shape", [](Context& ctx, const Args&) {
    World2D& w = w2(ctx);
    BDD_EXPECT(w.last.contextMenu);
    BDD_EXPECT(w.editor->contextShape() > 0);
});

BDD_STEP("the zoom is 100%", [](Context& ctx, const Args&) { w2(ctx).editor->setZoom(1.0f, 0, 0); });

BDD_STEP("I hover the canvas position {int},{int}", [](Context& ctx, const Args& a) {
    World2D& w = w2(ctx);
    auto s = w.editor->toScreen(static_cast<float>(a.i(0)), static_cast<float>(a.i(1)));
    w.editor->mouseMove(static_cast<int>(std::lround(s.first)), static_cast<int>(std::lround(s.second)), false);
});

BDD_STEP("the location readout is {string}", [](Context& ctx, const Args& a) {
    bdd::expectEq(w2(ctx).editor->locationText(), a.s(0), "location readout");
});

// ------------------------------------------------------------------ shared by both editors
BDD_STEP("I delete the selection", [](Context& ctx, const Args&) {
    if (ctx.has("world3d")) record(ctx, w3(ctx), w3(ctx).view->deleteSelected());
    else record2(ctx, w2(ctx), w2(ctx).editor->deleteSelected());
});

BDD_STEP("the status reads {string}", [](Context& ctx, const Args& a) {
    bdd::expectEq(ctx.getOr<std::string>("status", ""), a.s(0), "status");
});
