// habab_tool.cpp - command-line integration tool for .habab documents.
#include "habagfx_c.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace {

void usage() {
    std::puts(
        "habab-tool - QuantaHaba graphics document utility\n"
        "\n"
        "Usage:\n"
        "  habab-tool info <file.habab>\n"
        "  habab-tool validate <file.habab>\n"
        "  habab-tool new <2d|3d|anim2d|anim3d> <out.habab> [--demo]\n"
        "  habab-tool render <file.habab> <out.png> [--width W] [--height H] [--frame F]\n"
        "                    [--raytrace] [--samples N] [--mode solid|lit|normals]\n"
        "  habab-tool render-seq <file.habab> <out_dir> [--prefix P] [--width W] [--height H]\n"
        "                    [--raytrace] [--samples N]\n"
        "  habab-tool export-obj <file.habab> <out.obj>\n"
        "  habab-tool import-obj <file.habab> <in.obj> [--name NAME]   (creates file if missing)\n"
        "  habab-tool version");
}

const char* opt(int argc, char** argv, const char* name, const char* def) {
    for (int i = 0; i + 1 < argc; ++i)
        if (std::strcmp(argv[i], name) == 0) return argv[i + 1];
    return def;
}

bool flag(int argc, char** argv, const char* name) {
    for (int i = 0; i < argc; ++i)
        if (std::strcmp(argv[i], name) == 0) return true;
    return false;
}

int die(const std::string& msg) {
    std::fprintf(stderr, "error: %s\n", msg.c_str());
    return 1;
}

HgDoc* loadOrDie(const char* path) {
    HgDoc* d = hg_doc_load(path);
    if (!d) std::fprintf(stderr, "error: %s\n", hg_last_error());
    return d;
}

