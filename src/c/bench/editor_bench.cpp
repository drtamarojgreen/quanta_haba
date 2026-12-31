// editor_bench.cpp - in-process benchmark of the native C++ editor (X11) on a real display.
//
// Mirrors bench/bench_python_editor.py: the real editor views get the same synthetic event
// sequences, and after every event one iteration of the event loop runs (repaint of dirty
// windows, presented with MIT-SHM + XSync, then pending X events). Per-event wall times are
// printed as JSON. Usage: editor_bench DOCS_DIR [--viewport 960x600] [--steps 60]
#include "Views.h"
#include "I18n.h"
#include "Themes.h"
#include "habagfx_c.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

using namespace haba;
using namespace haba::ui;
namespace fs = std::filesystem;

namespace {

struct NullHost : Host {
    Window* w = nullptr;
    Window* mainWindow() override { return w; }
    void log(const std::string&) override {}
    void documentStateChanged() override {}
};

std::string stats(std::vector<double> t, const std::string& extra = "") {
    std::sort(t.begin(), t.end());
    double median = t.size() % 2 ? t[t.size() / 2] : (t[t.size() / 2 - 1] + t[t.size() / 2]) / 2;
    double mean = std::accumulate(t.begin(), t.end(), 0.0) / t.size();
    double p95 = t[std::min(t.size() - 1, static_cast<size_t>(t.size() * 0.95))];
    char buf[256];
    std::snprintf(buf, sizeof buf, "{\"median_ms\": %.3f, \"mean_ms\": %.3f, \"p95_ms\": %.3f, \"n\": %zu%s}", median, mean, p95,
                  t.size(), extra.c_str());
    return buf;
}

double nowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

Canvas* findViewport(Widget* w) {
    for (Widget* c : w->children())
        if (auto* cv = dynamic_cast<Canvas*>(c))
            if (cv->focusable) return cv;
    return nullptr;
}

Label* findStatus(Widget* w) {
    for (Widget* c : w->children())
        if (auto* l = dynamic_cast<Label*>(c))
            if (l->role == "status") return l;
    return nullptr;
}

class Bench {
public:
    Bench(int vw, int vh, int steps) : vw_(vw), vh_(vh), steps_(steps) {}

    // Runs fn(i) for warmup+steps iterations; one event-loop iteration (paint + present + X events) after each.
    std::vector<double> run(const std::function<void(int)>& fn, int steps, int warmup = 5) {
        std::vector<double> times;
        Application& app = Application::instance();
        for (int i = 0; i < warmup + steps; ++i) {
            double t0 = nowMs();
            fn(i);
            app.step(0);
            if (i >= warmup) times.push_back(nowMs() - t0);
        }
        return times;
    }

    // Creates a window whose editor viewport is exactly vw x vh (the editor fills the window, as in the app).
    template <class View>
    std::unique_ptr<Window> makeWindow(const std::function<View*(Window&)>& build, View*& view, Canvas*& viewport) {
        int w = 1320, h = 840;
        for (int attempt = 0; attempt < 2; ++attempt) {
            auto win = std::make_unique<Window>("cpp-bench", w, h);
            view = build(*win);
            view->setGeometry(0, 0, w, h);
            viewport = findViewport(view);
            int cw = viewport->width(), ch = viewport->height();
            if (cw == vw_ && ch == vh_) {
                win->show();
                for (int i = 0; i < 20; ++i) Application::instance().step(10);  // map + first frames
                return win;
            }
            w += vw_ - cw;
            h += vh_ - ch;
        }
        std::fprintf(stderr, "could not size the viewport to %dx%d\n", vw_, vh_);
        std::exit(2);
    }

