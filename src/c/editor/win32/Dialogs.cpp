// Dialogs.cpp - File > New, Settings, Render Image / Animation, image viewer, text viewer, help.
#include "Views.h"
#include "Help.h"
#include <richedit.h>
#include "I18n.h"
#include "Themes.h"
#include <algorithm>
#include <atomic>
#include <filesystem>
#include <memory>
#include <thread>

namespace haba {
namespace ui {

HWND enterEdit(HWND parent, int id);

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
}  // namespace

// ------------------------------------------------------------------ File > New
std::optional<std::string> askNewDocumentKind(HWND owner, const std::string& initial) {
    std::optional<std::string> result;
    std::vector<HWND> radios;
    int choice = 0;
    for (size_t i = 0; i < kDocumentKinds.size(); ++i) if (initial == kDocumentKinds[i].first) choice = static_cast<int>(i);
    HWND dlg = createDialogWindow(owner, T("New Document"), 560, 436,
        [&](HWND h, UINT msg, WPARAM wp, LPARAM, LRESULT&) -> bool {
            if (msg == WM_COMMAND) {
                int id = LOWORD(wp);
                if (id >= 100 && id < 100 + static_cast<int>(radios.size())) {
                    choice = id - 100;
                    for (size_t i = 0; i < radios.size(); ++i) SendMessageW(radios[i], BM_SETCHECK, static_cast<int>(i) == choice, 0);
                    if (HIWORD(wp) == BN_DOUBLECLICKED) { result = kDocumentKinds[choice].first; DestroyWindow(h); }
                    return true;
                }
                if (id == IDOK) { result = kDocumentKinds[choice].first; DestroyWindow(h); return true; }
                if (id == IDCANCEL) { DestroyWindow(h); return true; }
            }
            if (msg == WM_KEYDOWN && wp >= '1' && wp <= '6') {
                SendMessageW(h, WM_COMMAND, 100 + static_cast<int>(wp - '1'), 0);
                return true;
            }
            return false;
        });
    move(label(dlg, T("What would you like to create?"), RoleHeading), 16, 12, 528, 26);
    int y = 46;
    for (size_t i = 0; i < kDocumentKinds.size(); ++i) {
        HWND r = CreateWindowExW(0, L"BUTTON", T(kDocumentKinds[i].second).c_str(),
                                 WS_CHILD | WS_VISIBLE | BS_RADIOBUTTON | BS_NOTIFY | WS_TABSTOP | (i == 0 ? WS_GROUP : 0),
                                 16, y, 520, 22, dlg, reinterpret_cast<HMENU>(static_cast<intptr_t>(100 + i)),
                                 GetModuleHandleW(nullptr), nullptr);
        SendMessageW(r, WM_SETFONT, reinterpret_cast<WPARAM>(theme().bold), TRUE);
        SendMessageW(r, BM_SETCHECK, static_cast<int>(i) == choice, 0);
        radios.push_back(r);
        move(label(dlg, T(kDescriptions[i]), RoleSecondary), 40, y + 22, 500, 20);
        y += 56;
    }
    move(button(dlg, IDOK, T("Create"), RoleAccent), 352, y + 8, 92, 30);
    move(button(dlg, IDCANCEL, T("Cancel")), 452, y + 8, 92, 30);
    SetFocus(radios[choice]);
    runModal(dlg, owner);
    return result;
}

// ------------------------------------------------------------------ Settings
void showSettingsDialog(HWND owner, const std::string& themeKey, const std::string& language,
                        std::function<void(const std::string&, const std::string&)> apply) {
    HWND themeCombo = nullptr, langCombo = nullptr, preview = nullptr;
    auto selectedTheme = [&]() {
        int i = static_cast<int>(SendMessageW(themeCombo, CB_GETCURSEL, 0, 0));
        return std::string(themes()[i < 0 ? 0 : i].key);
    };
    auto selectedLang = [&]() {
        int i = static_cast<int>(SendMessageW(langCombo, CB_GETCURSEL, 0, 0));
        return std::string(languages()[i < 0 ? 0 : i].code);
    };
    HWND dlg = createDialogWindow(owner, T("Settings"), 420, 330,
        [&](HWND h, UINT msg, WPARAM wp, LPARAM lp, LRESULT& res) -> bool {
            if (msg == WM_COMMAND) {
                int id = LOWORD(wp);
                if (id == 201 && HIWORD(wp) == CBN_SELCHANGE) { InvalidateRect(preview, nullptr, TRUE); return true; }
                if (id == IDOK || id == 300) {
                    std::string t = selectedTheme(), l = selectedLang();
                    if (id == IDOK) DestroyWindow(h);
                    apply(t, l);
                    return true;
                }
                if (id == IDCANCEL) { DestroyWindow(h); return true; }
            }
            if (msg == WM_DRAWITEM && reinterpret_cast<DRAWITEMSTRUCT*>(lp)->hwndItem == preview) {
                // Mini mock-up of the editor in the selected theme.
                auto* d = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
                std::string k = selectedTheme();
                auto C = [&](const char* r) { uint32_t v = color(k, r); return RGB((v >> 16) & 255, (v >> 8) & 255, v & 255); };
                HDC dc = d->hDC;
                RECT rc = d->rcItem;
                auto fill = [&](int l, int t, int r, int b, COLORREF c) {
                    HBRUSH br = CreateSolidBrush(c);
                    RECT x = {rc.left + l, rc.top + t, rc.left + r, rc.top + b};
                    FillRect(dc, &x, br);
                    DeleteObject(br);
                };
                fill(0, 0, rc.right, rc.bottom, C("bg"));
                fill(0, 0, rc.right, 16, C("menu_bg"));
                SetBkMode(dc, TRANSPARENT);
                SelectObject(dc, theme().small);
                SetTextColor(dc, C("menu_fg"));
                std::wstring menu = T("File") + L"   " + T("Edit") + L"   " + T("View");
                TextOutW(dc, rc.left + 6, rc.top + 2, menu.c_str(), static_cast<int>(menu.size()));
                fill(8, 24, 190, 66, C("border"));
                fill(9, 25, 189, 65, C("input_bg"));
                SetTextColor(dc, C("input_fg"));
                TextOutW(dc, rc.left + 14, rc.top + 28, L"<content_layer>", 15);
                fill(14, 46, 90, 54, C("select_bg"));
                SetTextColor(dc, C("heading"));
                std::wstring o = T("Outliner");
                TextOutW(dc, rc.left + 202, rc.top + 24, o.c_str(), static_cast<int>(o.size()));
                fill(202, 42, 262, 60, C("button_bg"));
                fill(268, 42, 340, 60, C("accent_bg"));
                SetTextColor(dc, C("accent_fg"));
                std::wstring r = T("Render…");
                TextOutW(dc, rc.left + 272, rc.top + 44, r.c_str(), static_cast<int>(r.size()));
                fill(0, rc.bottom - 8, rc.right, rc.bottom, C("status_bg"));
                res = TRUE;
                return true;
            }
            return false;
        });
    HWND g1 = groupbox(dlg, T("Appearance"));
    move(g1, 12, 8, 396, 146);
    move(label(dlg, T("Colour theme")), 24, 36, 140, 20);
    std::vector<std::wstring> themeNames;
    int ti = 0;
    for (size_t i = 0; i < themes().size(); ++i) {
        themeNames.push_back(T(themes()[i].name));
        if (themeKey == themes()[i].key) ti = static_cast<int>(i);
    }
    themeCombo = combo(dlg, 201, themeNames);
    SendMessageW(themeCombo, CB_SETCURSEL, ti, 0);
    move(themeCombo, 170, 32, 226, 200);
    preview = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_DISABLED, 24, 66, 372, 76, dlg,
                              reinterpret_cast<HMENU>(202), GetModuleHandleW(nullptr), nullptr);
    HWND g2 = groupbox(dlg, T("Language"));
    move(g2, 12, 162, 396, 110);
    move(label(dlg, T("Interface language")), 24, 190, 140, 20);
    std::vector<std::wstring> langNames;
    int li = 0;
    for (size_t i = 0; i < languages().size(); ++i) {
        langNames.push_back(W(languages()[i].nativeName));
        if (language == languages()[i].code) li = static_cast<int>(i);
    }
    langCombo = combo(dlg, 203, langNames);
    SendMessageW(langCombo, WM_SETFONT, reinterpret_cast<WPARAM>(theme().cjk), TRUE);  // native names (日本語)
    SendMessageW(langCombo, CB_SETCURSEL, li, 0);
    move(langCombo, 170, 186, 226, 200);
    move(label(dlg, T("Changes apply immediately; open documents are kept."), RoleMuted, SS_LEFT), 24, 222, 372, 40);
    move(button(dlg, IDOK, T("OK"), RoleAccent), 128, 288, 88, 30);
    move(button(dlg, 300, T("Apply")), 222, 288, 88, 30);
    move(button(dlg, IDCANCEL, T("Cancel")), 316, 288, 88, 30);
    runModal(dlg, owner);
}

