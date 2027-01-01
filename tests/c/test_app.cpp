// Tests for the C++ editor core (src/c/app): i18n, themes, settings, JSON, Unicode,
// OAuth crypto helpers and the 3D/2D/timeline interaction controllers.
#include "simple_test_framework.h"
#include "Canvas2DEditor.h"
#include "Crypto.h"
#include "Help.h"
#include "I18n.h"
#include "Json.h"
#include "Session.h"
#include "Settings.h"
#include "Themes.h"
#include "TimelineModel.h"
#include "Unicode.h"
#include "Viewport3D.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace haba;
namespace fs = std::filesystem;

namespace {
std::string root() { return HABA_SOURCE_ROOT; }
std::string tmpDir(const std::string& name) {
    fs::path p = fs::temp_directory_path() / ("haba_app_test_" + name);
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p);
    return p.u8string();
}
struct LocaleFixture {
    LocaleFixture() { setLocaleDirectory((fs::u8path(root()) / "src" / "p" / "locales").u8string()); }
    ~LocaleFixture() { setLanguage("en"); }
};
}  // namespace

bool App_UnicodeRoundTrip() {
    std::string s = "Caf\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC \xF0\x9F\x8C\xB1";  // Café 日本 🌱
    std::wstring w = widen(s);
    ASSERT_EQ(s, narrow(w));
    ASSERT_TRUE(w[3] == L'é');
    ASSERT_EQ(std::string("a\xEF\xBF\xBD" "b"), narrow(widen("a\xFF" "b")));  // invalid byte -> U+FFFD
    return true;
}

bool App_JsonParseAndQuote() {
    json::Value v;
    ASSERT_TRUE(json::parse("{\"a\": \"x\\u00e9\\n\", \"n\": -1.5e2, \"arr\": [true, null, {\"k\": 2}]}", v));
    ASSERT_EQ(std::string("x\xC3\xA9\n"), v.get("a")->str);
    ASSERT_TRUE(std::fabs(v.get("n")->number + 150) < 1e-9);
    ASSERT_EQ(std::string("[true, null, {\"k\": 2}]"), v.get("arr")->raw);
    ASSERT_TRUE(!json::parse("{\"a\": }", v));
    ASSERT_TRUE(!json::parse("{} trailing", v));
    ASSERT_EQ(std::string("\"a\\\"b\\\\c\\n\""), json::quote("a\"b\\c\n"));
    return true;
}

// Without QUANTA_HABA_CONFIG_DIR the settings are in the home folder, and help is found next to the translations.
bool App_DefaultFolders() {
    setLocaleDirectory(std::string(HABA_SOURCE_ROOT) + "/src/p/locales");
    ASSERT_TRUE(helpTopics("en").size() > 5 && helpDirectory().find("help") != std::string::npos);
#ifndef _WIN32
    auto get = [](const char* n) { const char* v = std::getenv(n); return std::string(v ? v : ""); };
    std::string config = get("QUANTA_HABA_CONFIG_DIR"), home = get("HOME");
    unsetenv("QUANTA_HABA_CONFIG_DIR");
    setenv("HOME", "/somewhere", 1);
    std::string normal = configDirectory();
    setenv("HOME", "", 1);
    std::string without = configDirectory();
    setenv("QUANTA_HABA_CONFIG_DIR", "/elsewhere", 1);
    std::string chosen = configDirectory();
    if (config.empty()) unsetenv("QUANTA_HABA_CONFIG_DIR"); else setenv("QUANTA_HABA_CONFIG_DIR", config.c_str(), 1);
    setenv("HOME", home.c_str(), 1);
    ASSERT_EQ(std::string("/somewhere/.quanta_haba"), normal);
    ASSERT_EQ(std::string("./.quanta_haba"), without);
    ASSERT_EQ(std::string("/elsewhere"), chosen);
#endif
    ASSERT_TRUE(splitWords(" de_DE  en_US ") == (std::vector<std::string>{"de_DE", "en_US"}) && joinWords({"a", "b"}) == "a b");
    return true;
}

bool App_JsonEscapesAndErrors() {
    json::Value v;
    ASSERT_TRUE(json::parse("\"\\/\\b\\f\\r\\t\\u0041\\u00DF\\u65e5\\uD83C\\uDF31\"", v));
    ASSERT_EQ(std::string("/\b\f\r\tA\xC3\x9F\xE6\x97\xA5\xF0\x9F\x8C\xB1"), v.str);
    ASSERT_TRUE(json::parse("\"\\uD83C\\u0041\"", v));  // half a pair
    ASSERT_EQ(std::string("\xEF\xBF\xBD" "A"), v.str);
    ASSERT_TRUE(json::parse("\xEF\xBB\xBF [ ] ", v) && v.type == json::Value::Array && v.items.empty());
    ASSERT_TRUE(json::parse("{}", v) && v.type == json::Value::Object && !v.get("x"));
    for (const char* bad : {"", "[1 2]", "{\"a\" 1}", "{\"a\": 1 \"b\"}", "{a: 1}", "\"open", "\"\\x\"", "\"\\u12\"", "\"\\u12G4\"", "\"\\uD83C\\u12\"", "\"a\nb\"", "-", "nul", "\"\\"}) {
        std::string error;
        ASSERT_TRUE(!json::parse(bad, v, &error) && error.find(" at offset ") != std::string::npos);
    }
    ASSERT_TRUE(!json::parse(std::string(100, '['), v));  // too deep to be meant
    std::string all;
    for (int c = 1; c < 256; ++c) if (c < 128) all += static_cast<char>(c);
    ASSERT_TRUE(json::parse(json::quote(all), v) && v.str == all);
    return true;
}