    std::string bench3d(const std::string& path) {
        std::string err;
        std::unique_ptr<Session> s(Session::open(path, err));
        if (!s) { std::fprintf(stderr, "%s: %s\n", path.c_str(), err.c_str()); std::exit(2); }
        NullHost host;
        Editor3DView* v = nullptr;
        Canvas* vp = nullptr;
        s.reset();
        auto win = makeWindow<Editor3DView>([&](Window& w) {  // may build twice while sizing: open per build
            host.w = &w;
            std::string e2;
            return new Editor3DView(w.root(), std::unique_ptr<Session>(Session::open(path, e2)), host);
        }, v, vp);
        Rect g = vp->globalRect();
        int cx = g.x + vw_ / 2, cy = g.y + vh_ / 2;
        Viewport3D& ctl = v->controller();  // triangle count of the mesh (selection restored afterwards)
        int keep = ctl.selected;
        if (!ctl.nodeIds().empty()) ctl.selected = ctl.nodeIds().front();
        auto st = ctl.meshStats();
        ctl.selected = keep;
        std::ostringstream out;
        out << "{\"triangles\": " << st.second;
        // Orbit: right-button drag, 4 px per event.
        win->onMouseDown(MouseButton::Right, cx, cy, Mods(), 1);
        out << ", \"orbit\": " << stats(run([&](int i) { win->onMouseMove(cx + 4 * (i + 1), cy, Mods(), true); }, steps_));
        win->onMouseUp(MouseButton::Right, cx + 4 * (steps_ + 5), cy, Mods());
        // Sculpt: Draw brush stroke across the sphere, 6 px per event.
        win->setFocusWidget(vp);
        win->onKey(KeyTab, Mods());  // Object -> Sculpt
        int x0 = cx - 150;
        win->onMouseDown(MouseButton::Left, x0, cy, Mods(), 1);
        auto sculpt = run([&](int i) { win->onMouseMove(x0 + 6 * (i + 1), cy + (i % 7) - 3, Mods(), true); }, 40);
        win->onMouseUp(MouseButton::Left, x0 + 246, cy, Mods());
        int dabs = 0;
        if (Label* l = findStatus(v)) {
            auto p = l->text().find('(');
            if (p != std::string::npos) dabs = std::atoi(l->text().c_str() + p + 1);
        }
        out << ", \"sculpt\": " << stats(sculpt, ", \"dabs\": " + std::to_string(dabs));
        // Re-render the viewport (timeline scrub / frame change equivalent).
        out << ", \"redraw\": " << stats(run([&](int) { v->requestRender(); }, 30));
        out << "}";
        return out.str();
    }

    std::string bench2d(const std::string& path) {
        std::string err;
        std::unique_ptr<Session> s(Session::open(path, err));
        if (!s) { std::fprintf(stderr, "%s: %s\n", path.c_str(), err.c_str()); std::exit(2); }
        int shapes = hg2_shape_count(s->doc());
        NullHost host;
        Editor2DView* v = nullptr;
        Canvas* vp = nullptr;
        s.reset();
        auto win = makeWindow<Editor2DView>([&](Window& w) {  // may build twice while sizing: open per build
            host.w = &w;
            std::string e2;
            return new Editor2DView(w.root(), std::unique_ptr<Session>(Session::open(path, e2)), host);
        }, v, vp);
        Rect g = vp->globalRect();
        int cx = g.x + vw_ / 2, cy = g.y + vh_ / 2;
        std::ostringstream out;
        out << "{\"shapes\": " << shapes;
        Mods shift;
        shift.shift = true;  // Shift + drag pans (as in the Python editor)
        win->onMouseDown(MouseButton::Left, cx, cy, shift, 1);
        out << ", \"pan\": " << stats(run([&](int i) { win->onMouseMove(cx + 4 * (i + 1), cy, shift, true); }, steps_));
        win->onMouseUp(MouseButton::Left, cx, cy, shift);
        out << ", \"zoom\": " << stats(run([&](int i) { win->onWheel(i % 2 == 0 ? 1 : -1, cx, cy, Mods()); }, 30));
        out << "}";
        return out.str();
    }