// ------------------------------------------------------------------ image viewer
void showImageViewer(HWND owner, std::vector<uint8_t> rgba, int w, int h, const std::wstring& title) {
    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int factor = 1;
    while (w / factor > work.right - work.left - 120 || h / factor > work.bottom - work.top - 160) ++factor;
    int vw = w / factor, vh = h / factor;
    auto pixels = std::make_shared<std::vector<uint8_t>>(std::move(rgba));
    HWND dlg = createDialogWindow(owner, title, std::max(vw + 12, 360), vh + 54,
        [=](HWND hw, UINT msg, WPARAM wp, LPARAM, LRESULT&) -> bool {
            if (msg == WM_PAINT) {
                PAINTSTRUCT ps;
                HDC dc = BeginPaint(hw, &ps);
                blitRgba(dc, pixels->data(), w, h, 6, 6, vw, vh);
                EndPaint(hw, &ps);
                return true;
            }
            if (msg == WM_COMMAND && LOWORD(wp) == 10) {
                auto path = saveFile(hw, {{"PNG Image", L"*.png"}, {"All Files", L"*.*"}}, L"png");
                if (path) {
                    if (hg_write_png(path->c_str(), pixels->data(), w, h) == 0)
                        message(hw, "Saved", T("Image saved to") + L"\n" + W(*path), MB_OK | MB_ICONINFORMATION);
                    else
                        message(hw, "Save Failed", W(lastEngineError()), MB_OK | MB_ICONERROR);
                }
                return true;
            }
            if (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL) { DestroyWindow(hw); return true; }
            return false;
        });
    std::wstring note = std::to_wstring(w) + L"x" + std::to_wstring(h);
    if (factor > 1) note += L" " + W(format(tr("(shown at 1/{factor})"), {{"factor", std::to_string(factor)}}));
    int bw = std::max(vw + 12, 360);
    move(label(dlg, note), 8, vh + 18, 200, 20);
    move(button(dlg, 10, T("Save PNG...")), bw - 210, vh + 14, 110, 30);
    move(button(dlg, IDCANCEL, T("Close")), bw - 94, vh + 14, 86, 30);
    ShowWindow(dlg, SW_SHOW);  // modeless, like the Python editor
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

struct JobDialog {
    HWND dlg = nullptr, progress = nullptr, status = nullptr, start = nullptr, cancel = nullptr;
    std::unique_ptr<Job> job;
    std::function<void(Job&)> finished;

    void run(Session& s, std::function<int(Job&)> work) {
        job = std::make_unique<Job>();
        job->clone = hg_doc_clone(s.doc());
        hg_job_reset(job->clone);
        EnableWindow(start, FALSE);
        setText(cancel, T("Cancel"));
        setText(status, T("Rendering..."));
        Job* j = job.get();
        j->worker = std::thread([j, work] {
            j->rc = work(*j);
            if (j->rc < 0 && j->rc != -2) j->error = lastEngineError();
            j->done = true;
        });
        SetTimer(dlg, 1, 100, nullptr);
    }
    void poll() {
        if (!job) return;
        int d = 0, t = 0;
        hg_job_progress(job->clone, &d, &t);
        if (t > 0) {
            SendMessageW(progress, PBM_SETRANGE32, 0, t);
            SendMessageW(progress, PBM_SETPOS, d, 0);
            setText(status, W(format(tr("Rendering... {done}/{total}"), {{"done", std::to_string(d)}, {"total", std::to_string(t)}})));
        }
        if (!job->done) return;
        KillTimer(dlg, 1);
        job->worker.join();
        EnableWindow(start, TRUE);
        setText(cancel, T("Close"));
        if (job->rc == -2) setText(status, T("Cancelled"));
        else if (job->rc < 0) {
            setText(status, T("Failed"));
            message(dlg, "Render Failed", W(job->error), MB_OK | MB_ICONERROR);
        } else {
            finished(*job);
        }
        job.reset();
    }
    bool cancelOrClose() {
        if (job && !job->done) {
            hg_job_cancel(job->clone);
            setText(status, T("Cancelling..."));
            return false;
        }
        return true;
    }
};

HWND spin(HWND dlg, int id, int value) {
    HWND e = edit(dlg, id, ES_NUMBER);
    setText(e, std::to_wstring(value));
    return e;
}
int spinValue(HWND e, int def, int lo, int hi) {
    auto v = getFloat(e);
    int x = v ? static_cast<int>(*v) : def;
    return std::max(lo, std::min(hi, x));
}
}  // namespace