bool App_I18nUsesSharedCatalogs() {
    LocaleFixture fx;
    ASSERT_EQ(std::string("es"), setLanguage("es"));
    ASSERT_EQ(std::string("Archivo"), tr("File"));
    ASSERT_EQ(std::string("Guardado x.habab"), format(tr("Saved {name}"), {{"name", "x.habab"}}));
    ASSERT_EQ(std::string("ja"), setLanguage("ja"));
    ASSERT_EQ(std::string("\xE3\x83\x95\xE3\x82\xA1\xE3\x82\xA4\xE3\x83\xAB"), tr("File"));  // ファイル
    ASSERT_EQ(std::string("Not translated"), tr("Not translated"));
    ASSERT_EQ(std::string("en"), setLanguage("xx"));
    ASSERT_EQ(std::string("File"), tr("File"));
    ASSERT_EQ(std::string("{a} and b"), format("{a} and {b}", {{"b", "b"}}));  // unknown keys stay
    return true;
}

bool App_SystemLanguageDetection() {
#ifndef _WIN32
    setenv("LANGUAGE", "pt_BR:de_DE", 1);
    ASSERT_EQ(std::string("de"), detectSystemLanguage());
    setenv("LANGUAGE", "", 1);
    setenv("LC_ALL", "", 1);
    setenv("LC_MESSAGES", "", 1);
    setenv("LANG", "fr_FR.UTF-8", 1);
    ASSERT_EQ(std::string("fr"), detectSystemLanguage());
    setenv("LANG", "C.UTF-8", 1);
    ASSERT_EQ(std::string("en"), detectSystemLanguage());
#endif
    return true;
}

bool App_ThemesMatchPythonEditor() {
    // Palettes are generated from src/p/themes.py; verify every role/value still matches.
    std::ifstream f(fs::u8path(root()) / "src" / "p" / "themes.py");
    std::stringstream ss;
    ss << f.rdbuf();
    std::string py = ss.str();
    ASSERT_TRUE(!py.empty());
    ASSERT_EQ(static_cast<size_t>(4), themes().size());
    for (const auto& t : themes()) {
        size_t at = py.find(std::string("\"") + t.key + "\": {");
        ASSERT_TRUE(at != std::string::npos);
        size_t endAt = py.find("},", at);
        std::string block = py.substr(at, endAt - at);
        for (const auto& c : t.colors) {
            char want[32];
            std::snprintf(want, sizeof want, "\"%s\": \"#%06x\"", c.first, c.second);
            ASSERT_TRUE(block.find(want) != std::string::npos);
        }
    }
    setCurrentTheme("dark");
    ASSERT_EQ(std::string("dark"), currentTheme());
    ASSERT_EQ(0x23282du, color("bg"));
    setCurrentTheme("nope");
    ASSERT_EQ(std::string("greenhouse"), currentTheme());
    return true;
}

bool App_SettingsSharedFormat() {
    std::string dir = tmpDir("settings");
    std::string path = (fs::u8path(dir) / "sub" / "settings.json").u8string();
    {
        Settings s(path);
        s.setTheme("high_contrast");
        s.setLanguage("ja");
        ASSERT_TRUE(s.save());
    }
    Settings r(path);
    ASSERT_EQ(std::string("high_contrast"), r.theme());
    ASSERT_EQ(std::string("ja"), r.language());
    // Unknown keys written by other tools (e.g. the Python editor) survive a save.
    {
        std::ofstream f(fs::u8path(path));
        f << "{\"theme\": \"dark\", \"language\": \"fr\", \"future\": {\"x\": [1, 2]}}";
    }
    Settings k(path);
    k.setTheme("classic");
    ASSERT_TRUE(k.save());
    std::stringstream ss;
    {
        std::ifstream in(fs::u8path(path));  // closed before cleanup (Windows locks open files)
        ss << in.rdbuf();
    }
    json::Value v;
    ASSERT_TRUE(json::parse(ss.str(), v));
    ASSERT_EQ(std::string("classic"), v.get("theme")->str);
    ASSERT_EQ(std::string("{\"x\": [1, 2]}"), v.get("future")->raw);
    // Invalid values fall back.
    k.setTheme("neon");
    k.setLanguage("klingon");
    ASSERT_EQ(std::string("greenhouse"), k.theme());
    ASSERT_EQ(std::string("en"), k.language());
    { std::error_code ec; fs::remove_all(fs::u8path(dir), ec); }
    return true;
}

bool App_Viewport3DSelectMoveSculptUndo() {
    Session* s = Session::createNew(HG_DOC_3D);
    ASSERT_TRUE(s != nullptr);
    Viewport3D v(*s);
    v.resize(200, 150);
    std::vector<uint8_t> px;
    v.render(px);
    ASSERT_EQ(static_cast<size_t>(200 * 150 * 4), px.size());
    // Click the sphere (centre) selects it.
    Feedback fb = v.mouseDown(MouseButton::Left, 100, 75, Mods());
    int sphere = v.nodeIds()[0];
    ASSERT_EQ(sphere, v.selected);
    ASSERT_TRUE(fb.panels);
    // Drag moves it in the view plane (and marks the document dirty).
    v.mouseMove(130, 75, Mods(), true);
    fb = v.mouseUp(130, 75);
    ASSERT_TRUE(s->dirty);
    auto xf = v.displayedTransform();
    ASSERT_TRUE(std::fabs(xf[0]) + std::fabs(xf[2]) > 0.05f);
    ASSERT_TRUE(s->undo());
    ASSERT_TRUE(std::fabs(v.displayedTransform()[0]) < 1e-5f);
    // Sculpt stroke: one undo step, status reports the dabs.
    v.setMode(Viewport3D::Mode::Sculpt);
    auto before = v.meshStats();
    v.mouseDown(MouseButton::Left, 95, 70, Mods());
    for (int i = 0; i < 10; ++i) v.mouseMove(95 + i * 4, 70, Mods(), true);
    fb = v.mouseUp(135, 70);
    ASSERT_TRUE(fb.status.find("Draw") != std::string::npos);
    ASSERT_TRUE(before == v.meshStats());
    // Clicking empty space in Object mode deselects.
    v.setMode(Viewport3D::Mode::Object);
    v.mouseDown(MouseButton::Left, 2, 2, Mods());
    v.mouseUp(2, 2);
    ASSERT_EQ(0, v.selected);
    // Orbit with the middle button changes the camera.
    float c0[10], c1[10];
    hg3_camera_get(s->doc(), c0);
    v.mouseDown(MouseButton::Middle, 50, 50, Mods());
    v.mouseMove(80, 60, Mods(), true);
    v.mouseUp(80, 60);
    hg3_camera_get(s->doc(), c1);
    ASSERT_TRUE(std::fabs(c0[0] - c1[0]) + std::fabs(c0[2] - c1[2]) > 1e-3f);
    ASSERT_TRUE(v.hudText().find("Object") != std::string::npos);
    delete s;
    return true;
}

