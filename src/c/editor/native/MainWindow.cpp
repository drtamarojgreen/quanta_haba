// MainWindow.cpp - the native Haba C++ editor (Linux/BSD: X11, macOS: Cocoa).
//
// Same features as the Win32 editor (src/c/editor/gui_editor.cpp): the presentation editor
// (.haba) and the graphics editors (.habab: 2D, 3D, 2D animation, 3D animation) on the
// multithreaded habagfx engine; File > New prompts for the kind; View switches workspaces;
// File > Settings changes theme and language live (shared with the Python editor).
// The UI is drawn by the portable toolkit in src/c/ui; no third-party GUI library is used.
#include "EditorApp.h"
#include "ContextView.h"
#include "HabadFile.h"
#include "TissDbPages.h"
#include "Views.h"
#include "ConfigManager.h"
#include "HabaParser.h"
#include "Help.h"
#include "I18n.h"
#include "OAuthClient.h"
#include "Settings.h"
#include "Themes.h"
#include "html_generator.h"

#include <sys/types.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

using namespace haba;
using namespace haba::ui;
namespace fs = std::filesystem;

namespace {

const char* kPresentationTemplate =
    "<content_layer>\nNew Presentation\n</content_layer>\n<presentation_layer>\n    <containers>\n        h1\n"
    "    </containers>\n    <styles>\n        color: '#357438'; font-size: '26px'\n    </styles>\n</presentation_layer>\n"
    "<script_layer>\n// TODO: Add interactivity\n</script_layer>\n<to_do>\n1. Write the content.\n</to_do>\n";

#if defined(__APPLE__)
const char* kCtrl = "\xE2\x8C\x98";  // ⌘
#else
const char* kCtrl = "Ctrl+";
#endif

std::string exeDirectory() {
#if defined(__APPLE__)
    char buf[4096];
    uint32_t size = sizeof buf;
    if (_NSGetExecutablePath(buf, &size) == 0) return fs::path(buf).parent_path().u8string();
#else
    std::error_code ec;
    fs::path p = fs::read_symlink("/proc/self/exe", ec);
    if (!ec) return p.parent_path().u8string();
#endif
    return ".";
}

bool isHababFile(const std::string& path) {
    std::ifstream f(fs::u8path(path), std::ios::binary);
    char magic[8] = {0};
    f.read(magic, 8);
    return f.gcount() == 8 && std::string(magic, 8) == std::string("\x89HABAB\r\n", 8);
}

// Runs a program (no shell) in `cwd`, capturing stdout+stderr. False if it could not start.
bool runCapture(const std::vector<std::string>& argv, const std::string& cwd, std::string& output, int& exitCode) {
    int fds[2];
    if (pipe(fds) != 0) return false;
    int errPipe[2];  // reports exec failure to the parent
    if (pipe(errPipe) != 0) { close(fds[0]); close(fds[1]); return false; }
    pid_t pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); close(errPipe[0]); close(errPipe[1]); return false; }
    if (pid == 0) {
        close(fds[0]);
        close(errPipe[0]);
        fcntl(errPipe[1], F_SETFD, FD_CLOEXEC);
        dup2(fds[1], 1);
        dup2(fds[1], 2);
        if (chdir(cwd.c_str()) != 0) _exit(127);
        std::vector<char*> args;
        for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
        args.push_back(nullptr);
        execvp(args[0], args.data());
        char one = 1;
        ssize_t ignored = write(errPipe[1], &one, 1);
        (void)ignored;
        _exit(127);
    }
    close(fds[1]);
    close(errPipe[1]);
    char buf[4096];
    ssize_t n;
    while ((n = read(fds[0], buf, sizeof buf)) > 0) output.append(buf, static_cast<size_t>(n));
    close(fds[0]);
    char flag = 0;
    bool execFailed = read(errPipe[0], &flag, 1) == 1;
    close(errPipe[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return !execFailed;
}

}  // namespace

namespace haba {
namespace ui {

class MainWindow : public Host {
public:
    std::unique_ptr<Window> win;
    MenuBar* menuBar = nullptr;
    Settings settings;
    PresentationView* presentation = nullptr;
    GraphicsView* graphics = nullptr;
    bool graphicsActive = false;
    std::unique_ptr<PageLibrary> library;  // pages of the context editor (TissDB)
    ContextView* context = nullptr;        // created when first used
    bool contextActive = false;
    bool asked = false;                    // whether to install TissDB
    std::string currentFile;
    ConfigManager configManager;
    std::unique_ptr<OAuthClient> oauth;
    std::string activeProfile;