void showRenderImageDialog(HWND owner, Session& s) {
    auto jd = std::make_shared<JobDialog>();
    bool is3d = s.is3D();
    float frame = s.frame;
    HWND fields[6] = {};
    HWND ground = nullptr;
    jd->dlg = createDialogWindow(owner, T("Render Image"), 380, is3d ? 330 : 190,
        [jd, &s, is3d, frame, &fields, &ground, owner](HWND h, UINT msg, WPARAM wp, LPARAM, LRESULT&) -> bool {
            if (msg == WM_TIMER) { jd->poll(); return true; }
            if (msg == WM_COMMAND && LOWORD(wp) == IDOK) {
                if (is3d) {
                    int w = spinValue(fields[0], 960, 16, 8192), hh = spinValue(fields[1], 540, 16, 8192);
                    int spp = spinValue(fields[2], 16, 1, 1024), bounces = spinValue(fields[3], 3, 0, 16), ao = spinValue(fields[4], 4, 0, 64);
                    int gp = isChecked(ground) ? 1 : 0;
                    jd->run(s, [=](Job& j) {
                        j.w = w; j.h = hh;
                        j.pixels.resize(static_cast<size_t>(w) * hh * 4);
                        return hg3_raytrace(j.clone, frame, j.pixels.data(), w, hh, spp, bounces, ao, gp);
                    });
                } else {
                    float c[6];
                    hg2_canvas_get(s.doc(), c);
                    auto sc = getFloat(fields[0]);
                    float scale = std::max(0.1f, std::min(8.0f, sc ? *sc : 1.0f));
                    int w = std::max(1, static_cast<int>(c[0] * scale)), hh = std::max(1, static_cast<int>(c[1] * scale));
                    jd->run(s, [=](Job& j) {
                        j.w = w; j.h = hh;
                        j.pixels.resize(static_cast<size_t>(w) * hh * 4);
                        float view[3] = {scale, 0, 0};
                        return hg2_render(j.clone, frame, j.pixels.data(), w, hh, view, 0, 0, 1);
                    });
                }
                return true;
            }
            if ((msg == WM_COMMAND && LOWORD(wp) == IDCANCEL) || msg == WM_CLOSE) {
                if (jd->cancelOrClose()) DestroyWindow(h);
                return true;
            }
            if (msg == WM_DESTROY) { KillTimer(h, 1); jd->job.reset(); }
            (void)owner;
            return false;
        });
    HWND dlg = jd->dlg;
    int y = 14;
    if (is3d) {
        const char* names[5] = {"Width", "Height", "Samples / pixel", "Reflection bounces", "AO samples"};
        int defs[5] = {960, 540, 16, 3, 4};
        for (int i = 0; i < 5; ++i) {
            move(label(dlg, T(names[i])), 16, y + 4, 180, 20);
            fields[i] = spin(dlg, 100 + i, defs[i]);
            move(fields[i], 210, y, 90, 24);
            y += 30;
        }
        ground = checkbox(dlg, 110, T("Ground plane with shadows"));
        setChecked(ground, true);
        move(ground, 16, y, 340, 22);
        y += 28;
        move(label(dlg, W(format(tr("Frame {frame} - multithreaded BVH ray tracer ({threads} threads)"),
                                 {{"frame", std::to_string(static_cast<int>(frame))}, {"threads", std::to_string(hg_thread_count())}})),
                   RoleSecondary), 16, y, 350, 20);
        y += 28;
    } else {
        float c[6];
        hg2_canvas_get(s.doc(), c);
        move(label(dlg, W(format(tr("Canvas {width}x{height}, frame {frame}"),
                                 {{"width", std::to_string(static_cast<int>(c[0]))}, {"height", std::to_string(static_cast<int>(c[1]))},
                                  {"frame", std::to_string(static_cast<int>(frame))}}))), 16, y, 350, 20);
        y += 30;
        move(label(dlg, T("Scale")), 16, y + 4, 120, 20);
        fields[0] = edit(dlg, 100);
        setText(fields[0], L"1");
        move(fields[0], 140, y, 70, 24);
        y += 34;
    }
    jd->progress = CreateWindowExW(0, PROGRESS_CLASSW, L"", WS_CHILD | WS_VISIBLE, 16, y, 348, 16, dlg, nullptr, GetModuleHandleW(nullptr), nullptr);
    y += 20;
    jd->status = label(dlg, T("Ready"));
    move(jd->status, 16, y, 348, 20);
    y += 28;
    jd->start = button(dlg, IDOK, T("Render"), RoleAccent);
    move(jd->start, 180, y, 90, 30);
    jd->cancel = button(dlg, IDCANCEL, T("Close"));
    move(jd->cancel, 276, y, 90, 30);
    jd->finished = [jd, frame, owner](Job& j) {
        setText(jd->status, T("Done"));
        showImageViewer(owner, std::move(j.pixels), j.w, j.h,
                        W(format(tr("Render - frame {frame}"), {{"frame", std::to_string(static_cast<int>(frame))}})));
    };
    runModal(dlg, owner);
}