bool App_Viewport3DActionsAndAutoKey() {
    Session* s = Session::createNew(HG_DOC_ANIM3D);
    Viewport3D v(*s);
    v.resize(120, 90);
    Feedback fb = v.addPrimitive(HG_PRIM_TORUS);
    int torus = v.selected;
    ASSERT_TRUE(torus > 0);
    ASSERT_EQ(std::string("Added Torus"), fb.status);
    ASSERT_TRUE(v.duplicate().dirty);
    ASSERT_EQ(static_cast<size_t>(3), v.nodeIds().size());
    v.deleteSelected();
    v.select(torus);
    v.keyInterp = HG_INTERP_LINEAR;
    s->frame = 0;
    v.keySelected(0);
    s->frame = 10;
    std::array<float, 9> xf = v.displayedTransform();
    xf[0] = 5;
    v.applyTransform(xf);  // channel is animated -> key at frame 10
    ASSERT_EQ(static_cast<size_t>(2), v.keyFrames().size());
    s->frame = 5;
    ASSERT_TRUE(std::fabs(v.displayedTransform()[0] - 2.5f) < 1e-3f);
    float rest[9];
    hg3_node_get_transform(s->doc(), torus, rest);
    ASSERT_TRUE(std::fabs(rest[0]) < 1e-6f);  // rest pose untouched
    v.setMaterialParams(0.2f, 1.0f, 0);
    ASSERT_EQ(HG_SHADE_LIT, v.shading);
    ASSERT_TRUE(std::fabs(v.material()[5] - 1.0f) < 1e-6f);
    fb = v.subdivide();
    ASSERT_TRUE(fb.status.find(",") != std::string::npos);  // thousands separator
    v.rename("Ring");
    ASSERT_EQ(std::string("Ring"), v.nodeName(torus));
    ASSERT_TRUE(v.keyCamera(12).dirty);
    std::string dir = tmpDir("obj");
    std::string obj = (fs::u8path(dir) / "ring.obj").u8string();
    ASSERT_TRUE(v.exportObj(obj).status.find("ring.obj") != std::string::npos);
    ASSERT_TRUE(v.importObj(obj).panels);
    { std::error_code ec; fs::remove_all(fs::u8path(dir), ec); }
    delete s;
    return true;
}