    Window* mainWindow() override { return win.get(); }
    void log(const std::string& m) override {
        if (presentation) presentation->log(m);
    }
    void documentStateChanged() override { updateTitle(); }
    bool installPageStore() override {
        asked = true;
        return showInstallTissDbDialog(win.get(), TissDbOptions::fromEnvironment(configDirectory(), exeDirectory()));
    }
    // When the editor has started: asks for TissDB unless opening a document already did.
    void offerPageStore() {
        makeLibrary();
        if (!asked && !library->available()) installPageStore();
    }
    void makeLibrary() {
        if (!library) library = std::make_unique<TissDbLibrary>(TissDbOptions::fromEnvironment(configDirectory(), exeDirectory()));
    }

    void create() {
        win = std::make_unique<Window>(T("Haba Editor"), 1320, 840);
        win->setMinimumSize(900, 600);
        menuBar = new MenuBar(win->root());
        presentation = new PresentationView(win->root(), *this);
        presentation->onModelDemo = [this] { runModelDemo(); };
        win->onLayout = [this] { layout(); };
        win->canClose = [this] {
            if (!confirmExit()) return false;
            Application::instance().quit();
            return true;
        };
        buildMenu();
        installShortcuts();
        showWorkspace(false);
    }

    // ---------------------------------------------------------------- menus
    static MenuItem item(const char* english, std::function<void()> fn, const std::string& accel = "") {
        MenuItem it;
        it.label = tr(english);
        it.shortcut = accel;
        it.action = std::move(fn);
        return it;
    }
    static MenuItem separator() {
        MenuItem it;
        it.separator = true;
        return it;
    }
    static std::string accel(const std::string& key) { return std::string(kCtrl) + key; }

    void buildMenu() {
        std::vector<Menu> menus;
        menus.push_back({T("File"),
                         {item(N_("New..."), [this] { newFile(); }, accel("N")),
                          item(N_("Open..."), [this] { openFile(); }, accel("O")),
                          item(N_("Open in Context Editor..."), [this] { openInContext(); }, accel("Shift+O")),
                          item(N_("Save"), [this] { save(false); }, accel("S")),
                          item(N_("Save As..."), [this] { save(true); }, accel("Shift+S")),
                          separator(),
                          item(N_("Import OBJ..."), [this] { if (auto g = activeGraphics("Import OBJ")) g->importObj(); }),
                          item(N_("Export OBJ..."), [this] { if (auto g = activeGraphics("Export OBJ")) g->exportObj(); }),
                          separator(),
                          item(N_("Render Image..."), [this] { renderImage(); }),
                          item(N_("Render Animation..."), [this] { renderAnimation(); }),
                          separator(),
                          item(N_("Settings..."), [this] { showSettings(); }, accel(",")),
                          separator(),
                          item(N_("Exit"), [this] { win->onCloseRequest(); })}});
        MenuItem rec = item(N_("Record Macro"), [this] { toggleMacro(); });
        rec.checked = [this] { return presentation && presentation->recording; };
        menus.push_back({T("Edit"),
                         {item(N_("Undo"), [this] { undo(); }, accel("Z")), item(N_("Redo"), [this] { redo(); }, accel("Y")),
                          separator(), item(N_("Find..."), [this] { find(); }, accel("F")),
                          item(N_("Replace..."), [this] { if (auto c = activeContext("Replace...")) c->showFind(true); }, accel("H")),
                          item(N_("Find Next"), [this] { if (contextActive) context->findNext(true); }, "F3"),
                          item(N_("Go to Page..."), [this] { if (auto c = activeContext("Go to Page...")) c->goToPageDialog(); }, accel("G")),
                          item(N_("Next Misspelling"), [this] { if (auto c = activeContext("Next Misspelling")) c->nextMisspelling(); }, "F7"),
                          separator(), rec,
                          item(N_("Play Macro"), [this] { playMacro(); })}});
        MenuItem vp = item(N_("Presentation Editor"), [this] { showWorkspace(false); });
        vp.radio = true;
        vp.checked = [this] { return !graphicsActive && !contextActive; };
        MenuItem vc = item(N_("Context Editor (Large Documents)"), [this] { showContext(); });
        vc.radio = true;
        vc.checked = [this] { return contextActive; };
        MenuItem vg = item(N_("Graphics Editor (2D / 3D)"), [this] { showGraphics(); });
        vg.radio = true;
        vg.checked = [this] { return graphicsActive; };
        menus.push_back({T("View"), {vp, vc, vg}});
        menus.push_back({T("LLM Assistant"), {item(N_("Run Model Demo"), [this] { runModelDemo(); })}});
        std::vector<MenuItem> ext = {item(N_("Configure Profiles..."), [this] {
                                         message(win.get(), "Configure Profiles...",
                                                 T("Profiles are stored in oauth_profiles.json in your QuantaHaba configuration folder. "
                                                   "Edit that file to add, change or remove OAuth profiles, then restart the editor."));
                                     }),
                                     separator()};
        auto profiles = configManager.getProfileNames();
        if (profiles.empty()) {
            MenuItem none = item(N_("No profiles configured"), nullptr);
            none.enabled = false;
            ext.push_back(none);
        }
        for (size_t i = 0; i < profiles.size() && i < 90; ++i) {
            MenuItem p;
            p.label = profiles[i];  // untranslated profile name
            std::string name = profiles[i];
            p.action = [this, name] {
                activeProfile = name;
                log(format(tr("Active OAuth profile set to: {name}"), {{"name", activeProfile}}));
            };
            p.checked = [this, name] { return activeProfile == name; };
            p.radio = true;
            ext.push_back(p);
        }
        menus.push_back({T("External Models"), ext});
        menus.push_back({T("Export"),
                         {item(N_("Export to HTML"), [this] { exportHtml(); }),
                          item(N_("Export Render to PNG..."), [this] { renderImage(); }),
                          item(N_("Export OBJ..."), [this] { if (auto g = activeGraphics("Export OBJ")) g->exportObj(); })}});
        menus.push_back({T("Tools"),
                         {item(N_("Document Info"), [this] { documentInfo(); }), item(N_("Settings..."), [this] { showSettings(); }),
                          separator(),
                          item(N_("Git Status"), [this] { git("Git Status", {"status", "--porcelain"}, N_("Working tree clean.")); }),
                          item(N_("Git Stage Current File"), [this] { gitStage(); }),
                          item(N_("Git Commit..."), [this] { gitCommit(); }),
                          item(N_("Git Log"), [this] {
                              git("Git Log", {"log", "--graph", "--oneline", "--decorate", "--all"}, N_("No commits in repository."));
                          })}});
        menus.push_back({T("Help"), {item(N_("Help Contents..."), [this] { help(); }, "F1"),
                                     item(N_("Keyboard Shortcuts"), [this] { help(helpShortcutsTopic()); }),
                                     item(N_("Graphics Guide"), [this] { help(helpGraphicsTopic()); }), separator(),
                                     item(N_("About"), [this] { about(); })}});
        menuBar->setMenus(menus);
    }