void showRenderAnimationDialog(HWND owner, Session& s, Host& host) {
    auto jd = std::make_shared<JobDialog>();
    float t[3] = {24, 0, 96};
    hg_time_get(s.doc(), t);
    bool is3d = s.is3D();
    HWND dir = nullptr, prefix = nullptr, wE = nullptr, hE = nullptr, ray = nullptr, spp = nullptr;
    std::string outDir;
    std::string home = (std::filesystem::path(_wgetenv(L"USERPROFILE") ? _wgetenv(L"USERPROFILE") : L".") / L"haba_render").u8string();
    jd->dlg = createDialogWindow(owner, T("Render Animation"), 420, is3d ? 300 : 200,
        [&, jd](HWND h, UINT msg, WPARAM wp, LPARAM, LRESULT&) -> bool {
            if (msg == WM_TIMER) { jd->poll(); return true; }
            if (msg == WM_COMMAND && LOWORD(wp) == 50) {
                if (auto d = browseFolder(h, U(text(dir)))) setText(dir, W(*d));
                return true;
            }
            if (msg == WM_COMMAND && LOWORD(wp) == IDOK) {
                outDir = U(text(dir));
                std::error_code ec;
                std::filesystem::create_directories(std::filesystem::u8path(outDir), ec);
                if (ec) { message(h, "Render Animation", W(ec.message()), MB_OK | MB_ICONERROR); return true; }
                std::string pre = U(text(prefix));
                if (pre.empty()) pre = "frame";
                int w = is3d ? spinValue(wE, 960, 16, 8192) : 0, hh = is3d ? spinValue(hE, 540, 16, 8192) : 0;
                int rt = is3d && isChecked(ray) ? 1 : 0, samples = is3d ? spinValue(spp, 4, 1, 1024) : 1;
                std::string d = outDir;
                jd->run(s, [=](Job& j) { return hg_render_sequence(j.clone, d.c_str(), pre.c_str(), w, hh, rt, samples); });
                return true;
            }
            if ((msg == WM_COMMAND && LOWORD(wp) == IDCANCEL) || msg == WM_CLOSE) {
                if (jd->cancelOrClose()) DestroyWindow(h);
                return true;
            }
            if (msg == WM_DESTROY) { KillTimer(h, 1); jd->job.reset(); }
            return false;
        });
    HWND dlg = jd->dlg;
    int y = 12;
    char fps[16];
    snprintf(fps, sizeof fps, "%g", static_cast<double>(t[0]));
    move(label(dlg, W(format(tr("Frames {start}-{end} at {fps} fps"),
                             {{"start", std::to_string(static_cast<int>(t[1]))}, {"end", std::to_string(static_cast<int>(t[2]))}, {"fps", fps}}))),
         16, y, 380, 20);
    y += 28;
    move(label(dlg, T("Output folder")), 16, y + 4, 120, 20);
    dir = edit(dlg, 40);
    setText(dir, W(home));
    move(dir, 140, y, 220, 24);
    move(button(dlg, 50, L"..."), 366, y, 40, 24);
    y += 30;
    move(label(dlg, T("File prefix")), 16, y + 4, 120, 20);
    prefix = edit(dlg, 41);
    setText(prefix, L"frame");
    move(prefix, 140, y, 120, 24);
    y += 32;
    if (is3d) {
        move(label(dlg, T("Width")), 16, y + 4, 120, 20);
        wE = spin(dlg, 42, 960);
        move(wE, 140, y, 80, 24);
        move(label(dlg, T("Height")), 232, y + 4, 70, 20);
        hE = spin(dlg, 43, 540);
        move(hE, 306, y, 80, 24);
        y += 30;
        ray = checkbox(dlg, 44, T("Ray traced (slower, shadows & reflections)"));
        move(ray, 16, y, 390, 22);
        y += 26;
        move(label(dlg, T("Samples")), 16, y + 4, 120, 20);
        spp = spin(dlg, 45, 4);
        move(spp, 140, y, 80, 24);
        y += 32;
    }
    jd->progress = CreateWindowExW(0, PROGRESS_CLASSW, L"", WS_CHILD | WS_VISIBLE, 16, y, 388, 16, dlg, nullptr, GetModuleHandleW(nullptr), nullptr);
    y += 20;
    jd->status = label(dlg, T("Ready"));
    move(jd->status, 16, y, 388, 20);
    y += 26;
    jd->start = button(dlg, IDOK, T("Render"), RoleAccent);
    move(jd->start, 220, y, 90, 30);
    jd->cancel = button(dlg, IDCANCEL, T("Close"));
    move(jd->cancel, 316, y, 90, 30);
    jd->finished = [jd, &outDir, &host](Job& j) {
        std::string m = format(tr("Wrote {count} frame(s) to {path}"), {{"count", std::to_string(j.rc)}, {"path", outDir}});
        setText(jd->status, W(m));
        host.log(m);
    };
    runModal(dlg, owner);
}