bool App_Viewport3DMultiSelectContextMenuAndGrid() {
    Session* s = Session::createNew(HG_DOC_3D);
    Viewport3D v(*s);
    v.resize(300, 200);
    int sphere = v.nodeIds()[0];
    v.addPrimitive(HG_PRIM_CUBE);
    int cube = v.selected;
    auto xf = v.displayedTransform();
    xf[0] = 2.5f;
    v.applyTransform(xf);
    v.frameAll();
    auto screen = [&](int id, float& sx, float& sy) {
        std::array<float, 9> t{};
        hg3_node_get_transform(s->doc(), id, t.data());
        float p[3] = {t[0], t[1], t[2]}, out[2];
        bool ok = hg3_project(s->doc(), 0, p, 300, 200, out) > 0;
        sx = out[0];
        sy = out[1];
        return ok;
    };
    float sx, sy, cx, cy;
    ASSERT_TRUE(screen(sphere, sx, sy) && screen(cube, cx, cy));
    Mods ctrl;
    ctrl.ctrl = true;
    // Click selects one; Ctrl+click adds (the added object becomes active); render highlights both.
    v.mouseDown(MouseButton::Left, static_cast<int>(sx), static_cast<int>(sy), Mods());
    v.mouseUp(static_cast<int>(sx), static_cast<int>(sy));
    ASSERT_EQ(size_t(1), v.selection().size());
    v.mouseDown(MouseButton::Left, static_cast<int>(cx), static_cast<int>(cy), ctrl);
    v.mouseUp(static_cast<int>(cx), static_cast<int>(cy));
    ASSERT_EQ(size_t(2), v.selection().size());
    ASSERT_EQ(cube, v.selected);
    ASSERT_TRUE(v.isSelected(sphere));
    std::vector<uint8_t> px;
    v.render(px);
    // Ctrl+click again removes it.
    v.toggleSelect(cube);
    ASSERT_EQ(size_t(1), v.selection().size());
    ASSERT_EQ(sphere, v.selected);
    v.toggleSelect(cube);
    // Dragging one selected object moves the whole selection by the same amount.
    std::array<float, 9> a0{}, b0{}, a1{}, b1{};
    hg3_node_get_transform(s->doc(), sphere, a0.data());
    hg3_node_get_transform(s->doc(), cube, b0.data());
    v.mouseDown(MouseButton::Left, static_cast<int>(sx), static_cast<int>(sy), Mods());
    v.mouseMove(static_cast<int>(sx) + 30, static_cast<int>(sy), Mods(), true);
    Feedback fb = v.mouseUp(static_cast<int>(sx) + 30, static_cast<int>(sy));
    hg3_node_get_transform(s->doc(), sphere, a1.data());
    hg3_node_get_transform(s->doc(), cube, b1.data());
    ASSERT_TRUE(std::fabs(a1[0] - a0[0]) > 0.05f);
    ASSERT_TRUE(std::fabs((a1[0] - a0[0]) - (b1[0] - b0[0])) < 1e-4f);
    ASSERT_EQ(std::string("Moved 2 objects"), fb.status);
    ASSERT_EQ(size_t(2), v.selection().size());
    // The transform fields apply their change to every selected object.
    auto act = v.displayedTransform();
    std::array<float, 9> other{};
    int otherId = v.selected == cube ? sphere : cube;
    hg3_node_get_transform(s->doc(), otherId, other.data());
    act[1] += 1.0f;
    v.applyTransform(act);
    std::array<float, 9> other2{};
    hg3_node_get_transform(s->doc(), otherId, other2.data());
    ASSERT_TRUE(std::fabs(other2[1] - other[1] - 1.0f) < 1e-4f);
    // Duplicate copies the whole selection and selects the copies.
    v.duplicate();
    ASSERT_EQ(size_t(4), v.nodeIds().size());
    ASSERT_EQ(size_t(2), v.selection().size());
    ASSERT_TRUE(!v.isSelected(sphere) && !v.isSelected(cube));
    fb = v.deleteSelected();
    ASSERT_EQ(size_t(2), v.nodeIds().size());
    ASSERT_EQ(std::string("Deleted 2 objects"), fb.status);
    // Box selection on empty space: everything whose origin is inside the box.
    v.frameAll();
    v.mouseDown(MouseButton::Left, 1, 1, Mods());
    v.mouseMove(150, 100, Mods(), true);
    int r[4];
    ASSERT_TRUE(v.boxRect(r));
    v.mouseMove(299, 199, Mods(), true);
    v.mouseUp(299, 199);
    ASSERT_EQ(size_t(2), v.selection().size());
    ASSERT_TRUE(!v.boxRect(r));
    v.selectAll();
    ASSERT_EQ(size_t(2), v.selection().size());
    // Right click (no drag) asks for the item menu; the object under the cursor joins the selection.
    v.select(0);
    ASSERT_TRUE(screen(cube, cx, cy));
    v.mouseDown(MouseButton::Right, static_cast<int>(cx), static_cast<int>(cy), Mods());
    v.mouseMove(static_cast<int>(cx) + 1, static_cast<int>(cy), Mods(), true);  // jitter is still a click
    fb = v.mouseUp(static_cast<int>(cx) + 1, static_cast<int>(cy));
    ASSERT_TRUE(fb.contextMenu);
    ASSERT_EQ(cube, v.contextNode());
    ASSERT_EQ(cube, v.selected);
    // Right click on empty space: menu without changing the selection.
    v.mouseDown(MouseButton::Right, 2, 2, Mods());
    fb = v.mouseUp(2, 2);
    ASSERT_TRUE(fb.contextMenu);
    ASSERT_EQ(0, v.contextNode());
    ASSERT_EQ(cube, v.selected);
    // Right drag orbits instead.
    float c0[10], c1[10];
    hg3_camera_get(s->doc(), c0);
    v.mouseDown(MouseButton::Right, 100, 100, Mods());
    v.mouseMove(140, 110, Mods(), true);
    fb = v.mouseUp(140, 110);
    hg3_camera_get(s->doc(), c1);
    ASSERT_TRUE(!fb.contextMenu);
    ASSERT_TRUE(std::fabs(c0[0] - c1[0]) + std::fabs(c0[2] - c1[2]) > 1e-3f);
    // Grid location under the cursor: project a known ground point and hover it.
    float g[3] = {1.0f, 0.0f, -0.5f}, gp[2];
    ASSERT_TRUE(hg3_project(s->doc(), 0, g, 300, 200, gp) > 0);
    fb = v.mouseMove(static_cast<int>(std::lround(gp[0])), static_cast<int>(std::lround(gp[1])), Mods(), false);
    ASSERT_TRUE(fb.overlay && !fb.render);  // the readout repaints without re-rendering the scene
    float gx, gz;
    ASSERT_TRUE(v.hoverGrid(gx, gz));
    ASSERT_TRUE(std::fabs(gx - 1.0f) < 0.1f && std::fabs(gz + 0.5f) < 0.1f);
    ASSERT_EQ(std::string("X "), v.locationText().substr(0, 2));
    v.mouseLeave();
    ASSERT_EQ(std::string(), v.locationText());
    delete s;
    return true;
}