    void installShortcuts() {
        win->clearShortcuts();
        win->addShortcut('N', true, false, [this] { newFile(); });
        win->addShortcut('O', true, false, [this] { openFile(); });
        win->addShortcut('S', true, false, [this] { save(false); });
        win->addShortcut('S', true, true, [this] { save(true); });
        win->addShortcut('Z', true, false, [this] { undo(); });
        win->addShortcut('Y', true, false, [this] { redo(); });
        win->addShortcut('Z', true, true, [this] { redo(); });
        win->addShortcut(',', true, false, [this] { showSettings(); });
        win->addShortcut('F', true, false, [this] { find(); });
        win->addShortcut('O', true, true, [this] { openInContext(); });
        win->addShortcut('H', true, false, [this] { if (auto c = activeContext("Replace...")) c->showFind(true); });
        win->addShortcut('G', true, false, [this] { if (auto c = activeContext("Go to Page...")) c->goToPageDialog(); });
        win->addShortcut(KeyF3, false, false, [this] { if (contextActive) context->findNext(true); });
        win->addShortcut(KeyF3, false, true, [this] { if (contextActive) context->findNext(false); });
        win->addShortcut(KeyF7, false, false, [this] { if (contextActive) context->nextMisspelling(); });
        win->addShortcut('Q', true, false, [this] { win->onCloseRequest(); });
        win->addShortcut(KeyF1, false, false, [this] { help(); });
    }

    // ---------------------------------------------------------------- workspaces
    void updateTitle() {
        std::string title;
        if (contextActive) {
            title = T("Haba Editor") + " - " + (context->document() && context->document()->dirty() ? "*" : "") + context->displayName() +
                    " [" + T("Context Editor") + "]";
        } else if (graphicsActive && graphics) {
            title = T("Haba Editor") + " - " + graphics->session().displayName() + " [" + T(graphics->session().typeName()) + "]";
        } else {
            std::string name = currentFile.empty() ? T("Untitled.haba") : fs::u8path(currentFile).filename().u8string();
            title = T("Haba Editor") + " - " + name + " [" + T("Presentation") + "]";
        }
        if (title != win->title()) win->setTitle(title);
    }

    void layout() {
        int w = win->width(), h = win->height();
        int mh = Painter::metrics(uiFont()).lineHeight + 10;
        menuBar->setGeometry(0, 0, w, mh);
        if (presentation) presentation->setGeometry(0, mh, w, h - mh);
        if (graphics) graphics->setGeometry(0, mh, w, h - mh);
        if (context) context->setGeometry(0, mh, w, h - mh);
    }