// ------------------------------------------------------------------ text window (git output)
void showTextWindow(HWND owner, const std::wstring& title, const std::wstring& body) {
    HWND box = nullptr, close = nullptr;
    HWND dlg = createDialogWindow(owner, title, 760, 480,
        [&](HWND h, UINT msg, WPARAM wp, LPARAM lp, LRESULT&) -> bool {
            if (msg == WM_SIZE && box) {
                move(box, 8, 8, LOWORD(lp) - 16, HIWORD(lp) - 56);
                move(close, LOWORD(lp) - 100, HIWORD(lp) - 40, 92, 30);
                return true;
            }
            if (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL) { DestroyWindow(h); return true; }
            return false;
        }, true);
    box = richedit(dlg, 10, true);
    std::wstring crlf;
    for (wchar_t c : body) { if (c == L'\n') crlf += L'\r'; crlf += c; }
    SetWindowTextW(box, crlf.c_str());
    close = button(dlg, IDCANCEL, T("Close"));
    RECT rc;
    GetClientRect(dlg, &rc);
    SendMessageW(dlg, WM_SIZE, 0, MAKELPARAM(rc.right, rc.bottom));
    runModal(dlg, owner);
}

// ------------------------------------------------------------------ help
namespace {
// Help ▸ Help Contents…: topic list, search field and the topic text (modeless, one instance).
struct HelpState {
    HWND dlg = nullptr, searchLabel = nullptr, search = nullptr, list = nullptr, text = nullptr, close = nullptr;
    std::vector<HelpTopic> topics;
    std::vector<size_t> visible;
    int current = -1;
};
enum { ID_HELP_SEARCH = 11, ID_HELP_LIST = 12, ID_HELP_TEXT = 13 };
HelpState* g_help = nullptr;

void helpAppend(HWND re, const std::wstring& line, bool bold, int sizePt, COLORREF color, bool bullet) {
    int end = GetWindowTextLengthW(re);
    SendMessageW(re, EM_SETSEL, end, end);
    CHARFORMAT2W cf = {};
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_COLOR | CFM_SIZE | CFM_BOLD;
    cf.dwEffects = bold ? CFE_BOLD : 0;
    cf.crTextColor = color;
    cf.yHeight = sizePt * 20;
    SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&cf));
    PARAFORMAT2 pf = {};
    pf.cbSize = sizeof(pf);
    pf.dwMask = PFM_OFFSET | PFM_STARTINDENT | PFM_SPACEBEFORE;
    pf.dxOffset = bullet ? 220 : 0;  // hanging indent (twips) for wrapped bullet lines
    pf.dySpaceBefore = bold && sizePt < 14 ? 160 : 0;
    SendMessageW(re, EM_SETPARAFORMAT, 0, reinterpret_cast<LPARAM>(&pf));
    std::wstring withNl = line + L"\r\n";
    SendMessageW(re, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(withNl.c_str()));
}

