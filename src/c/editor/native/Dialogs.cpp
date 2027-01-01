// Dialogs.cpp - File > New, Settings, Render Image / Animation, image viewer, text viewer and help (native toolkit).
#include "Views.h"
#include "Help.h"
#include "I18n.h"
#include "Themes.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <thread>

namespace haba {
namespace ui {

const std::vector<std::pair<const char*, const char*>> kDocumentKinds = {
    {"presentation", N_("Presentation")}, {"2d", N_("2D Graphics")}, {"3d", N_("3D Model")},
    {"anim2d", N_("2D Animation")}, {"anim3d", N_("3D Animation")}, {"text", N_("Large Text Document")},
};

namespace {
const char* kDescriptions[] = {
    N_("Structured .haba document: content, presentation, script and to-do layers."),
    N_("Vector drawing with layers, shapes, fills and strokes (.habab)."),
    N_("Modeling, sculpting and rendering of 3D scenes (.habab)."),
    N_("Keyframed 2D vector animation with onion skinning (.habab)."),
    N_("Keyframed 3D scene animation, ray-traced frame export (.habab)."),
    N_("Plain text of any size in the context editor, with spelling, find and replace."),
};

Button* addButton(Widget* parent, const std::string& text, int x, int y, int w, int h, std::function<void()> fn,
                  const std::string& role = "") {
    auto* b = new Button(parent, text, Button::Push, role);
    move(b, x, y, std::max(w, b->preferredWidth()), h);
    b->onClick = std::move(fn);
    return b;
}

Label* addLabel(Widget* parent, const std::string& text, int x, int y, int w, int h, const std::string& role = "") {
    auto* l = new Label(parent, text, role);
    move(l, x, y, w, h);
    return l;
}
}  // namespace

// ------------------------------------------------------------------ File > New
std::optional<std::string> askNewDocumentKind(Window* owner, const std::string& initial) {
    std::optional<std::string> result;
    int choice = 0;
    for (size_t i = 0; i < kDocumentKinds.size(); ++i) if (initial == kDocumentKinds[i].first) choice = static_cast<int>(i);
    Dialog d(owner, T("New Document"), 560, 440);
    addLabel(d.body(), T("What would you like to create?"), 16, 12, 528, 26, "heading");
    std::vector<Button*> radios;
    auto select = [&](int i) {
        choice = i;
        for (size_t k = 0; k < radios.size(); ++k) radios[k]->setChecked(static_cast<int>(k) == i);
    };
    auto accept = [&] { result = kDocumentKinds[choice].first; d.close(); };
    int y = 46;
    for (size_t i = 0; i < kDocumentKinds.size(); ++i) {
        auto* r = new Button(d.body(), T(kDocumentKinds[i].second), Button::Radio, "bold");
        move(r, 16, y, 520, 22);
        int idx = static_cast<int>(i);
        r->onClick = [&, idx] { select(idx); };
        radios.push_back(r);
        // Double-clicking the description creates the document directly.
        auto* desc = new Canvas(d.body());
        std::string text = T(kDescriptions[i]);
        desc->onPaint = [text](Painter& p) { p.text(0, 0, text, themeColor("secondary"), uiFont()); };
        desc->onMouseDown = [&, idx](const MouseEvent& e) {
            select(idx);
            if (e.clicks >= 2) accept();
            return true;
        };
        move(desc, 40, y + 24, 500, 20);
        y += 56;
        d.addShortcut('1' + idx, false, false, [&, idx] { select(idx); });
    }
    addButton(d.body(), T("Create"), 352, y + 8, 92, 30, accept, "accent");
    addButton(d.body(), T("Cancel"), 452, y + 8, 92, 30, [&] { d.close(); });
    d.setDefault(accept);
    select(choice);
    radios[choice]->setFocus();
    d.exec();
    return result;
}

// ------------------------------------------------------------------ Settings
void showSettingsDialog(Window* owner, const std::string& themeKey, const std::string& language,
                        std::function<void(const std::string&, const std::string&)> apply) {
    Dialog d(owner, T("Settings"), 440, 350);
    auto* g1 = new GroupBox(d.body(), T("Appearance"));
    move(g1, 12, 8, 416, 150);
    addLabel(d.body(), T("Colour theme"), 24, 38, 150, 20);
    std::vector<std::string> themeNames;
    int ti = 0;
    for (size_t i = 0; i < themes().size(); ++i) {
        themeNames.push_back(T(themes()[i].name));
        if (themeKey == themes()[i].key) ti = static_cast<int>(i);
    }
    auto* themeCombo = new ComboBox(d.body(), themeNames);
    themeCombo->setCurrent(ti);
    move(themeCombo, 180, 34, 236, 26);
    auto selectedTheme = [&]() { int i = themeCombo->current(); return std::string(themes()[i < 0 ? 0 : i].key); };
    // Mini mock-up of the editor in the selected theme.
    auto* preview = new Canvas(d.body());
    preview->onPaint = [&](Painter& p) {
        std::string k = selectedTheme();
        auto C = [&](const char* r) { return static_cast<Color>(color(k, r)); };
        int W = preview->width(), H = preview->height();
        FontSpec small = uiFont(-2);
        p.fill(Rect(0, 0, W, H), C("bg"));
        p.fill(Rect(0, 0, W, 16), C("menu_bg"));
        p.text(6, 1, T("File") + "   " + T("Edit") + "   " + T("View"), C("menu_fg"), small);
        p.fill(Rect(8, 24, 182, 42), C("border"));
        p.fill(Rect(9, 25, 180, 40), C("input_bg"));
        p.text(14, 27, "<content_layer>", C("input_fg"), small);
        p.fill(Rect(14, 46, 76, 8), C("select_bg"));
        p.text(202, 22, T("Outliner"), C("heading"), small);
        p.fill(Rect(202, 42, 60, 18), C("button_bg"));
        p.fill(Rect(268, 42, 84, 18), C("accent_bg"));
        p.textIn(Rect(268, 42, 84, 18), T("Render\xE2\x80\xA6"), C("accent_fg"), small, AlignCenter);
        p.fill(Rect(0, H - 8, W, 8), C("status_bg"));
        p.frame(Rect(0, 0, W, H), C("border"));
    };
    move(preview, 24, 70, 392, 76);
    themeCombo->onChange = [&](int) { preview->update(); };
    auto* g2 = new GroupBox(d.body(), T("Language"));
    move(g2, 12, 166, 416, 120);
    addLabel(d.body(), T("Interface language"), 24, 196, 150, 20);
    std::vector<std::string> langNames;
    int li = 0;
    for (size_t i = 0; i < languages().size(); ++i) {
        langNames.push_back(languages()[i].nativeName);
        if (language == languages()[i].code) li = static_cast<int>(i);
    }
    auto* langCombo = new ComboBox(d.body(), langNames);
    langCombo->setCurrent(li);
    move(langCombo, 180, 192, 236, 26);
    auto selectedLang = [&]() { int i = langCombo->current(); return std::string(languages()[i < 0 ? 0 : i].code); };
    auto* note = addLabel(d.body(), T("Changes apply immediately; open documents are kept."), 24, 228, 392, 44, "muted");
    note->wrap = true;
    auto ok = [&] {
        std::string t = selectedTheme(), l = selectedLang();
        d.close();
        apply(t, l);
    };
    addButton(d.body(), T("OK"), 148, 304, 88, 30, ok, "accent");
    addButton(d.body(), T("Apply"), 242, 304, 88, 30, [&] { apply(selectedTheme(), selectedLang()); });
    addButton(d.body(), T("Cancel"), 336, 304, 88, 30, [&] { d.close(); });
    d.setDefault(ok);
    themeCombo->setFocus();
    d.exec();
}

// ------------------------------------------------------------------ image viewer
void showImageViewer(Window* owner, std::vector<uint8_t> rgba, int w, int h, const std::string& title) {
    int factor = 1;
    while (w / factor > 1400 || h / factor > 860) ++factor;  // fit typical screens
    int vw = w / factor, vh = h / factor;
    int bw = std::max(vw + 12, 380);
    auto* win = new Dialog(owner, title, bw, vh + 56);
    auto pixels = std::make_shared<std::vector<uint8_t>>(std::move(rgba));
    auto* img = new Canvas(win->body());
    img->onPaint = [pixels, w, h, vw, vh](Painter& p) {
        // Checkerboard behind transparent pixels.
        for (int y = 0; y < vh; y += 8)
            for (int x = 0; x < vw; x += 8) p.fill(Rect(x, y, 8, 8), ((x / 8 + y / 8) & 1) ? 0xcccccc : 0xffffff);
        p.image(pixels->data(), w, h, Rect(0, 0, vw, vh));
    };
    move(img, (bw - vw) / 2, 6, vw, vh);
    std::string note = std::to_string(w) + "x" + std::to_string(h);
    if (factor > 1) note += " " + format(tr("(shown at 1/{factor})"), {{"factor", std::to_string(factor)}});
    addLabel(win->body(), note, 8, vh + 18, 200, 20);
    addButton(win->body(), T("Save PNG..."), bw - 220, vh + 14, 118, 30, [win, pixels, w, h] {
        auto path = saveFile(win, {{N_("PNG Image"), "*.png"}, {N_("All Files"), "*"}}, "png");
        if (!path) return;
        if (hg_write_png(path->c_str(), pixels->data(), w, h) == 0)
            message(win, "Saved", T("Image saved to") + "\n" + *path);
        else
            message(win, "Save Failed", lastEngineError(), Buttons::Ok, Icon::Error);
    });
    addButton(win->body(), T("Close"), bw - 94, vh + 14, 86, 30, [win] { win->onCloseRequest(); });
    keepModeless(win);  // modeless, like the Python editor
    win->onEscape = [win] { win->onCloseRequest(); };
    win->show();
}

// ------------------------------------------------------------------ background render jobs
namespace {
struct Job {
    HgDoc* clone = nullptr;
    std::thread worker;
    std::atomic<bool> done{false};
    int rc = 0;
    std::string error;
    std::vector<uint8_t> pixels;
    int w = 0, h = 0;
    ~Job() {
        if (worker.joinable()) {
            if (clone) hg_job_cancel(clone);
            worker.join();
        }
        if (clone) hg_doc_free(clone);
    }
};

// Progress / start / cancel plumbing shared by both render dialogs.
struct JobRunner {
    Dialog* dlg = nullptr;
    ProgressBar* progress = nullptr;
    Label* status = nullptr;
    Button *start = nullptr, *cancel = nullptr;
    std::unique_ptr<Job> job;
    int timer = 0;
    std::function<void(Job&)> finished;