bool App_Canvas2DMultiSelectAndContextMenu() {
    Session* s = Session::createNew(HG_DOC_2D);
    Canvas2DEditor e(*s);
    e.resize(640, 400);
    e.fit();
    auto drag = [&](int x0, int y0, int x1, int y1, Mods m = Mods()) {
        e.mouseDown(MouseButton::Left, x0, y0, m);
        e.mouseMove(x1, y1, true);
        return e.mouseUp(x1, y1);
    };
    e.setTool(Canvas2DEditor::Tool::Rectangle);
    drag(60, 60, 120, 110);
    int r1 = e.selected;
    drag(300, 200, 360, 260);
    int r2 = e.selected;
    drag(450, 60, 500, 100);
    int r3 = e.selected;
    ASSERT_TRUE(r1 > 0 && r2 > 0 && r3 > 0);
    e.setTool(Canvas2DEditor::Tool::Select);
    Mods shift, ctrl;
    shift.shift = true;
    ctrl.ctrl = true;
    // Click, then Shift+click adds; Shift+click again removes.
    drag(90, 85, 90, 85);
    ASSERT_EQ(size_t(1), e.selection().size());
    drag(330, 230, 330, 230, shift);
    ASSERT_EQ(size_t(2), e.selection().size());
    ASSERT_EQ(std::string("2 shapes selected"), e.selectionLabel());
    drag(330, 230, 330, 230, shift);
    ASSERT_EQ(size_t(1), e.selection().size());
    // Box selection touches shapes; Ctrl+box adds.
    drag(40, 40, 200, 150);
    ASSERT_EQ(size_t(1), e.selection().size());
    ASSERT_TRUE(e.isSelected(r1));
    drag(280, 180, 620, 280, ctrl);
    ASSERT_EQ(size_t(2), e.selection().size());
    ASSERT_TRUE(e.isSelected(r1) && e.isSelected(r2) && !e.isSelected(r3));
    float box[4];
    ASSERT_TRUE(e.selectionBox(box));
    ASSERT_TRUE(box[0] < 70 && box[2] > 350);  // union of both shapes
    // Moving one moves both; nudge and delete act on both.
    std::array<float, 5> t1{}, t2{};
    drag(90, 85, 110, 95);
    hg2_shape_get_transform(s->doc(), r1, t1.data());
    hg2_shape_get_transform(s->doc(), r2, t2.data());
    ASSERT_TRUE(t1[0] > 1 && std::fabs(t1[0] - t2[0]) < 1e-3f);
    e.nudge(1, 0, 10);
    hg2_shape_get_transform(s->doc(), r2, t2.data());
    ASSERT_TRUE(std::fabs(t2[0] - t1[0] - 10) < 1e-3f);
    // Right click on the third shape: menu, and it becomes the selection.
    e.mouseDown(MouseButton::Right, 475, 80, Mods());
    Feedback fb = e.mouseUp(475, 80);
    ASSERT_TRUE(fb.contextMenu);
    ASSERT_EQ(r3, e.contextShape());
    ASSERT_EQ(size_t(1), e.selection().size());
    // Right drag pans (no menu).
    float px0 = e.panX;
    e.mouseDown(MouseButton::Right, 300, 300, Mods());
    e.mouseMove(340, 300, true);
    fb = e.mouseUp(340, 300);
    ASSERT_TRUE(!fb.contextMenu && e.panX != px0);
    e.selectAll();
    ASSERT_EQ(size_t(3), e.selection().size());
    fb = e.deleteSelected();
    ASSERT_EQ(0, hg2_shape_count(s->doc()));
    ASSERT_EQ(std::string("Deleted 3 shapes"), fb.status);
    // Canvas location readout.
    e.setZoom(1.0f, 0, 0);  // 1 screen pixel = 1 canvas pixel
    int hx = static_cast<int>(std::lround(e.panX + 100)), hy = static_cast<int>(std::lround(e.panY + 50));
    e.mouseMove(hx, hy, false);
    auto cp = e.toCanvas(static_cast<float>(hx), static_cast<float>(hy));
    ASSERT_TRUE(std::fabs(cp.first - 100) <= 0.5f && std::fabs(cp.second - 50) <= 0.5f);
    ASSERT_EQ(std::string("X 100  Y 50"), e.locationText());
    e.mouseLeave();
    ASSERT_EQ(std::string(), e.locationText());
    delete s;
    return true;
}

bool App_Canvas2DToolsLayersAndKeys() {
    Session* s = Session::createNew(HG_DOC_ANIM2D);
    Canvas2DEditor e(*s);
    e.resize(640, 400);
    e.fit();
    ASSERT_TRUE(e.zoom > 0.3f && e.zoom < 0.6f);
    auto drag = [&](Canvas2DEditor::Tool t, int x0, int y0, int x1, int y1) {
        e.setTool(t);
        e.mouseDown(MouseButton::Left, x0, y0, Mods());
        e.mouseMove((x0 + x1) / 2, (y0 + y1) / 2, true);
        e.mouseMove(x1, y1, true);
        return e.mouseUp(x1, y1);
    };
    Feedback fb = drag(Canvas2DEditor::Tool::Rectangle, 100, 100, 200, 160);
    int rect = e.selected;
    ASSERT_TRUE(rect > 0);
    ASSERT_EQ(std::string("Added Rectangle"), fb.status);
    drag(Canvas2DEditor::Tool::Pen, 100, 250, 300, 270);
    int info[3];
    hg2_shape_get_info(s->doc(), e.selected, info);
    ASSERT_EQ(HG_SHAPE_POLYLINE, info[0]);
    // Selecting the open stroke must not switch the fill off for later shapes.
    e.syncStyleFromSelection();
    ASSERT_TRUE(!e.noFill);
    // Select + move.
    e.setTool(Canvas2DEditor::Tool::Select);
    e.mouseDown(MouseButton::Left, 150, 130, Mods());
    ASSERT_EQ(rect, e.selected);
    e.mouseMove(170, 130, true);
    e.mouseUp(170, 130);
    ASSERT_TRUE(e.displayedTransform()[0] > 0);
    float box[4];
    ASSERT_TRUE(e.selectionBox(box));
    // Polygon tool.
    e.setTool(Canvas2DEditor::Tool::Polygon);
    for (auto p : {std::make_pair(400, 100), std::make_pair(500, 100), std::make_pair(450, 200)}) {
        e.mouseDown(MouseButton::Left, p.first, p.second, Mods());
        e.mouseUp(p.first, p.second);
    }
    ASSERT_EQ(Canvas2DEditor::Preview::PolygonInProgress, e.preview().kind);
    fb = e.doubleClick();
    ASSERT_EQ(std::string("Added polygon"), fb.status);
    // Keys with auto-key.
    e.selected = rect;
    s->frame = 0;
    e.keySelected(0);
    s->frame = 12;
    auto t = e.displayedTransform();
    t[2] = 90;
    e.applyTransform(t);
    ASSERT_EQ(static_cast<size_t>(2), e.keyFrames().size());
    // Layers: locked layers refuse new shapes.
    e.addLayer();
    ASSERT_EQ(static_cast<size_t>(2), e.layers().size());
    e.toggleLayerLock();
    e.setTool(Canvas2DEditor::Tool::Ellipse);
    fb = e.mouseDown(MouseButton::Left, 300, 300, Mods());
    ASSERT_TRUE(fb.status.find("locked") != std::string::npos);
    int shapesBefore = hg2_shape_count(s->doc());
    e.mouseMove(350, 350, true);
    e.mouseUp(350, 350);
    ASSERT_EQ(shapesBefore, hg2_shape_count(s->doc()));
    e.deleteLayer();
    ASSERT_EQ(static_cast<size_t>(1), e.layers().size());
    // Pan with the right button, wheel zoom keeps the point under the cursor.
    auto before = e.toCanvas(320, 200);
    e.wheel(320, 200, 2);
    auto after = e.toCanvas(320, 200);
    ASSERT_TRUE(std::fabs(before.first - after.first) < 1e-2f);
    ASSERT_TRUE(e.setCanvasSize(800, 600).dirty);
    std::vector<uint8_t> px;
    e.render(px);
    ASSERT_EQ(static_cast<size_t>(640 * 400 * 4), px.size());
    delete s;
    return true;
}