    void showWorkspace(bool gfx, bool ctx = false) {
        contextActive = ctx && context;
        graphicsActive = gfx && graphics && !contextActive;
        if (context) context->setVisible(contextActive);
        presentation->setVisible(!graphicsActive && !contextActive);
        if (graphics) graphics->setVisible(graphicsActive);
        layout();
        updateTitle();
    }

    // ---------------------------------------------------------------- context editor
    ContextView* makeContext(ContextView::State state) {
        makeLibrary();
        auto* c = new ContextView(win->root(), *this, *library, std::move(state));
        c->onSpelling = [this](const std::string& dictionary, bool on) {
            settings.setValue("spelling", on ? dictionary : "off");
            settings.save();
        };
        c->onFavorites = [this](const std::vector<std::string>& names) {
            settings.setValue("spelling_favorites", joinWords(names));
            settings.save();
        };
        return c;
    }

    // `start`: with a new (or recovered) document when nothing is open there.
    void showContext(bool start = true) {
        if (!context) {
            ContextView::State state;
            std::string spelling = settings.value("spelling");
            state.spelling = spelling != "off";
            if (state.spelling) state.dictionary = spelling;
            state.favorites = splitWords(settings.value("spelling_favorites"));
            context = makeContext(std::move(state));
        }
        showWorkspace(false, true);
        if (start) context->start();
    }

    void openInContext() {
        auto p = ui::openFile(win.get(), {{N_("Text Files"), "*.txt;*.md;*.haba;*.habad"}, {N_("All Files"), "*"}});
        if (p) openContextPath(*p);
    }

    bool openContextPath(const std::string& path) {
        showContext(false);
        bool ok = context->open(path);
        if (!ok) context->start();
        return ok;
    }

    ContextView* activeContext(const char* feature) {
        if (contextActive) return context;
        message(win.get(), feature, format(tr("{feature} works in the context editor (View menu)."), {{"feature", tr(feature)}}));
        return nullptr;
    }

    GraphicsView* makeView(std::unique_ptr<Session> s) {
        if (s->is3D()) return new Editor3DView(win->root(), std::move(s), *this);
        return new Editor2DView(win->root(), std::move(s), *this);
    }

    bool installGraphics(std::unique_ptr<Session> s) {
        if (graphics && !graphics->confirmClose()) return false;
        delete graphics;
        graphics = makeView(std::move(s));
        showWorkspace(true);
        return true;
    }

    void createDocument(const std::string& kind) {
        if (kind == "text") {
            showContext(false);
            context->newDocument();
            return;
        }
        if (kind == "presentation") {
            presentation->setRawText(kPresentationTemplate);
            currentFile.clear();
            showWorkspace(false);
            log(tr("Created a new presentation."));
            return;
        }
        int type = kind == "2d" ? HG_DOC_2D : kind == "3d" ? HG_DOC_3D : kind == "anim2d" ? HG_DOC_ANIM2D : HG_DOC_ANIM3D;
        std::unique_ptr<Session> s(Session::createNew(type));
        if (!s) { message(win.get(), "Graphics Engine Not Built", lastEngineError(), Buttons::Ok, Icon::Error); return; }
        std::string kindName = s->typeName();
        if (installGraphics(std::move(s))) log(format(tr("Created a new {kind} document."), {{"kind", tr(kindName)}}));
    }

    void newFile() {
        if (auto kind = askNewDocumentKind(win.get(), contextActive ? "text" : "presentation")) createDocument(*kind);
    }

    void showGraphics() {
        if (graphics) { showWorkspace(true); return; }
        if (auto kind = askNewDocumentKind(win.get(), "3d")) createDocument(*kind);
    }

    bool openPath(const std::string& path) {
        if (path.size() > 6 && (path.substr(path.size() - 6) == ".habab" || isHababFile(path))) {
            std::string err;
            std::unique_ptr<Session> s(Session::open(path, err));
            if (!s) {
                message(win.get(), "Open Failed",
                        format(tr("Could not open {name}:"), {{"name", fs::u8path(path).filename().u8string()}}) + "\n" + err, Buttons::Ok,
                        Icon::Error);
                return false;
            }
            std::string kindName = s->typeName();
            if (!installGraphics(std::move(s))) return false;
            log(format(tr("Opened {path} ({kind})"), {{"path", path}, {"kind", tr(kindName)}}));
            return true;
        }
        if (contextActive) return openContextPath(path);  // documents open in the workspace on screen
        std::string text;
        try {
            if (hasExtension(path, ".habad") || isHabadFile(path)) {
                if (HabadReader(path).kind() == HabadKind::Text) return openContextPath(path);
                text = readHabad(path);
            } else {
                std::ifstream f(fs::u8path(path), std::ios::binary);
                if (!f) throw std::runtime_error(format(tr("Could not load file: {error}"), {{"error", path}}));
                std::stringstream ss;
                ss << f.rdbuf();
                text = ss.str();
            }
        } catch (const std::exception& e) {
            message(win.get(), "File Load Error", e.what(), Buttons::Ok, Icon::Error);
            return false;
        }
        presentation->setRawText(text);
        currentFile = path;
        showWorkspace(false);
        return true;
    }