    std::string benchPresentation(const std::string& path, Window& win, PresentationView* p) {
        std::ifstream f(path, std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        std::string text = ss.str();
        p->setRawText(text);
        Application::instance().step(0);
        size_t lines = std::count(text.begin(), text.begin() + static_cast<long>(text.find("</content_layer>")), '\n') - 1;
        std::ostringstream out;
        out << "{\"content_lines\": " << lines;
        out << ", \"preview_rebuild\": " << stats(run([&](int) { p->updatePreview(); }, 10, 2));
        p->focusRaw();
        // Keystroke to screen (the preview rebuild is debounced by 250 ms in the C++ editor) ...
        out << ", \"keystroke\": " << stats(run([&](int) { win.onText("x"); }, 20, 2));
        // ... and keystroke including an immediate preview rebuild (what the Python editor does).
        out << ", \"keystroke_with_preview\": " << stats(run([&](int) {
            win.onText("x");
            p->updatePreview();
        }, 20, 2));
        out << "}";
        return out.str();
    }

private:
    int vw_, vh_, steps_;
};

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: editor_bench DOCS_DIR [--viewport WxH] [--steps N]\n");
        return 2;
    }
    std::string docs = argv[1];
    int vw = 960, vh = 600, steps = 60;
    for (int i = 2; i + 1 < argc; i += 2) {
        std::string a = argv[i];
        if (a == "--viewport") std::sscanf(argv[i + 1], "%dx%d", &vw, &vh);
        else if (a == "--steps") steps = std::atoi(argv[i + 1]);
    }
    const char* exe = "/proc/self/exe";
    std::error_code ec;
    fs::path dir = fs::read_symlink(exe, ec).parent_path();
    for (const auto& d : localeSearchPath(dir.u8string()))
        if (fs::exists(fs::u8path(d) / "es.json", ec)) { setLocaleDirectory(d); break; }
    setLanguage("en");
    setCurrentTheme("greenhouse");
    try {
        Platform::instance();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "editor_bench: %s\n", e.what());
        return 1;
    }
    Bench b(vw, vh, steps);
    std::vector<std::string> meshes;
    for (const auto& e : fs::directory_iterator(docs))
        if (e.path().filename().u8string().rfind("mesh_", 0) == 0) meshes.push_back(e.path().filename().u8string());
    std::sort(meshes.begin(), meshes.end());
    std::cout << "{\"editor\": \"cpp\", \"engine\": \"" << hg_version() << "\", \"threads\": " << hg_thread_count()
              << ", \"viewport\": [" << vw << ", " << vh << "], \"mesh\": {";
    for (size_t i = 0; i < meshes.size(); ++i)
        std::cout << (i ? ", " : "") << "\"" << meshes[i] << "\": " << b.bench3d((fs::path(docs) / meshes[i]).u8string()) << std::flush;
    std::cout << "}, \"canvas\": " << b.bench2d((fs::path(docs) / "canvas_800.habab").u8string());
    std::vector<std::string> pres;
    for (const auto& e : fs::directory_iterator(docs))
        if (e.path().filename().u8string().rfind("pres_", 0) == 0) pres.push_back(e.path().filename().u8string());
    std::sort(pres.begin(), pres.end(), [](const std::string& a, const std::string& b) {
        return a.size() != b.size() ? a.size() < b.size() : a < b;
    });
    Window win("cpp-bench", 1320, 840);
    NullHost host;
    host.w = &win;
    auto* pv = new PresentationView(win.root(), host);
    pv->setGeometry(0, 0, 1320, 840);
    win.show();
    for (int i = 0; i < 20; ++i) Application::instance().step(10);
    std::cout << ", \"presentation\": {";
    for (size_t i = 0; i < pres.size(); ++i)
        std::cout << (i ? ", " : "") << "\"" << pres[i] << "\": " << b.benchPresentation((fs::path(docs) / pres[i]).u8string(), win, pv);
    std::cout << "}}\n";
    return 0;
}