bool App_TimelinePlayback() {
    Session* s = Session::createNew(HG_DOC_ANIM2D);
    TimelineModel t(*s);
    ASSERT_TRUE(t.setRange(10, 0, 9));
    ASSERT_TRUE(!t.setRange(10, 5, 1));  // invalid range rejected
    t.setFrame(0);
    t.togglePlay(100.0);
    ASSERT_TRUE(t.tick(100.35));  // 3.5 frames at 10 fps
    ASSERT_EQ(3, t.frame());
    t.tick(101.25);               // wraps around (loop)
    ASSERT_TRUE(t.frame() >= 0 && t.frame() <= 9);
    t.loop = false;
    t.tick(110.0);
    ASSERT_EQ(9, t.frame());
    ASSERT_TRUE(!t.playing());
    std::vector<float> keys = {0, 4, 8};
    t.setFrame(5);
    ASSERT_EQ(4, t.prevKey(keys));
    ASSERT_EQ(8, t.nextKey(keys));
    ASSERT_EQ(7, t.frameForX(t.xForFrame(7, 500), 500));
    ASSERT_TRUE(t.tickStep(40) > 1);
    delete s;
    return true;
}

bool App_SessionSaveOpenAndDisplayName() {
    LocaleFixture fx;
    Session* s = Session::createNew(HG_DOC_3D);
    ASSERT_EQ(std::string("Untitled.habab"), s->displayName());
    s->pushUndo();
    ASSERT_EQ(std::string("*Untitled.habab"), s->displayName());
    std::string dir = tmpDir("session");
    std::string path = (fs::u8path(dir) / "\xE6\x97\xA5\xE6\x9C\xAC.habab").u8string();  // 日本.habab (UTF-8 path)
    std::string err;
    ASSERT_TRUE(s->save(path, err));
    ASSERT_TRUE(!s->dirty);
    Session* o = Session::open(path, err);
    ASSERT_TRUE(o != nullptr);
    ASSERT_EQ(std::string("3D"), o->typeName());
    ASSERT_TRUE(Session::open((fs::u8path(dir) / "missing.habab").u8string(), err) == nullptr);
    ASSERT_TRUE(!err.empty());
    setLanguage("de");
    Session* n = Session::createNew(HG_DOC_2D);
    ASSERT_EQ(std::string("Unbenannt.habab"), n->displayName());
    delete n;
    delete o;
    delete s;
    { std::error_code ec; fs::remove_all(fs::u8path(dir), ec); }
    return true;
}