    void openFile() {
        auto p = ui::openFile(win.get(), {{N_("All Haba Documents"), "*.haba;*.habad;*.habab"}, {N_("Haba Presentations"), "*.haba"},
                                          {N_("Binary Haba Documents"), "*.habad"}, {N_("Haba Graphics"), "*.habab"}, {N_("All Files"), "*"}});
        if (p) openPath(*p);
    }

    void save(bool ask) {
        if (contextActive) {
            context->save(ask);
        } else if (graphicsActive && graphics) {
            if (ask) graphics->saveAs();
            else graphics->save();
        } else {
            savePresentation(ask || currentFile.empty());
        }
    }

    bool savePresentation(bool ask) {
        std::string path = currentFile;
        if (ask || path.empty()) {
            auto p = saveFile(win.get(), {{N_("Haba Presentations"), "*.haba"}, {N_("Binary Haba Documents"), "*.habad"}, {N_("All Files"), "*"}}, "haba");
            if (!p) return false;
            path = *p;
        }
        HabaParser parser;
        HabaData data = parser.parse(presentation->rawText());
        data.script = presentation->scriptText();
        if (hasExtension(path, ".habad")) {
            try {
                writeHabad(path, HabadKind::Presentation, parser.build(data));
            } catch (const std::exception& e) {
                message(win.get(), "Save Failed", e.what(), Buttons::Ok, Icon::Error);
                return false;
            }
        } else {
            std::ofstream f(fs::u8path(path), std::ios::binary | std::ios::trunc);
            if (!f) { message(win.get(), "Save Failed", path, Buttons::Ok, Icon::Error); return false; }
            f << parser.build(data);
        }
        currentFile = path;
        updateTitle();
        return true;
    }

    bool confirmExit() { return (!graphics || graphics->confirmClose()) && (!context || context->confirmClose()); }

    GraphicsView* activeGraphics(const char* feature) {
        if (graphicsActive && graphics) return graphics;
        message(win.get(), feature,
                format(tr("{feature} works on 2D/3D documents."), {{"feature", tr(feature)}}) + "\n" +
                    T("Use File > New... or File > Open... to create or open a .habab document."));
        return nullptr;
    }

    void renderImage() {
        if (auto g = activeGraphics("Render Image")) g->renderImage();
    }

    void renderAnimation() {
        auto g = activeGraphics("Render Animation");
        if (!g) return;
        if (!g->session().animated() &&
            message(win.get(), "Render Animation", T("This document is not animated. Render a single frame?"), Buttons::YesNo,
                    Icon::Question) != Answer::Yes)
            return;
        g->renderAnimation();
    }

    void undo() {
        if (contextActive) context->undo();
        else if (graphicsActive && graphics) graphics->undo();
        else presentation->undo();
    }
    void redo() {
        if (contextActive) context->redo();
        else if (graphicsActive && graphics) graphics->redo();
        else presentation->redo();
    }

    void find() {
        if (contextActive) { context->showFind(false); return; }
        showWorkspace(false);
        if (auto t = promptText(win.get(), "Find...", "Find...", "")) {
            if (!presentation->find(*t)) message(win.get(), "Find...", T("Text not found."));
        }
    }

    void toggleMacro() {
        presentation->recording = !presentation->recording;
        if (presentation->recording) presentation->macro.clear();
        log(presentation->recording ? tr("Macro recording started.") : tr("Macro recording stopped."));
    }

    void playMacro() {
        if (presentation->macro.empty()) return;
        showWorkspace(false);
        presentation->playMacro();
        log(tr("Macro playback finished."));
    }

    // ---------------------------------------------------------------- settings
    void showSettings() {
        showSettingsDialog(win.get(), settings.theme(), settings.language(),
                           [this](const std::string& t, const std::string& l) {
                               // Rebuilding views from inside the dialog's callbacks is unsafe: defer.
                               Application::instance().post([this, t, l] { applySettings(t, l); });
                           });
    }

