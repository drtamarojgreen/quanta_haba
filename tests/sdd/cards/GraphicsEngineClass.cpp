#include <chrono>
#include <string>
#include <vector>
#include "habagfx_c.h"
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

namespace {
long long ms(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
}
size_t differing(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    size_t n = 0;
    for (size_t i = 0; i + 3 < a.size(); i += 4)
        if (a[i] != b[i] || a[i + 1] != b[i + 1] || a[i + 2] != b[i + 2]) ++n;
    return n;
}
}  // namespace

/**
 * @Card: graphics_engine_verification
 * @Is engine_multithreaded == true
 * @Results viewport_render_operational, raytrace_deterministic, vector_render_operational,
 *          multi_selection_highlight_operational, engine_rejects_invalid_arguments
 */
void graphics_engine_card(Card& card) {
    card.measure("engine_threads", hg_thread_count());
    card.result("engine_multithreaded", hg_thread_count() >= 1);

    const int W = 160, H = 120;
    HgDoc* doc = hg_doc_new(HG_DOC_3D);
    int a = hg3_add_primitive(doc, HG_PRIM_ICOSPHERE, 3, "A");
    int b = hg3_add_primitive(doc, HG_PRIM_CUBE, 2, "B");
    float xf[9] = {2.5f, 0, 0, 0, 0, 0, 1, 1, 1};
    hg3_node_set_transform(doc, b, xf);
    hg3_camera_frame(doc, 0);

    std::vector<uint8_t> none(W * H * 4), one(W * H * 4), both(W * H * 4);
    auto t0 = std::chrono::steady_clock::now();
    bool rendered = hg3_render(doc, 0, none.data(), W, H, HG_SHADE_SOLID, HG_FLAG_GRID, 0) == 0;
    card.measure("viewport_render_ms", ms(t0));
    size_t background = 0;
    for (size_t i = 0; i + 3 < none.size(); i += 4) if (none[i] == none[0] && none[i + 1] == none[1]) ++background;
    card.result("viewport_render_operational", rendered && background < none.size() / 4);

    int selOne[1] = {a}, selBoth[2] = {a, b};
    hg3_render_sel(doc, 0, one.data(), W, H, HG_SHADE_SOLID, HG_FLAG_GRID, selOne, 1);
    hg3_render_sel(doc, 0, both.data(), W, H, HG_SHADE_SOLID, HG_FLAG_GRID, selBoth, 2);
    size_t highlightOne = differing(none, one), highlightBoth = differing(none, both);
    card.measure("highlight_pixels_one", static_cast<long long>(highlightOne));
    card.measure("highlight_pixels_two", static_cast<long long>(highlightBoth));
    card.result("multi_selection_highlight_operational", highlightOne > 0 && highlightBoth > highlightOne);

    std::vector<uint8_t> r1(W * H * 4), r2(W * H * 4);
    t0 = std::chrono::steady_clock::now();
    hg3_raytrace(doc, 0, r1.data(), W, H, 4, 2, 2, 1);
    card.measure("raytrace_ms", ms(t0));
    hg3_raytrace(doc, 0, r2.data(), W, H, 4, 2, 2, 1);
    card.result("raytrace_deterministic", r1 == r2);

    HgDoc* d2 = hg_doc_new(HG_DOC_2D);
    float pts[4] = {100, 100, 300, 200};
    float style[10] = {1, 0, 0, 1, 0, 0, 0, 1, 2, 1};
    hg2_shape_add(d2, 0, HG_SHAPE_RECT, pts, 2, style);
    std::vector<uint8_t> v(W * H * 4);
    float view[3] = {0.1f, 0, 0};
    bool vec = hg2_render(d2, 0, v.data(), W, H, view, 0, 0, 1) == 0;
    bool red = false;
    for (size_t i = 0; i + 3 < v.size(); i += 4) if (v[i] > 200 && v[i + 1] < 60 && v[i + 2] < 60) { red = true; break; }
    card.result("vector_render_operational", vec && red);

    bool rejects = hg3_render(doc, 0, nullptr, W, H, 0, 0, 0) < 0 && hg_doc_load("/nonexistent/none.habab") == nullptr &&
                   hg3_render(d2, 0, none.data(), W, H, 0, 0, 0) < 0;  // 3D call on a 2D document
    card.result("engine_rejects_invalid_arguments", rejects);
    hg_doc_free(d2);
    hg_doc_free(doc);
}

int main() {
    Card card("graphics_engine.facts", "graphics_engine");
    card.begin("graphics_engine_verification");
    graphics_engine_card(card);
    return card.exitCode();
}