    ~JobRunner() {
        if (timer) Application::instance().removeTimer(timer);
    }
    void run(Session& s, std::function<int(Job&)> work) {
        job = std::make_unique<Job>();
        job->clone = hg_doc_clone(s.doc());
        hg_job_reset(job->clone);
        start->setEnabled(false);
        cancel->setText(T("Cancel"));
        status->setText(T("Rendering..."));
        progress->setValue(0);
        Job* j = job.get();
        j->worker = std::thread([j, work] {
            j->rc = work(*j);
            if (j->rc < 0 && j->rc != -2) j->error = lastEngineError();
            j->done = true;
        });
        timer = Application::instance().addTimer(100, true, [this] { poll(); });
    }
    void poll() {
        if (!job) return;
        int d = 0, t = 0;
        hg_job_progress(job->clone, &d, &t);
        if (t > 0) {
            progress->setRange(t);
            progress->setValue(d);
            status->setText(format(tr("Rendering... {done}/{total}"), {{"done", std::to_string(d)}, {"total", std::to_string(t)}}));
        }
        if (!job->done) return;
        Application::instance().removeTimer(timer);
        timer = 0;
        job->worker.join();
        start->setEnabled(true);
        cancel->setText(T("Close"));
        std::unique_ptr<Job> j = std::move(job);
        if (j->rc == -2) status->setText(T("Cancelled"));
        else if (j->rc < 0) {
            status->setText(T("Failed"));
            message(dlg, "Render Failed", j->error, Buttons::Ok, Icon::Error);
        } else {
            finished(*j);
        }
    }
    // Cancel a running job (the dialog stays open), or close when idle.
    void cancelOrClose() {
        if (job && !job->done) {
            hg_job_cancel(job->clone);
            status->setText(T("Cancelling..."));
            return;
        }
        dlg->close();
    }
    void attach(Dialog& d, int x, int y, int w) {
        dlg = &d;
        progress = new ProgressBar(d.body());
        move(progress, x, y, w, 16);
        status = addLabel(d.body(), T("Ready"), x, y + 20, w, 20);
        d.canClose = [this] { cancelOrClose(); return false; };
        d.onEscape = [this] { cancelOrClose(); };
    }
};

LineEdit* numberField(Widget* parent, int value, int x, int y, int w) {
    auto* e = new LineEdit(parent, std::to_string(value));
    move(e, x, y, w, 24);
    return e;
}

int fieldValue(LineEdit* e, int def, int lo, int hi) {
    auto v = parseFloat(e->text());
    int x = v ? static_cast<int>(*v) : def;
    return std::max(lo, std::min(hi, x));
}
}  // namespace

void showRenderImageDialog(Window* owner, Session& s) {
    bool is3d = s.is3D();
    float frame = s.frame;
    Dialog d(owner, T("Render Image"), 400, is3d ? 336 : 196);
    JobRunner jr;
    LineEdit* fields[5] = {};
    Button* ground = nullptr;
    int y = 14;
    if (is3d) {
        const char* names[5] = {N_("Width"), N_("Height"), N_("Samples / pixel"), N_("Reflection bounces"), N_("AO samples")};
        int defs[5] = {960, 540, 16, 3, 4};
        for (int i = 0; i < 5; ++i) {
            addLabel(d.body(), T(names[i]), 16, y + 3, 190, 20);
            fields[i] = numberField(d.body(), defs[i], 220, y, 90);
            y += 30;
        }
        ground = new Button(d.body(), T("Ground plane with shadows"), Button::Check);
        ground->setChecked(true);
        move(ground, 16, y, 360, 22);
        y += 28;
        addLabel(d.body(),
                 format(tr("Frame {frame} - multithreaded BVH ray tracer ({threads} threads)"),
                        {{"frame", std::to_string(static_cast<int>(frame))}, {"threads", std::to_string(hg_thread_count())}}),
                 16, y, 370, 20, "secondary");
        y += 28;
    } else {
        float c[6];
        hg2_canvas_get(s.doc(), c);
        addLabel(d.body(),
                 format(tr("Canvas {width}x{height}, frame {frame}"),
                        {{"width", std::to_string(static_cast<int>(c[0]))}, {"height", std::to_string(static_cast<int>(c[1]))},
                         {"frame", std::to_string(static_cast<int>(frame))}}),
                 16, y, 370, 20);
        y += 30;
        addLabel(d.body(), T("Scale"), 16, y + 3, 120, 20);
        fields[0] = new LineEdit(d.body(), "1");
        move(fields[0], 140, y, 70, 24);
        y += 34;
    }
    jr.attach(d, 16, y, 368);
    y += 48;
    auto render = [&] {
        if (jr.job) return;
        if (is3d) {
            int w = fieldValue(fields[0], 960, 16, 8192), hh = fieldValue(fields[1], 540, 16, 8192);
            int spp = fieldValue(fields[2], 16, 1, 1024), bounces = fieldValue(fields[3], 3, 0, 16), ao = fieldValue(fields[4], 4, 0, 64);
            int gp = ground->checked() ? 1 : 0;
            jr.run(s, [=](Job& j) {
                j.w = w;
                j.h = hh;
                j.pixels.resize(static_cast<size_t>(w) * hh * 4);
                return hg3_raytrace(j.clone, frame, j.pixels.data(), w, hh, spp, bounces, ao, gp);
            });
        } else {
            float c[6];
            hg2_canvas_get(s.doc(), c);
            auto sc = parseFloat(fields[0]->text());
            float scale = std::max(0.1f, std::min(8.0f, sc ? *sc : 1.0f));
            int w = std::max(1, static_cast<int>(c[0] * scale)), hh = std::max(1, static_cast<int>(c[1] * scale));
            jr.run(s, [=](Job& j) {
                j.w = w;
                j.h = hh;
                j.pixels.resize(static_cast<size_t>(w) * hh * 4);
                float view[3] = {scale, 0, 0};
                return hg2_render(j.clone, frame, j.pixels.data(), w, hh, view, 0, 0, 1);
            });
        }
    };
    jr.start = addButton(d.body(), T("Render"), 196, y, 90, 30, render, "accent");
    jr.cancel = addButton(d.body(), T("Close"), 294, y, 90, 30, [&] { jr.cancelOrClose(); });
    jr.finished = [&jr, frame, owner](Job& j) {
        jr.status->setText(T("Done"));
        showImageViewer(owner, std::move(j.pixels), j.w, j.h,
                        format(tr("Render - frame {frame}"), {{"frame", std::to_string(static_cast<int>(frame))}}));
    };
    d.setDefault(render);
    d.exec();
}

void showRenderAnimationDialog(Window* owner, Session& s, Host& host) {
    float t[3] = {24, 0, 96};
    hg_time_get(s.doc(), t);
    bool is3d = s.is3D();
    const char* home = std::getenv("HOME");
    std::string defDir = (std::filesystem::u8path(home && *home ? home : ".") / "haba_render").u8string();
    Dialog d(owner, T("Render Animation"), 440, is3d ? 312 : 212);
    JobRunner jr;
    int y = 12;
    char fps[16];
    std::snprintf(fps, sizeof fps, "%g", static_cast<double>(t[0]));
    addLabel(d.body(),
             format(tr("Frames {start}-{end} at {fps} fps"),
                    {{"start", std::to_string(static_cast<int>(t[1]))}, {"end", std::to_string(static_cast<int>(t[2]))}, {"fps", fps}}),
             16, y, 400, 20);
    y += 28;
    addLabel(d.body(), T("Output folder"), 16, y + 3, 120, 20);
    auto* dir = new LineEdit(d.body(), defDir);
    move(dir, 140, y, 236, 24);
    addButton(d.body(), "...", 382, y, 42, 24, [&] {
        if (auto p = browseFolder(&d, dir->text())) dir->setText(*p);
    });
    y += 30;
    addLabel(d.body(), T("File prefix"), 16, y + 3, 120, 20);
    auto* prefix = new LineEdit(d.body(), "frame");
    move(prefix, 140, y, 120, 24);
    y += 32;
    LineEdit *wE = nullptr, *hE = nullptr, *spp = nullptr;
    Button* ray = nullptr;
    if (is3d) {
        addLabel(d.body(), T("Width"), 16, y + 3, 120, 20);
        wE = numberField(d.body(), 960, 140, y, 80);
        addLabel(d.body(), T("Height"), 240, y + 3, 70, 20);
        hE = numberField(d.body(), 540, 316, y, 80);
        y += 30;
        ray = new Button(d.body(), T("Ray traced (slower, shadows & reflections)"), Button::Check);
        move(ray, 16, y, 408, 22);
        y += 26;
        addLabel(d.body(), T("Samples"), 16, y + 3, 120, 20);
        spp = numberField(d.body(), 4, 140, y, 80);
        y += 32;
    }
    jr.attach(d, 16, y, 408);
    y += 46;
    std::string outDir;
    auto render = [&] {
        if (jr.job) return;
        outDir = dir->text();
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::u8path(outDir), ec);
        if (ec) { message(&d, "Render Animation", ec.message(), Buttons::Ok, Icon::Error); return; }
        std::string pre = prefix->text();
        if (pre.empty()) pre = "frame";
        int w = is3d ? fieldValue(wE, 960, 16, 8192) : 0, hh = is3d ? fieldValue(hE, 540, 16, 8192) : 0;
        int rt = is3d && ray->checked() ? 1 : 0, samples = is3d ? fieldValue(spp, 4, 1, 1024) : 1;
        std::string dd = outDir;
        jr.run(s, [=](Job& j) { return hg_render_sequence(j.clone, dd.c_str(), pre.c_str(), w, hh, rt, samples); });
    };
    jr.start = addButton(d.body(), T("Render"), 236, y, 90, 30, render, "accent");
    jr.cancel = addButton(d.body(), T("Close"), 334, y, 90, 30, [&] { jr.cancelOrClose(); });
    jr.finished = [&](Job& j) {
        std::string m = format(tr("Wrote {count} frame(s) to {path}"), {{"count", std::to_string(j.rc)}, {"path", outDir}});
        jr.status->setText(m);
        host.log(m);
    };
    d.setDefault(render);
    d.exec();
}

// ------------------------------------------------------------------ text window (git output)
void showTextWindow(Window* owner, const std::string& title, const std::string& body) {
    Dialog d(owner, title, 760, 480);
    auto* box = new TextEdit(d.body(), true);
    box->readOnly = true;
    box->setText(body);
    auto* close = new Button(d.body(), T("Close"));
    close->onClick = [&] { d.close(); };
    d.onLayout = [&] {
        move(box, 8, 8, d.width() - 16, d.height() - 56);
        move(close, d.width() - 100, d.height() - 40, 92, 30);
    };
    d.onLayout();
    close->setFocus();
    d.exec();
}

// ------------------------------------------------------------------ help
namespace {
// Help ▸ Help Contents…: topic list, search field and the wrapped topic text (modeless, one instance).
class HelpWindow : public Dialog {
public:
    explicit HelpWindow(Window* owner) : Dialog(owner, T("Help"), 880, 580) {
        setMinimumSize(560, 360);
        searchLabel_ = new Label(body(), T("Search"));
        search_ = new LineEdit(body());
        list_ = new ListBox(body());
        text_ = new TextEdit(body(), false);
        text_->readOnly = true;
        close_ = new Button(body(), T("Close"));
        close_->onClick = [this] { onCloseRequest(); };
        search_->onChange = [this] { filter(); };
        list_->onSelect = [this](int row) {
            if (row >= 0 && row < static_cast<int>(visible_.size())) showTopic(static_cast<int>(visible_[row]));
        };
        onEscape = [this] { onCloseRequest(); };
        onLayout = [this] { layoutHelp(); };
        reload();
    }