    void applySettings(const std::string& themeKey, const std::string& language) {
        bool langChanged = language != currentLanguage();
        settings.setTheme(themeKey);
        settings.setLanguage(language);
        if (!settings.save()) log(format(tr("Could not save settings to {path}"), {{"path", settings.path()}}));
        setCurrentTheme(settings.theme());
        if (langChanged) {
            setLanguage(settings.language());
            retranslate();
        } else if (graphics) {
            graphics->onThemeChanged();
        }
        win->update();
        updateTitle();
    }

    void retranslate() {
        // Rebuild translated UI in place; documents (and unsaved state) are kept.
        std::string raw = presentation->rawText(), console = presentation->consoleText();
        bool recording = presentation->recording;
        std::string macro = presentation->macro;
        delete presentation;
        presentation = new PresentationView(win->root(), *this);
        presentation->onModelDemo = [this] { runModelDemo(); };
        presentation->setRawText(raw);
        presentation->setConsoleText(console);
        presentation->recording = recording;
        presentation->macro = macro;
        if (graphics) {
            int sel = graphics->selectedId();
            float frame = graphics->session().frame;
            std::unique_ptr<Session> s = graphics->releaseSession();
            delete graphics;
            s->frame = frame;
            graphics = makeView(std::move(s));
            graphics->setSelectedId(sel);
            graphics->refreshPanels();
        }
        if (context) {
            ContextView::State s = context->release();
            delete context;
            context = makeContext(std::move(s));
        }
        buildMenu();
        showWorkspace(graphicsActive, contextActive);
    }

    // ---------------------------------------------------------------- presentation tools
    void runModelDemo() {
        if (activeProfile.empty()) {
            message(win.get(), "LLM Assistant", T("Please select an active profile from the External Models menu."), Buttons::Ok,
                    Icon::Warning);
            return;
        }
        oauth = std::make_unique<OAuthClient>(configManager.getConfiguration(activeProfile));
        if (!oauth->isAuthenticated()) {
            oauth->initiateAuthorization();
            if (!oauth->finishAuthorization()) {
                message(win.get(), "LLM Assistant", T("Authentication failed. Please check your configuration."), Buttons::Ok, Icon::Error);
                oauth.reset();
                return;
            }
        }
        std::stringstream ss(presentation->rawText()), out;
        std::string line;
        bool changed = false;
        while (std::getline(ss, line)) {
            size_t pos = line.find("TODO:");
            if (pos != std::string::npos) {
                std::string task = line.substr(pos + 5);
                task.erase(0, task.find_first_not_of(" \t"));
                try {
                    std::string response = oauth->callModel(task);
                    line.replace(pos, 5, "DONE:");
                    line += " // " + response;
                    log(format(tr("Processed task: {task}"), {{"task", task}}));
                } catch (const std::exception& e) {
                    line += " // Error: " + std::string(e.what());
                    log(format(tr("Error processing task: {error}"), {{"error", e.what()}}));
                }
                changed = true;
            }
            out << line << "\n";
        }
        if (changed) {
            presentation->setRawText(out.str());
            message(win.get(), "LLM Assistant", T("Model demo finished. 'TODO' items have been updated."));
        } else {
            message(win.get(), "LLM Assistant", T("No 'TODO:' items found to process."));
        }
    }

    void exportHtml() {
        HabaParser parser;
        HabaData data = parser.parse(presentation->rawText());
        data.script = presentation->scriptText();
        auto p = saveFile(win.get(), {{N_("HTML Files"), "*.html"}, {N_("All Files"), "*"}}, "html", "Export to HTML");
        if (!p) return;
        std::ofstream f(fs::u8path(*p), std::ios::binary | std::ios::trunc);
        if (!f) { message(win.get(), "Export Error", T("Failed to export HTML:") + "\n" + *p, Buttons::Ok, Icon::Error); return; }
        f << generateHtml(data);
        message(win.get(), "Export Successful", T("HTML file exported successfully to:") + "\n" + *p);
    }

    std::string activePath() const {
        if (contextActive) return context->path();
        if (graphicsActive && graphics) return graphics->session().path;
        return currentFile;
    }

    std::string gitRoot() {
        std::string path = activePath();
        if (path.empty()) {
            message(win.get(), "Git Status", T("No file opened. Please open a file in a git repository."), Buttons::Ok, Icon::Error);
            return "";
        }
        std::error_code ec;
        for (fs::path d = fs::absolute(fs::u8path(path), ec).parent_path();; d = d.parent_path()) {
            if (fs::exists(d / ".git", ec)) return d.u8string();
            if (d == d.parent_path()) break;
        }
        message(win.get(), "Git Status", T("The current file is not in a git repository."), Buttons::Ok, Icon::Error);
        return "";
    }