void helpRender(HelpState& h) {
    SendMessageW(h.text, WM_SETREDRAW, FALSE, 0);
    SetWindowTextW(h.text, L"");
    COLORREF heading = theme().c("heading"), fg = theme().c("input_fg");
    if (h.current < 0 || h.current >= static_cast<int>(h.topics.size())) {
        helpAppend(h.text, T("No matching topics"), false, 10, theme().c("muted"), false);
    } else {
        const HelpTopic& t = h.topics[h.current];
        helpAppend(h.text, W(t.title), true, 15, heading, false);
        size_t start = 0;
        while (start <= t.body.size()) {  // blank lines are dropped: headings carry their own spacing
            size_t nl = t.body.find('\n', start);
            std::string line = t.body.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
            if (line.rfind("## ", 0) == 0) helpAppend(h.text, W(line.substr(3)), true, 11, heading, false);
            else if (!line.empty()) helpAppend(h.text, W(line), false, 10, fg, line.rfind("\xE2\x80\xA2 ", 0) == 0);
            if (nl == std::string::npos) break;
            start = nl + 1;
        }
    }
    SendMessageW(h.text, EM_SETSEL, 0, 0);
    SendMessageW(h.text, WM_VSCROLL, SB_TOP, 0);
    SendMessageW(h.text, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(h.text, nullptr, TRUE);
}

void helpSelect(HelpState& h, int topic) {
    h.current = topic;
    auto it = std::find(h.visible.begin(), h.visible.end(), static_cast<size_t>(std::max(topic, 0)));
    if (topic >= 0 && it != h.visible.end()) SendMessageW(h.list, LB_SETCURSEL, static_cast<WPARAM>(it - h.visible.begin()), 0);
    helpRender(h);
}

void helpFilter(HelpState& h) {
    h.visible = searchHelp(h.topics, U(text(h.search)));
    SendMessageW(h.list, LB_RESETCONTENT, 0, 0);
    for (size_t i : h.visible) SendMessageW(h.list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(W(h.topics[i].title).c_str()));
    if (h.visible.empty()) { h.current = -1; helpRender(h); return; }
    bool keep = h.current >= 0 && std::find(h.visible.begin(), h.visible.end(), static_cast<size_t>(h.current)) != h.visible.end();
    helpSelect(h, keep ? h.current : static_cast<int>(h.visible.front()));
}

void helpLayout(HelpState& h, int w, int ht) {
    const int m = 10, listW = std::min(290, std::max(200, w * 3 / 10));
    move(h.searchLabel, m, m, listW, 20);
    move(h.search, m, m + 22, listW, 26);
    move(h.list, m, m + 56, listW, ht - m - 56 - 50);
    move(h.text, 2 * m + listW, m, w - 3 * m - listW, ht - m - 50);
    move(h.close, w - 100, ht - 40, 90, 30);
}
}  // namespace