    // Reloads the topics (the language may have changed) and shows `id` (empty: keep the current one).
    void open(const std::string& id) {
        std::string keep = id.empty() && current_ >= 0 && current_ < static_cast<int>(topics_.size()) ? topics_[current_].id : id;
        reload();
        if (!id.empty() && !search_->text().empty()) { search_->setText(""); filter(); }
        int i = findHelpTopic(topics_, keep);
        select(i >= 0 ? i : (topics_.empty() ? -1 : 0));
        search_->setFocus();
    }

    std::string currentTopic() const {
        return current_ >= 0 && current_ < static_cast<int>(topics_.size()) ? topics_[current_].id : std::string();
    }
    std::vector<std::string> listedTitles() const { return list_->items(); }
    std::string shownText() const { return text_->text(); }
    void setQuery(const std::string& q) { search_->setText(q); filter(); }

private:
    void reload() {
        topics_ = helpTopics();
        setTitle(T("Help"));
        searchLabel_->setText(T("Search"));
        close_->setText(T("Close"));
        filter();
    }

    void layoutHelp() {
        const int m = 10, listW = std::min(290, std::max(200, width() * 3 / 10));
        move(searchLabel_, m, m, listW, 20);
        move(search_, m, m + 22, listW, 28);
        move(list_, m, m + 58, listW, height() - m - 58 - 50);
        move(text_, 2 * m + listW, m, width() - 3 * m - listW, height() - m - 50);
        move(close_, width() - 100, height() - 40, 90, 30);
        render();
    }