    void git(const char* englishTitle, std::vector<std::string> args, const char* emptyMessage) {
        std::string root = gitRoot();
        if (root.empty()) return;
        std::string out;
        int code = 0;
        args.insert(args.begin(), "git");
        if (!runCapture(args, root, out, code)) {
            message(win.get(), englishTitle, T("Git command not found. Make sure git is installed and in your PATH."), Buttons::Ok,
                    Icon::Error);
            return;
        }
        if (out.empty() && emptyMessage) out = tr(emptyMessage);
        showTextWindow(win.get(), T(englishTitle), out);
    }

    void gitStage() {
        std::string root = gitRoot();
        if (root.empty()) return;
        std::string out;
        int code = 0;
        std::error_code ec;
        std::string file = fs::absolute(fs::u8path(activePath()), ec).u8string();
        if (!runCapture({"git", "add", "--", file}, root, out, code)) {
            message(win.get(), "Git Stage Current File", T("Git command not found. Make sure git is installed and in your PATH."),
                    Buttons::Ok, Icon::Error);
            return;
        }
        message(win.get(), "Git Stage Current File",
                code == 0 ? format(tr("File '{name}' staged successfully."), {{"name", fs::u8path(activePath()).filename().u8string()}}) : out,
                Buttons::Ok, code == 0 ? Icon::Info : Icon::Error);
    }

    void gitCommit() {
        std::string root = gitRoot();
        if (root.empty()) return;
        auto msg = promptText(win.get(), "Git Commit...", "Enter commit message:", "");
        if (!msg) return;
        if (msg->empty()) { message(win.get(), "Git Commit...", T("Commit message cannot be empty."), Buttons::Ok, Icon::Error); return; }
        std::string out;
        int code = 0;
        if (!runCapture({"git", "commit", "-m", *msg}, root, out, code)) {
            message(win.get(), "Git Commit...", T("Git command not found. Make sure git is installed and in your PATH."), Buttons::Ok,
                    Icon::Error);
            return;
        }
        message(win.get(), "Git Commit...", code == 0 ? T("Changes committed successfully.") : out, Buttons::Ok,
                code == 0 ? Icon::Info : Icon::Warning);
    }

    void documentInfo() {
        std::string body;
        if (contextActive) {
            body = context->info();
        } else if (graphicsActive && graphics) {
            HgDoc* d = graphics->session().doc();
            int n = hg_doc_info_json(d, nullptr, 0);
            std::string json(static_cast<size_t>(std::max(0, n)) + 1, '\0');
            hg_doc_info_json(d, &json[0], n + 1);
            json.resize(static_cast<size_t>(std::max(0, n)));
            body = json + "\n\n" +
                   format(tr("engine: {version} ({threads} threads)"), {{"version", hg_version()}, {"threads", std::to_string(hg_thread_count())}});
        } else {
            HabaParser parser;
            HabaData data = parser.parse(presentation->rawText());
            size_t lines = data.content.empty() ? 0 : std::count(data.content.begin(), data.content.end(), '\n') + 1;
            body = format(tr("Presentation: {name}"), {{"name", currentFile.empty() ? tr("Untitled.haba") : currentFile}}) + "\n" +
                   format(tr("Content lines: {count}"), {{"count", std::to_string(lines)}}) + "\n" +
                   format(tr("Styled containers: {count}"), {{"count", std::to_string(data.presentation_items.size())}}) + "\n" +
                   format(tr("Script characters: {count}"), {{"count", std::to_string(presentation->scriptText().size())}});
        }
        message(win.get(), "Document Info", body);
    }

    // Help ▸ Help Contents… (F1), Keyboard Shortcuts and Graphics Guide share one help window.
    void help(const std::string& topic = "") { showHelp(win.get(), topic); }

    void about() {
        message(win.get(), "About Haba Editor",
                T("Haba Editor") + "\n\n" + T("Presentation, 2D, 3D and animation authoring for QuantaHaba.") + "\n\n" + hg_version() +
                    " - " + std::to_string(hg_thread_count()) + " threads");
    }