HWND helpWindow() { return g_help ? g_help->dlg : nullptr; }

void showHelp(HWND owner, const std::string& topicId) {
    if (!g_help) {
        auto* h = new HelpState();
        g_help = h;
        h->dlg = createDialogWindow(owner, T("Help"), 880, 580,
            [h](HWND hw, UINT msg, WPARAM wp, LPARAM lp, LRESULT&) -> bool {
                if (msg == WM_SIZE && h->text) { helpLayout(*h, LOWORD(lp), HIWORD(lp)); return true; }
                if (msg == WM_COMMAND && LOWORD(wp) == ID_HELP_SEARCH && HIWORD(wp) == EN_CHANGE) { helpFilter(*h); return true; }
                if (msg == WM_COMMAND && LOWORD(wp) == ID_HELP_LIST && HIWORD(wp) == LBN_SELCHANGE) {
                    int row = static_cast<int>(SendMessageW(h->list, LB_GETCURSEL, 0, 0));
                    if (row >= 0 && row < static_cast<int>(h->visible.size()) && static_cast<int>(h->visible[row]) != h->current) {
                        h->current = static_cast<int>(h->visible[row]);
                        helpRender(*h);
                    }
                    return true;
                }
                if (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL) { DestroyWindow(hw); return true; }
                if (msg == WM_NCDESTROY) {
                    if (g_help == h) g_help = nullptr;
                    delete h;
                    return false;
                }
                return false;
            }, true);
        h->searchLabel = label(h->dlg, T("Search"));
        h->search = edit(h->dlg, ID_HELP_SEARCH);
        h->list = listbox(h->dlg, ID_HELP_LIST);
        h->text = richedit(h->dlg, ID_HELP_TEXT, true);
        SendMessageW(h->text, EM_SETTEXTMODE, TM_RICHTEXT, 0);
        SetWindowLongPtrW(h->text, GWL_STYLE, GetWindowLongPtrW(h->text, GWL_STYLE) & ~(WS_HSCROLL | ES_AUTOHSCROLL));
        SendMessageW(h->text, EM_SETTARGETDEVICE, 0, 0);  // wrap to the window width
        SendMessageW(h->text, WM_SETFONT, reinterpret_cast<WPARAM>(theme().font), TRUE);
        h->close = button(h->dlg, IDCANCEL, T("Close"));
        RECT rc;
        GetClientRect(h->dlg, &rc);
        helpLayout(*h, rc.right, rc.bottom);
        ShowWindow(h->dlg, SW_SHOW);
    }
    HelpState& h = *g_help;
    std::string keep = topicId.empty() && h.current >= 0 && h.current < static_cast<int>(h.topics.size()) ? h.topics[h.current].id : topicId;
    h.topics = helpTopics();  // the language may have changed
    if (!topicId.empty()) setText(h.search, L"");
    h.current = findHelpTopic(h.topics, keep);
    helpFilter(h);
    if (h.current < 0 && !h.visible.empty()) helpSelect(h, static_cast<int>(h.visible.front()));
    SetForegroundWindow(h.dlg);
    SetFocus(h.search);
}

}  // namespace ui
}  // namespace haba