    void filter() {
        visible_ = searchHelp(topics_, search_->text());
        std::vector<std::string> titles;
        for (size_t i : visible_) titles.push_back(topics_[i].title);
        list_->setItems(titles);
        if (visible_.empty()) {
            current_ = -1;
            render();
            return;
        }
        auto it = std::find(visible_.begin(), visible_.end(), static_cast<size_t>(std::max(current_, 0)));
        select(static_cast<int>(it != visible_.end() && current_ >= 0 ? *it : visible_.front()));
    }

    void select(int topic) {
        current_ = topic;
        auto it = std::find(visible_.begin(), visible_.end(), static_cast<size_t>(std::max(topic, 0)));
        if (topic >= 0 && it != visible_.end()) list_->setCurrent(static_cast<int>(it - visible_.begin()));
        render();
    }

    void showTopic(int topic) {
        if (topic == current_) return;
        current_ = topic;
        render();
    }

    // Wraps the topic to the text width: the title and "## " subheadings are bold headings.
    void render() {
        std::vector<std::string> lines;
        std::vector<LineStyle> styles;
        Color heading = themeColor("heading"), fg = themeColor("input_fg");
        auto add = [&](const std::string& l, int size, bool bold, Color c) {
            lines.push_back(l);
            LineStyle st;
            st.custom = true;
            st.size = size;
            st.bold = bold;
            st.color = c;
            styles.push_back(st);
        };
        FontSpec body = uiFont();
        int wrapW = std::max(120, text_->width() - 40);
        if (current_ < 0 || current_ >= static_cast<int>(topics_.size())) {
            add(T("No matching topics"), 0, false, themeColor("muted"));
        } else {
            const HelpTopic& t = topics_[current_];
            FontSpec tf = uiFont(5, true);
            for (const auto& l : Painter::wrap(t.title, wrapW, tf)) add(l, tf.size, true, heading);
            std::string rest = t.body;
            size_t start = 0;
            while (start <= rest.size()) {
                size_t nl = rest.find('\n', start);
                std::string line = rest.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
                if (line.rfind("## ", 0) == 0) {
                    FontSpec hf = uiFont(2, true);
                    if (!lines.back().empty()) add("", 0, false, fg);
                    for (const auto& l : Painter::wrap(line.substr(3), wrapW, hf)) add(l, hf.size, true, heading);
                } else if (line.empty()) {
                    add("", 0, false, fg);
                } else {
                    bool bullet = line.rfind("\xE2\x80\xA2 ", 0) == 0;  // "• "
                    auto wrapped = Painter::wrap(line, wrapW - (bullet ? 16 : 0), body);
                    for (size_t k = 0; k < wrapped.size(); ++k) add((bullet && k ? "    " : "") + wrapped[k], 0, false, fg);
                }
                if (nl == std::string::npos) break;
                start = nl + 1;
            }
        }
        std::string joined;
        for (size_t i = 0; i < lines.size(); ++i) joined += (i ? "\n" : "") + lines[i];
        text_->setText(joined);
        text_->setLineStyles(std::move(styles));
    }

    std::vector<HelpTopic> topics_;
    std::vector<size_t> visible_;
    int current_ = -1;
    Label* searchLabel_;
    LineEdit* search_;
    ListBox* list_;
    TextEdit* text_;
    Button* close_;
};

HelpWindow* g_help = nullptr;

HelpWindow* liveHelp() {
    if (!g_help) return nullptr;
    const auto& all = Window::all();
    if (std::find(all.begin(), all.end(), static_cast<Window*>(g_help)) == all.end() || !g_help->isOpen()) g_help = nullptr;
    return g_help;
}
}  // namespace

void showHelp(Window* owner, const std::string& topicId) {
    HelpWindow* w = liveHelp();
    if (!w) {
        w = g_help = new HelpWindow(owner);
        keepModeless(w);
        w->show();
        w->onLayout();
    }
    w->open(topicId);
}

HelpState helpState() {
    HelpState s;
    if (HelpWindow* w = liveHelp()) {
        s.open = true;
        s.topic = w->currentTopic();
        s.titles = w->listedTitles();
        s.text = w->shownText();
    }
    return s;
}

void setHelpQuery(const std::string& query) {
    if (HelpWindow* w = liveHelp()) w->setQuery(query);
}


}  // namespace ui
}  // namespace haba