void buildDemo(HgDoc* d) {
    int type = hg_doc_type(d);
    if (type == HG_DOC_3D || type == HG_DOC_ANIM3D) {
        int sphere = hg3_add_primitive(d, HG_PRIM_ICOSPHERE, 4, "Sphere");
        float xf[9] = {0, 1, 0, 0, 0, 0, 1, 1, 1};
        hg3_node_set_transform(d, sphere, xf);
        float mat[7] = {0.30f, 0.69f, 0.31f, 1, 0.35f, 0.0f, 0};
        hg3_node_set_material(d, sphere, mat);
        int torus = hg3_add_primitive(d, HG_PRIM_TORUS, 24, "Ring");
        float xt[9] = {2.2f, 0.6f, 0, 90, 0, 0, 1, 1, 1};
        hg3_node_set_transform(d, torus, xt);
        float mt[7] = {0.95f, 0.75f, 0.35f, 1, 0.2f, 1.0f, 0};
        hg3_node_set_material(d, torus, mt);
        int cube = hg3_add_primitive(d, HG_PRIM_CUBE, 1, "Block");
        float xc[9] = {-2.2f, 0.6f, 0.3f, 0, 30, 0, 0.6f, 0.6f, 0.6f};
        hg3_node_set_transform(d, cube, xc);
        float mc[7] = {0.45f, 0.15f, 0.32f, 1, 0.6f, 0.0f, 0};
        hg3_node_set_material(d, cube, mc);
        if (type == HG_DOC_ANIM3D) {
            hg_key_set(d, HG_TARGET_NODE, sphere, 1 /*TY*/, 0, 1.0f, HG_INTERP_EASE);
            hg_key_set(d, HG_TARGET_NODE, sphere, 1, 48, 2.0f, HG_INTERP_EASE);
            hg_key_set(d, HG_TARGET_NODE, sphere, 1, 96, 1.0f, HG_INTERP_EASE);
            hg_key_set(d, HG_TARGET_NODE, torus, 4 /*RY*/, 0, 0.0f, HG_INTERP_LINEAR);
            hg_key_set(d, HG_TARGET_NODE, torus, 4, 96, 360.0f, HG_INTERP_LINEAR);
        }
        hg3_camera_frame(d, 0);
    } else {
        float style[10] = {0.30f, 0.69f, 0.31f, 1, 0.21f, 0.45f, 0.22f, 1, 4, 1};
        float rect[4] = {120, 120, 400, 240};
        int r = hg2_shape_add(d, 0, HG_SHAPE_RECT, rect, 2, style);
        float s2[10] = {0.45f, 0.15f, 0.32f, 0.9f, 0.2f, 0.05f, 0.15f, 1, 3, 1};
        float ell[4] = {640, 200, 360, 360};
        int e = hg2_shape_add(d, 0, HG_SHAPE_ELLIPSE, ell, 2, s2);
        float s3[10] = {0, 0, 0, 0, 0.1f, 0.3f, 0.8f, 1, 8, 1};
        float wave[16] = {100, 560, 250, 480, 400, 600, 550, 480, 700, 600, 850, 480, 1000, 600, 1150, 520};
        hg2_shape_add(d, 0, HG_SHAPE_POLYLINE, wave, 8, s3);
        if (type == HG_DOC_ANIM2D) {
            hg_key_set(d, HG_TARGET_SHAPE, r, 0 /*TX*/, 0, 0, HG_INTERP_EASE);
            hg_key_set(d, HG_TARGET_SHAPE, r, 0, 48, 500, HG_INTERP_EASE);
            hg_key_set(d, HG_TARGET_SHAPE, r, 0, 96, 0, HG_INTERP_EASE);
            hg_key_set(d, HG_TARGET_SHAPE, e, 30 /*Rotation2D*/, 0, 0, HG_INTERP_LINEAR);
            hg_key_set(d, HG_TARGET_SHAPE, e, 6 /*SX*/, 0, 1, HG_INTERP_SMOOTH);
            hg_key_set(d, HG_TARGET_SHAPE, e, 6, 48, 0.4f, HG_INTERP_SMOOTH);
            hg_key_set(d, HG_TARGET_SHAPE, e, 6, 96, 1, HG_INTERP_SMOOTH);
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { usage(); return 1; }
    std::string cmd = argv[1];
    if (cmd == "version") { std::printf("%s, %d threads\n", hg_version(), hg_thread_count()); return 0; }
    if (cmd == "-h" || cmd == "--help" || cmd == "help") { usage(); return 0; }

    if (cmd == "info" && argc >= 3) {
        HgDoc* d = loadOrDie(argv[2]);
        if (!d) return 1;
        int n = hg_doc_info_json(d, nullptr, 0);
        std::vector<char> buf(static_cast<size_t>(n) + 1);
        hg_doc_info_json(d, buf.data(), n + 1);
        std::printf("%s\n", buf.data());
        hg_doc_free(d);
        return 0;
    }
    if (cmd == "validate" && argc >= 3) {
        HgDoc* d = loadOrDie(argv[2]);
        if (!d) return 1;
        std::printf("OK: %s is a valid .habab document\n", argv[2]);
        hg_doc_free(d);
        return 0;
    }
    if (cmd == "new" && argc >= 4) {
        std::string t = argv[2];
        int type = t == "2d" ? HG_DOC_2D : t == "3d" ? HG_DOC_3D : t == "anim2d" ? HG_DOC_ANIM2D : t == "anim3d" ? HG_DOC_ANIM3D : 0;
        if (!type) return die("type must be one of 2d, 3d, anim2d, anim3d");
        HgDoc* d = hg_doc_new(type);
        if (flag(argc, argv, "--demo")) buildDemo(d);
        int rc = hg_doc_save(d, argv[3]);
        hg_doc_free(d);
        if (rc < 0) return die(hg_last_error());
        std::printf("created %s\n", argv[3]);
        return 0;
    }
    if (cmd == "render" && argc >= 4) {
        HgDoc* d = loadOrDie(argv[2]);
        if (!d) return 1;
        int type = hg_doc_type(d);
        bool is3d = type == HG_DOC_3D || type == HG_DOC_ANIM3D;
        int w = std::atoi(opt(argc, argv, "--width", "960"));
        int h = std::atoi(opt(argc, argv, "--height", "540"));
        float frame = static_cast<float>(std::atof(opt(argc, argv, "--frame", "0")));
        if (!is3d) {
            float c[6];
            hg2_canvas_get(d, c);
            if (!opt(argc, argv, "--width", nullptr)) w = static_cast<int>(c[0]);
            if (!opt(argc, argv, "--height", nullptr)) h = static_cast<int>(c[1]);
        }
        if (w <= 0 || h <= 0) { hg_doc_free(d); return die("invalid size"); }
        std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4);
        auto t0 = std::chrono::steady_clock::now();
        int rc;
        if (is3d) {
            if (flag(argc, argv, "--raytrace")) {
                rc = hg3_raytrace(d, frame, px.data(), w, h, std::atoi(opt(argc, argv, "--samples", "16")), 3, 4, 1);
            } else {
                std::string m = opt(argc, argv, "--mode", "lit");
                int mode = m == "solid" ? HG_SHADE_SOLID : m == "normals" ? HG_SHADE_NORMALS : HG_SHADE_LIT;
                rc = hg3_render(d, frame, px.data(), w, h, mode, 0, 0);
            }
        } else {
            float c[6];
            hg2_canvas_get(d, c);
            float view[3] = {w / c[0], 0, 0};
            rc = hg2_render(d, frame, px.data(), w, h, view, 0, 0, 1);
        }
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (rc < 0 || hg_write_png(argv[3], px.data(), w, h) < 0) { std::string e = hg_last_error(); hg_doc_free(d); return die(e); }
        std::printf("rendered %s (%dx%d) in %.1f ms using %d threads\n", argv[3], w, h, ms, hg_thread_count());
        hg_doc_free(d);
        return 0;
    }
    if (cmd == "render-seq" && argc >= 4) {
        HgDoc* d = loadOrDie(argv[2]);
        if (!d) return 1;
        int n = hg_render_sequence(d, argv[3], opt(argc, argv, "--prefix", "frame"), std::atoi(opt(argc, argv, "--width", "960")),
                                   std::atoi(opt(argc, argv, "--height", "540")), flag(argc, argv, "--raytrace") ? 1 : 0,
                                   std::atoi(opt(argc, argv, "--samples", "4")));
        if (n < 0) { std::string e = hg_last_error(); hg_doc_free(d); return die(e); }
        std::printf("wrote %d frame(s) to %s\n", n, argv[3]);
        hg_doc_free(d);
        return 0;
    }
    if (cmd == "export-obj" && argc >= 4) {
        HgDoc* d = loadOrDie(argv[2]);
        if (!d) return 1;
        int n = hg3_export_obj(d, argv[3], 0);
        if (n < 0) { std::string e = hg_last_error(); hg_doc_free(d); return die(e); }
        std::printf("exported %d object(s) to %s\n", n, argv[3]);
        hg_doc_free(d);
        return 0;
    }
    if (cmd == "import-obj" && argc >= 4) {
        HgDoc* d = hg_doc_load(argv[2]);
        if (!d) {
            // Only a missing file is created; an existing file that is not a readable document is
            // reported and left alone (it used to be overwritten).
            std::error_code ec;
            if (std::filesystem::exists(std::filesystem::u8path(argv[2]), ec)) return die(hg_last_error());
            d = hg_doc_new(HG_DOC_3D);
        }
        int id = hg3_import_obj(d, argv[3], opt(argc, argv, "--name", "Imported"));
        if (id < 0 || hg_doc_save(d, argv[2]) < 0) { std::string e = hg_last_error(); hg_doc_free(d); return die(e); }
        hg3_camera_frame(d, 0);
        hg_doc_save(d, argv[2]);
        std::printf("imported %s as node %d into %s\n", argv[3], id, argv[2]);
        hg_doc_free(d);
        return 0;
    }
    usage();
    return 1;
}