    void shutdown() {
        delete context;
        context = nullptr;
        contextActive = false;
        library.reset();
        delete graphics;
        graphics = nullptr;
        destroyModelessWindows();
        win.reset();
    }
};

// ------------------------------------------------------------------ EditorApp
EditorApp::EditorApp() : impl_(std::make_unique<MainWindow>()) {}
EditorApp::~EditorApp() { if (impl_) impl_->shutdown(); }

void EditorApp::create() {
    setLanguage(impl_->settings.language());
    setCurrentTheme(impl_->settings.theme());
    impl_->create();
}

Window* EditorApp::window() const { return impl_->win.get(); }
bool EditorApp::openPath(const std::string& path) { return impl_->openPath(path); }
bool EditorApp::openInContext(const std::string& path) { return impl_->openContextPath(path); }
void EditorApp::offerPageStore() { impl_->offerPageStore(); }
void EditorApp::setPageLibrary(std::unique_ptr<PageLibrary> l) { impl_->library = std::move(l); }
ContextView* EditorApp::context() const { return impl_->contextActive ? impl_->context : nullptr; }
bool EditorApp::graphicsActive() const { return impl_->graphicsActive; }
Session* EditorApp::session() const { return impl_->graphics ? &impl_->graphics->session() : nullptr; }
PresentationView* EditorApp::presentation() const { return impl_->presentation; }
std::string EditorApp::currentFile() const { return impl_->currentFile; }
std::string EditorApp::activeProfile() const { return impl_->activeProfile; }
void EditorApp::shutdown() { impl_->shutdown(); }

std::vector<std::string> EditorApp::menuTitles() const {
    std::vector<std::string> out;
    for (const auto& m : impl_->menuBar->menus()) out.push_back(m.title);
    return out;
}

std::vector<std::string> EditorApp::menuItems(const std::string& englishMenu) const {
    std::vector<std::string> out;
    for (const auto& m : impl_->menuBar->menus())
        if (m.title == tr(englishMenu))
            for (const auto& it : m.items) if (!it.separator) out.push_back(it.label);
    return out;
}

bool EditorApp::runMenuItem(const std::string& englishMenu, const std::string& englishItem) {
    for (const auto& m : impl_->menuBar->menus()) {
        if (m.title != tr(englishMenu)) continue;
        for (const auto& it : m.items) {
            if (it.separator || (it.label != tr(englishItem) && it.label != englishItem)) continue;
            if (!it.enabled || !it.action) return false;
            auto action = it.action;  // the menu may be rebuilt by the action
            action();
            return true;
        }
    }
    return false;
}

namespace {
void printUsage() {
    std::cout << "Usage: gui_editor [file.haba | file.habad | file.habab]\n"
                 "       gui_editor --context [file.txt]   open a (large) text document in the context editor\n"
                 "       gui_editor --install-tissdb       install TissDB, where the context editor keeps its pages\n"
                 "The QuantaHaba editor: presentations, large text documents, 2D, 3D and animation.\n"
                 "Environment: HABA_UI_HEADLESS=1 runs without a display (smoke tests).\n";
}
}  // namespace

int runEditor(int argc, char** argv) {
    std::string fileArg;
    bool inContext = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "-h" || a == "--help") { printUsage(); return 0; }
        if (a == "--version") { std::cout << "Haba Editor 1.0.0 (" << hg_version() << ")\n"; return 0; }
        if (a == "--install-tissdb") {
            try {
                TissDbConnector(TissDbOptions::fromEnvironment(configDirectory(), exeDirectory())).install([](const std::string& l) { std::cout << l << std::endl; });
                return 0;
            } catch (const std::exception& e) {
                std::cerr << "haba-editor: " << e.what() << "\n";
                return 1;
            }
        }
        if (a == "--context") { inContext = true; continue; }
        if (fileArg.empty()) fileArg = a;
    }

    // Shared catalogs: next to the executable, ../share/quanta-haba/locales, the app bundle, or src/p/locales.
    for (const auto& dir : localeSearchPath(exeDirectory())) {
        std::error_code ec;
        if (fs::exists(fs::u8path(dir) / "es.json", ec)) { setLocaleDirectory(dir); break; }
    }
    try {
        Platform::instance();  // opens the display
    } catch (const std::exception& e) {
        std::cerr << "haba-editor: " << e.what() << "\n";
        return 1;
    }

    EditorApp app;
    app.create();
    app.window()->show();
    if (!fileArg.empty()) {
        std::error_code ec;
        if (fs::exists(fs::u8path(fileArg), ec)) inContext ? app.openInContext(fileArg) : app.openPath(fileArg);
        else message(app.window(), "File Not Found", format(tr("The specified file does not exist: {path}"), {{"path", fileArg}}),
                     Buttons::Ok, Icon::Warning);
    }
    if (inContext && !app.context()) app.runMenuItem("View", "Context Editor (Large Documents)");
    if (const char* smoke = std::getenv("HABA_UI_SMOKE_EXIT")) {  // tests: quit after N loop iterations
        int n = std::atoi(smoke);
        for (int i = 0; i < n && Application::instance().step(0); ++i) {}
        app.shutdown();
        return 0;
    }
    Application::instance().post([&app] { app.offerPageStore(); });
    Application::instance().run();
    app.shutdown();
    return 0;
}

}  // namespace ui
}  // namespace haba