bool App_CryptoMatchesStandards() {
    ASSERT_EQ(std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"), Crypto::toHex(Crypto::sha256("abc")));
    ASSERT_EQ(std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"), Crypto::toHex(Crypto::sha256("")));
    ASSERT_EQ(std::string("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"),
              Crypto::toHex(Crypto::sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")));
    // RFC 7636 appendix B: S256 code challenge.
    ASSERT_EQ(std::string("E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM"),
              Crypto::base64UrlEncode(Crypto::sha256("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk")));
    ASSERT_EQ(std::string("Zm9vYg"), Crypto::base64UrlEncode("foob"));
    return true;
}

bool App_HelpTopicsInEveryLanguage() {
    LocaleFixture fx;
    setHelpDirectory((fs::u8path(root()) / "src" / "p" / "help").u8string());
    std::vector<HelpTopic> english = helpTopics("en");
    ASSERT_TRUE(english.size() >= 8);
    ASSERT_TRUE(findHelpTopic(english, helpShortcutsTopic()) >= 0);
    ASSERT_TRUE(findHelpTopic(english, helpGraphicsTopic()) >= 0);
    auto dots = [](std::string s) {  // menus say "...", the help text "…"
        for (size_t i; (i = s.find("...")) != std::string::npos;) s.replace(i, 3, "\xE2\x80\xA6");
        return s;
    };
    for (const auto& lang : languages()) {
        std::vector<HelpTopic> topics = helpTopics(lang.code);
        ASSERT_EQ(english.size(), topics.size());
        for (size_t i = 0; i < topics.size(); ++i) {
            ASSERT_EQ(english[i].id, topics[i].id);  // same topics, same order
            ASSERT_TRUE(!topics[i].title.empty() && !topics[i].body.empty());
        }
        if (std::string(lang.code) != "en") ASSERT_TRUE(topics[0].title != english[0].title);  // really translated
        // The help names the menu items the way the translated menus do.
        setLanguage(lang.code);
        const std::string& intro = topics[findHelpTopic(topics, "getting_started")].body;
        ASSERT_TRUE(intro.find(dots(tr("Help Contents..."))) != std::string::npos);
        ASSERT_TRUE(intro.find(tr("Keyboard Shortcuts")) != std::string::npos);
        ASSERT_TRUE(topics[findHelpTopic(topics, helpShortcutsTopic())].body.find("F1") != std::string::npos);
    }
    setLanguage("en");
    return true;
}

bool App_HelpSearchAndFallback() {
    LocaleFixture fx;
    std::string dir = tmpDir("help");
    std::ofstream(fs::u8path(dir) / "en.json") << R"({"topics": [
        {"id": "a", "title": "Drawing", "body": "## Tools\nPick the Pen tool."},
        {"id": "b", "title": "Sculpting", "body": "Drag with a brush."}]})";
    std::ofstream(fs::u8path(dir) / "es.json") << R"({"topics": [{"id": "b", "title": "Escultura", "body": "Arrastre con un pincel."}]})";
    std::ofstream(fs::u8path(dir) / "fr.json") << "not json";
    setHelpDirectory(dir);
    auto es = helpTopics("es");
    ASSERT_EQ(size_t(2), es.size());  // the missing translation falls back to English
    ASSERT_EQ(std::string("Escultura"), es[0].title);
    ASSERT_EQ(std::string("Drawing"), es[1].title);
    ASSERT_EQ(size_t(2), helpTopics("fr").size());  // unreadable catalog: English
    ASSERT_EQ(std::string("Drawing"), helpTopics("de")[0].title);  // missing file: English
    auto en = helpTopics("en");
    ASSERT_EQ(size_t(2), searchHelp(en, "").size());
    ASSERT_EQ(size_t(2), searchHelp(en, "  ").size());
    auto hits = searchHelp(en, "PEN tools");  // every word, any case, title or body
    ASSERT_EQ(size_t(1), hits.size());
    ASSERT_EQ(size_t(0), hits[0]);
    ASSERT_EQ(size_t(1), searchHelp(en, "sculpting").size());
    ASSERT_TRUE(searchHelp(en, "pen brush").empty());
    ASSERT_EQ(-1, findHelpTopic(en, "zz"));
    setHelpDirectory((fs::u8path(root()) / "src" / "p" / "help").u8string());
    std::error_code ec;
    fs::remove_all(fs::u8path(dir), ec);
    return true;
}

bool App_Canvas2DStyleLayersOrderAndKeys() {
    Session* s = Session::createNew(HG_DOC_ANIM2D);
    Canvas2DEditor e(*s);
    e.resize(640, 400);
    e.fit();
    auto drag = [&](Canvas2DEditor::Tool t, int x0, int y0, int x1, int y1) {
        e.setTool(t);
        e.mouseDown(MouseButton::Left, x0, y0, Mods());
        e.mouseMove(x1, y1, true);
        return e.mouseUp(x1, y1);
    };
    drag(Canvas2DEditor::Tool::Rectangle, 100, 100, 200, 160);
    int a = e.selected;
    drag(Canvas2DEditor::Tool::Ellipse, 250, 100, 330, 180);
    int b = e.selected;
    ASSERT_TRUE(a > 0 && b > 0 && a != b);

    // Toolbar style -> selection (both shapes).
    e.setSelection({a, b}, a);
    e.fill = {0.1f, 0.2f, 0.3f, 1.0f};
    e.strokeWidth = 7;
    e.opacity = 0.5f;
    Feedback fb = e.applyStyleToSelection();
    ASSERT_TRUE(fb.render && fb.dirty);
    float st[10];
    hg2_shape_get_style(s->doc(), b, st);
    ASSERT_TRUE(std::fabs(st[0] - 0.1f) < 1e-5f && std::fabs(st[8] - 7) < 1e-5f && std::fabs(st[9] - 0.5f) < 1e-5f);
    e.noFill = true;
    e.applyStyleToSelection();
    hg2_shape_get_style(s->doc(), a, st);
    ASSERT_TRUE(st[3] == 0);  // no fill: transparent

    // Paint order: raise the bottom shape above the other.
    auto order = [&] {
        std::vector<int> ids;
        for (int i = 0; i < hg2_shape_count(s->doc()); ++i) ids.push_back(hg2_shape_id_at(s->doc(), i));
        return ids;
    };
    ASSERT_TRUE(order().front() == a);
    e.select(a);
    e.reorder(+1);
    ASSERT_TRUE(order().back() == a);
    e.reorder(-1);
    ASSERT_TRUE(order().front() == a);

    // Duplicate and delete the selection.
    int count = hg2_shape_count(s->doc());
    e.setSelection({a, b}, a);
    e.duplicate();
    ASSERT_EQ(count + 2, hg2_shape_count(s->doc()));
    ASSERT_EQ(size_t(2), e.selection().size());
    ASSERT_TRUE(!e.isSelected(a));  // the copies are selected
    e.deleteSelected();
    ASSERT_EQ(count, hg2_shape_count(s->doc()));

    // Layers: rename, hide (then drawing is refused), show.
    e.renameLayer("Ink");
    ASSERT_EQ(std::string("Ink"), e.layerName(e.activeLayer));
    fb = e.toggleLayerVisible();
    ASSERT_TRUE(fb.render);
    ASSERT_TRUE(!e.layers().back().visible || !e.layers().front().visible);
    int before = hg2_shape_count(s->doc());
    drag(Canvas2DEditor::Tool::Rectangle, 400, 250, 450, 300);
    ASSERT_EQ(before, hg2_shape_count(s->doc()));  // hidden layer: nothing drawn
    e.toggleLayerVisible();

    // Canvas background.
    e.setBackground(0.9f, 0.8f, 0.7f);
    auto info = e.canvasInfo();
    ASSERT_TRUE(std::fabs(info[2] - 0.9f) < 1e-5f && std::fabs(info[4] - 0.7f) < 1e-5f);

    // Keys: set at frame 5, delete again.
    e.select(b);
    e.keySelected(5);
    ASSERT_TRUE(!e.keyFrames().empty());
    fb = e.deleteKey(5);
    ASSERT_TRUE(fb.dirty);
    ASSERT_TRUE(e.keyFrames().empty());
    e.deleteKey(5);  // nothing there any more
    delete s;
    return true;
}

bool App_Viewport3DToolsMaterialsAndKeys() {
    Session* s = Session::createNew(HG_DOC_ANIM3D);
    Viewport3D v(*s);
    v.resize(320, 240);
    ASSERT_EQ(size_t(7), Viewport3D::primitiveNames().size());
    v.addPrimitive(HG_PRIM_UVSPHERE);
    int id = v.selected;
    ASSERT_TRUE(id > 0);

    // Material colour applies to the selection.
    Feedback fb = v.setMaterialColor(0.2f, 0.4f, 0.6f);
    ASSERT_TRUE(fb.render && fb.dirty);
    auto m = v.material();
    ASSERT_TRUE(std::fabs(m[0] - 0.2f) < 1e-5f && std::fabs(m[2] - 0.6f) < 1e-5f);

    // Smooth keeps the topology; subdivision estimate is four times the triangles.
    auto stats = v.meshStats();
    ASSERT_EQ(stats.second * 4, v.subdivideResultTriangles());
    v.smooth();
    ASSERT_TRUE(stats == v.meshStats());

    // Visibility toggles for the selection.
    v.toggleVisible();
    ASSERT_TRUE(!v.nodeVisible(id));
    v.toggleVisible();
    ASSERT_TRUE(v.nodeVisible(id));

    // Camera: frame the selection, zoom with the wheel.
    float cam[10], after[10];
    hg3_camera_get(s->doc(), cam);
    v.frameSelected();
    v.wheel(3);
    hg3_camera_get(s->doc(), after);
    float d0 = std::hypot(cam[0] - cam[3], cam[1] - cam[4], cam[2] - cam[5]);
    float d1 = std::hypot(after[0] - after[3], after[1] - after[4], after[2] - after[5]);
    ASSERT_TRUE(d1 < d0);
    v.wheel(-3);

    // Sculpt brush size.
    v.setMode(Viewport3D::Mode::Sculpt);
    int r0 = v.brushRadiusPx;
    v.resizeBrush(1.5f);
    ASSERT_TRUE(v.brushRadiusPx > r0);
    v.resizeBrush(0.01f);
    ASSERT_TRUE(v.brushRadiusPx >= 1);
    v.setMode(Viewport3D::Mode::Object);

    // Keys.
    v.keySelected(3);
    ASSERT_TRUE(!v.keyFrames().empty());
    fb = v.deleteKey(3);
    ASSERT_TRUE(fb.dirty);
    ASSERT_TRUE(v.keyFrames().empty());
    delete s;
    return true;
}

struct AppTestRegistrar {
    AppTestRegistrar() {
        add_test_case("App_DefaultFolders", App_DefaultFolders);
        add_test_case("App_UnicodeRoundTrip", App_UnicodeRoundTrip);
        add_test_case("App_JsonParseAndQuote", App_JsonParseAndQuote);
        add_test_case("App_JsonEscapesAndErrors", App_JsonEscapesAndErrors);
        add_test_case("App_I18nUsesSharedCatalogs", App_I18nUsesSharedCatalogs);
        add_test_case("App_SystemLanguageDetection", App_SystemLanguageDetection);
        add_test_case("App_ThemesMatchPythonEditor", App_ThemesMatchPythonEditor);
        add_test_case("App_SettingsSharedFormat", App_SettingsSharedFormat);
        add_test_case("App_Viewport3DSelectMoveSculptUndo", App_Viewport3DSelectMoveSculptUndo);
        add_test_case("App_Viewport3DActionsAndAutoKey", App_Viewport3DActionsAndAutoKey);
        add_test_case("App_Canvas2DToolsLayersAndKeys", App_Canvas2DToolsLayersAndKeys);
        add_test_case("App_Viewport3DMultiSelectContextMenuAndGrid", App_Viewport3DMultiSelectContextMenuAndGrid);
        add_test_case("App_Canvas2DMultiSelectAndContextMenu", App_Canvas2DMultiSelectAndContextMenu);
        add_test_case("App_TimelinePlayback", App_TimelinePlayback);
        add_test_case("App_SessionSaveOpenAndDisplayName", App_SessionSaveOpenAndDisplayName);
        add_test_case("App_CryptoMatchesStandards", App_CryptoMatchesStandards);
        add_test_case("App_HelpTopicsInEveryLanguage", App_HelpTopicsInEveryLanguage);
        add_test_case("App_HelpSearchAndFallback", App_HelpSearchAndFallback);
        add_test_case("App_Canvas2DStyleLayersOrderAndKeys", App_Canvas2DStyleLayersOrderAndKeys);
        add_test_case("App_Viewport3DToolsMaterialsAndKeys", App_Viewport3DToolsMaterialsAndKeys);
    }
};
static AppTestRegistrar app_registrar_instance;
