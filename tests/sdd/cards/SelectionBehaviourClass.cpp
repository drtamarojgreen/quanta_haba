#include <array>
#include <cmath>
#include <memory>
#include <string>
#include "Canvas2DEditor.h"
#include "Session.h"
#include "Viewport3D.h"
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;
using namespace haba;

/**
 * @Card: selection_3d_verification
 * @Is multi_selection_3d_operational == true
 * @Results multi_selection_3d_operational, box_selection_3d_operational, group_move_3d_operational,
 *          right_click_requests_item_menu, right_drag_navigates_without_menu, grid_location_readout_operational
 */
void selection_3d_card(Card& card) {
    std::unique_ptr<Session> s(Session::createNew(HG_DOC_3D));
    Viewport3D v(*s);
    v.resize(320, 240);
    int sphere = v.nodeIds()[0];
    v.addPrimitive(HG_PRIM_CUBE);
    int cube = v.selected;
    auto xf = v.displayedTransform();
    xf[0] = 2.5f;
    v.applyTransform(xf);
    v.frameAll();
    auto screen = [&](int id, int& x, int& y) {
        std::array<float, 9> t{};
        hg3_node_get_transform(s->doc(), id, t.data());
        float p[3] = {t[0], t[1], t[2]}, o[2];
        hg3_project(s->doc(), 0, p, 320, 240, o);
        x = static_cast<int>(o[0]);
        y = static_cast<int>(o[1]);
    };
    int sx, sy, cx, cy;
    screen(sphere, sx, sy);
    screen(cube, cx, cy);
    Mods ctrl;
    ctrl.ctrl = true;
    v.mouseDown(MouseButton::Left, sx, sy, Mods());
    v.mouseUp(sx, sy);
    v.mouseDown(MouseButton::Left, cx, cy, ctrl);
    v.mouseUp(cx, cy);
    card.result("multi_selection_3d_operational", v.selection().size() == 2 && v.selected == cube);

    std::array<float, 9> a0{}, b0{}, a1{}, b1{};
    hg3_node_get_transform(s->doc(), sphere, a0.data());
    hg3_node_get_transform(s->doc(), cube, b0.data());
    v.mouseDown(MouseButton::Left, sx, sy, Mods());
    v.mouseMove(sx + 25, sy, Mods(), true);
    v.mouseUp(sx + 25, sy);
    hg3_node_get_transform(s->doc(), sphere, a1.data());
    hg3_node_get_transform(s->doc(), cube, b1.data());
    card.result("group_move_3d_operational", std::fabs(a1[0] - a0[0]) > 0.05f && std::fabs((a1[0] - a0[0]) - (b1[0] - b0[0])) < 1e-4f);

    v.select(0);
    v.mouseDown(MouseButton::Left, 1, 1, Mods());
    v.mouseMove(319, 239, Mods(), true);
    v.mouseUp(319, 239);
    card.result("box_selection_3d_operational", v.selection().size() == 2);

    v.select(0);
    screen(cube, cx, cy);
    v.mouseDown(MouseButton::Right, cx, cy, Mods());
    Feedback fb = v.mouseUp(cx, cy);
    card.result("right_click_requests_item_menu", fb.contextMenu && v.contextNode() == cube && v.selected == cube);
    v.mouseDown(MouseButton::Right, 100, 100, Mods());
    v.mouseMove(150, 120, Mods(), true);
    fb = v.mouseUp(150, 120);
    card.result("right_drag_navigates_without_menu", !fb.contextMenu);

    float g[3] = {1.0f, 0.0f, -0.5f}, gp[2];
    hg3_project(s->doc(), 0, g, 320, 240, gp);
    v.mouseMove(static_cast<int>(std::lround(gp[0])), static_cast<int>(std::lround(gp[1])), Mods(), false);
    float gx = 0, gz = 0;
    bool hit = v.hoverGrid(gx, gz);
    card.checkout("grid_location_text", v.locationText());
    card.result("grid_location_readout_operational", hit && std::fabs(gx - 1.0f) < 0.1f && std::fabs(gz + 0.5f) < 0.1f);
}

/**
 * @Card: selection_2d_verification
 * @Is multi_selection_2d_operational == true
 * @Results multi_selection_2d_operational, box_selection_2d_operational, group_delete_2d_operational
 */
void selection_2d_card(Card& card) {
    std::unique_ptr<Session> s(Session::createNew(HG_DOC_2D));
    Canvas2DEditor e(*s);
    e.resize(640, 400);
    e.fit();
    auto drag = [&](int x0, int y0, int x1, int y1, Mods m = Mods()) {
        e.mouseDown(MouseButton::Left, x0, y0, m);
        e.mouseMove(x1, y1, true);
        e.mouseUp(x1, y1);
    };
    e.setTool(Canvas2DEditor::Tool::Rectangle);
    drag(60, 60, 120, 110);
    drag(300, 200, 360, 260);
    drag(450, 60, 500, 100);
    e.setTool(Canvas2DEditor::Tool::Select);
    Mods shift;
    shift.shift = true;
    drag(90, 85, 90, 85);
    drag(330, 230, 330, 230, shift);
    card.result("multi_selection_2d_operational", e.selection().size() == 2);
    drag(20, 20, 630, 390);
    card.result("box_selection_2d_operational", e.selection().size() == 3);
    e.deleteSelected();
    card.result("group_delete_2d_operational", hg2_shape_count(s->doc()) == 0);
}

int main() {
    Card card("selection.facts", "selection");
    card.begin("selection_3d_verification");
    selection_3d_card(card);
    card.begin("selection_2d_verification");
    selection_2d_card(card);
    return card.exitCode();
}
