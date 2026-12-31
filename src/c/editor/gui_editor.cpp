// gui_editor.cpp - the Haba C++ GUI editor (Win32).
//
// Workspaces: the presentation editor (.haba) and the graphics editors (.habab: 2D, 3D,
// 2D animation, 3D animation) built on the multithreaded habagfx engine. File > New prompts
// for the document kind; View switches workspaces; File > Settings changes the colour theme
// and language live (shared with the Python editor via ~/.quanta_haba/settings.json and
// src/p/locales). See docs/graphics_design_plan.md.

#ifdef _WIN32

#include "WinUi.h"
#include "Views.h"
#include "ConfigManager.h"
#include "HabaParser.h"
#include "Help.h"
#include "I18n.h"
#include "OAuthClient.h"
#include "Settings.h"
#include "Themes.h"
#include "html_generator.h"
#include "Unicode.h"
#include <objbase.h>
#include <richedit.h>
#include <shellapi.h>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>

using namespace haba;
using namespace haba::ui;
namespace fs = std::filesystem;

namespace {

enum Command : UINT {
    CmdNew = 1000, CmdOpen, CmdSave, CmdSaveAs, CmdImportObj, CmdExportObj, CmdRenderImage, CmdRenderAnim, CmdSettings, CmdExit,
    CmdUndo, CmdRedo, CmdFind, CmdRecordMacro, CmdPlayMacro, CmdViewPresentation, CmdViewGraphics, CmdModelDemo,
    CmdConfigure, CmdExportHtml, CmdExportPng, CmdDocInfo, CmdGitStatus, CmdGitStage, CmdGitCommit, CmdGitLog, CmdGuide,
    CmdAbout, CmdHelp, CmdShortcuts, CmdProfileBase = 1100
};

const char* kPresentationTemplate =
    "<content_layer>\nNew Presentation\n</content_layer>\n<presentation_layer>\n    <containers>\n        h1\n"
    "    </containers>\n    <styles>\n        color: '#357438'; font-size: '26px'\n    </styles>\n</presentation_layer>\n"
    "<script_layer>\n// TODO: Add interactivity\n</script_layer>\n<to_do>\n1. Write the content.\n</to_do>\n";

std::string exeDirectory() {
    wchar_t buf[MAX_PATH * 2] = {0};
    GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    return fs::path(buf).parent_path().u8string();
}

bool isHababFile(const std::string& path) {
    std::ifstream f(fs::u8path(path), std::ios::binary);
    char magic[8] = {0};
    f.read(magic, 8);
    return f.gcount() == 8 && std::string(magic, 8) == std::string("\x89HABAB\r\n", 8);
}

// Runs a command and captures stdout+stderr (used by the Git tools).
bool runCapture(const std::wstring& cmdline, const std::wstring& cwd, std::string& output, DWORD& exitCode) {
    SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = wr;
    si.hStdError = wr;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};
    std::wstring cmd = cmdline;
    BOOL ok = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, cwd.c_str(), &si, &pi);
    CloseHandle(wr);
    if (!ok) { CloseHandle(rd); return false; }
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(rd, buf, sizeof buf, &n, nullptr) && n > 0) output.append(buf, n);
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(rd);
    return true;
}

std::wstring quoteArg(const std::wstring& a) {
    std::wstring o = L"\"";
    for (wchar_t c : a) { if (c == L'"') o += L'\\'; o += c; }
    return o + L"\"";
}

// Tab / Shift+Tab inside a menu (after Alt, F10 or a click) move to the next / previous menu of
// the menu bar, like ← / →. Windows menus ignore Tab by default.
LRESULT CALLBACK MenuTabHook(int code, WPARAM wp, LPARAM lp) {
    if (code == MSGF_MENU) {
        MSG* m = reinterpret_cast<MSG*>(lp);
        if (m->message == WM_KEYDOWN && m->wParam == VK_TAB) {
            // Inject a real arrow key press so the menu loop handles it exactly like the user's ← / →.
            WORD vk = GetKeyState(VK_SHIFT) < 0 ? VK_LEFT : VK_RIGHT;
            INPUT in[2] = {};
            in[0].type = in[1].type = INPUT_KEYBOARD;
            in[0].ki.wVk = in[1].ki.wVk = vk;
            in[0].ki.dwFlags = in[1].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
            in[1].ki.dwFlags |= KEYEVENTF_KEYUP;
            SendInput(2, in, sizeof(INPUT));
            return 1;  // the menu never sees the Tab itself
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

class MainWindow : public Host {
public:
    HWND hwnd = nullptr;
    Settings settings;
    MenuBuilder menus;
    std::unique_ptr<PresentationView> presentation;
    std::unique_ptr<GraphicsView> graphics;
    bool graphicsActive = false;
    std::string currentFile;
    ConfigManager configManager;
    std::unique_ptr<OAuthClient> oauth;
    std::string activeProfile;
    HACCEL accel = nullptr;

    HWND mainWindow() override { return hwnd; }
    void log(const std::string& m) override { if (presentation) presentation->log(m); }
    void documentStateChanged() override { updateTitle(); }

    // ---------------------------------------------------------------- menus
    void buildMenu() {
        HMENU old = GetMenu(hwnd);
        MenuBuilder& m = menus;
        HMENU bar = m.bar();
        HMENU file = m.popup();
        m.item(file, CmdNew, "New...", L"Ctrl+N");
        m.item(file, CmdOpen, "Open...", L"Ctrl+O");
        m.item(file, CmdSave, "Save", L"Ctrl+S");
        m.item(file, CmdSaveAs, "Save As...", L"Ctrl+Shift+S");
        m.separator(file);
        m.item(file, CmdImportObj, "Import OBJ...");
        m.item(file, CmdExportObj, "Export OBJ...");
        m.separator(file);
        m.item(file, CmdRenderImage, "Render Image...");
        m.item(file, CmdRenderAnim, "Render Animation...");
        m.separator(file);
        m.item(file, CmdSettings, "Settings...", L"Ctrl+,");
        m.separator(file);
        m.item(file, CmdExit, "Exit");
        m.cascade(bar, file, "File", true);

        HMENU edit = m.popup();
        m.item(edit, CmdUndo, "Undo", L"Ctrl+Z");
        m.item(edit, CmdRedo, "Redo", L"Ctrl+Y");
        m.separator(edit);
        m.item(edit, CmdFind, "Find...", L"Ctrl+F");
        m.separator(edit);
        m.item(edit, CmdRecordMacro, "Record Macro", L"", presentation && presentation->recording);
        m.item(edit, CmdPlayMacro, "Play Macro");
        m.cascade(bar, edit, "Edit", true);

        HMENU view = m.popup();
        m.radio(view, CmdViewPresentation, "Presentation Editor", !graphicsActive);
        m.radio(view, CmdViewGraphics, "Graphics Editor (2D / 3D)", graphicsActive);
        m.cascade(bar, view, "View", true);

        HMENU llm = m.popup();
        m.item(llm, CmdModelDemo, "Run Model Demo");
        m.cascade(bar, llm, "LLM Assistant", true);

        HMENU ext = m.popup();
        m.item(ext, CmdConfigure, "Configure Profiles...");
        m.separator(ext);
        auto profiles = configManager.getProfileNames();
        if (profiles.empty()) m.item(ext, 0, "No profiles configured");
        for (size_t i = 0; i < profiles.size() && i < 90; ++i)
            m.raw(ext, CmdProfileBase + static_cast<UINT>(i), W(profiles[i]), profiles[i] == activeProfile);
        m.cascade(bar, ext, "External Models", true);

        HMENU exp = m.popup();
        m.item(exp, CmdExportHtml, "Export to HTML");
        m.item(exp, CmdExportPng, "Export Render to PNG...");
        m.item(exp, CmdExportObj, "Export OBJ...");
        m.cascade(bar, exp, "Export", true);

        HMENU tools = m.popup();
        m.item(tools, CmdDocInfo, "Document Info");
        m.item(tools, CmdSettings, "Settings...");
        m.separator(tools);
        m.item(tools, CmdGitStatus, "Git Status");
        m.item(tools, CmdGitStage, "Git Stage Current File");
        m.item(tools, CmdGitCommit, "Git Commit...");
        m.item(tools, CmdGitLog, "Git Log");
        m.cascade(bar, tools, "Tools", true);

        HMENU help = m.popup();
        m.item(help, CmdHelp, "Help Contents...", L"F1");
        m.item(help, CmdShortcuts, "Keyboard Shortcuts");
        m.item(help, CmdGuide, "Graphics Guide");
        m.separator(help);
        m.item(help, CmdAbout, "About");
        m.cascade(bar, help, "Help", true);

        m.applyBackground(bar);
        SetMenu(hwnd, bar);
        if (old) DestroyMenu(old);
        DrawMenuBar(hwnd);
    }

    void rebuildMenu() {
        // Item data of the old menu must outlive it; keep it until the new menu is installed.
        MenuBuilder fresh;
        std::swap(fresh, menus);
        buildMenu();
        fresh.clear();
    }

    void createAccelerators() {
        ACCEL a[] = {
            {FCONTROL | FVIRTKEY, 'N', CmdNew}, {FCONTROL | FVIRTKEY, 'O', CmdOpen}, {FCONTROL | FVIRTKEY, 'S', CmdSave},
            {FCONTROL | FSHIFT | FVIRTKEY, 'S', CmdSaveAs}, {FCONTROL | FVIRTKEY, 'Z', CmdUndo}, {FCONTROL | FVIRTKEY, 'Y', CmdRedo},
            {FCONTROL | FSHIFT | FVIRTKEY, 'Z', CmdRedo}, {FCONTROL | FVIRTKEY, VK_OEM_COMMA, CmdSettings},
            {FCONTROL | FVIRTKEY, 'F', CmdFind}, {FVIRTKEY, VK_F1, CmdHelp},
        };
        accel = CreateAcceleratorTableW(a, static_cast<int>(sizeof(a) / sizeof(a[0])));
    }

    // ---------------------------------------------------------------- workspaces
    void updateTitle() {
        std::wstring title;
        if (graphicsActive && graphics) {
            title = T("Haba Editor") + L" - " + W(graphics->session().displayName()) + L" [" + T(graphics->session().typeName()) + L"]";
        } else {
            std::wstring name = currentFile.empty() ? T("Untitled.haba") : fs::u8path(currentFile).filename().wstring();
            title = T("Haba Editor") + L" - " + name + L" [" + T("Presentation") + L"]";
        }
        SetWindowTextW(hwnd, title.c_str());
    }

    void layout() {
        RECT rc;
        GetClientRect(hwnd, &rc);
        if (presentation) move(presentation->hwnd(), 0, 0, rc.right, rc.bottom);
        if (graphics) move(graphics->hwnd(), 0, 0, rc.right, rc.bottom);
    }

    void showWorkspace(bool gfx) {
        graphicsActive = gfx && graphics;
        ShowWindow(presentation->hwnd(), graphicsActive ? SW_HIDE : SW_SHOW);
        if (graphics) ShowWindow(graphics->hwnd(), graphicsActive ? SW_SHOW : SW_HIDE);
        CheckMenuItem(GetMenu(hwnd), CmdViewPresentation, graphicsActive ? MF_UNCHECKED : MF_CHECKED);
        CheckMenuItem(GetMenu(hwnd), CmdViewGraphics, graphicsActive ? MF_CHECKED : MF_UNCHECKED);
        layout();
        updateTitle();
    }

    bool installGraphics(std::unique_ptr<Session> s) {
        if (graphics && !graphics->confirmClose()) return false;
        graphics.reset();
        if (s->is3D()) graphics = std::make_unique<Editor3DView>(hwnd, std::move(s), *this);
        else graphics = std::make_unique<Editor2DView>(hwnd, std::move(s), *this);
        refreshTheme(hwnd);
        showWorkspace(true);
        return true;
    }

    void createDocument(const std::string& kind) {
        if (kind == "presentation") {
            presentation->setRawText(kPresentationTemplate);
            currentFile.clear();
            showWorkspace(false);
            log(tr("Created a new presentation."));
            return;
        }
        int type = kind == "2d" ? HG_DOC_2D : kind == "3d" ? HG_DOC_3D : kind == "anim2d" ? HG_DOC_ANIM2D : HG_DOC_ANIM3D;
        std::unique_ptr<Session> s(Session::createNew(type));
        if (!s) { message(hwnd, "Graphics Engine Not Built", W(lastEngineError()), MB_OK | MB_ICONERROR); return; }
        std::string kindName = s->typeName();
        if (installGraphics(std::move(s))) log(format(tr("Created a new {kind} document."), {{"kind", tr(kindName)}}));
    }

    void newFile() {
        if (auto kind = askNewDocumentKind(hwnd, "presentation")) createDocument(*kind);
    }

    void showGraphics() {
        if (graphics) { showWorkspace(true); return; }
        if (auto kind = askNewDocumentKind(hwnd, "3d")) createDocument(*kind);
        else CheckMenuItem(GetMenu(hwnd), CmdViewGraphics, MF_UNCHECKED);
    }

    bool openPath(const std::string& path) {
        if (path.size() > 6 && (path.substr(path.size() - 6) == ".habab" || isHababFile(path))) {
            std::string err;
            std::unique_ptr<Session> s(Session::open(path, err));
            if (!s) {
                message(hwnd, "Open Failed",
                        W(format(tr("Could not open {name}:"), {{"name", fs::u8path(path).filename().u8string()}})) + L"\n" + W(err),
                        MB_OK | MB_ICONERROR);
                return false;
            }
            std::string kindName = s->typeName();
            if (!installGraphics(std::move(s))) return false;
            log(format(tr("Opened {path} ({kind})"), {{"path", path}, {"kind", tr(kindName)}}));
            return true;
        }
        std::ifstream f(fs::u8path(path), std::ios::binary);
        if (!f) {
            message(hwnd, "File Load Error", W(format(tr("Could not load file: {error}"), {{"error", path}})), MB_OK | MB_ICONERROR);
            return false;
        }
        std::stringstream ss;
        ss << f.rdbuf();
        presentation->setRawText(ss.str());
        currentFile = path;
        showWorkspace(false);
        return true;
    }

    void openFile() {
        auto p = ui::openFile(hwnd, {{"All Haba Documents", L"*.haba;*.habab"}, {"Haba Presentations", L"*.haba"},
                                     {"Haba Graphics", L"*.habab"}, {"All Files", L"*.*"}});
        if (p) openPath(*p);
    }

    bool savePresentation(bool ask) {
        std::string path = currentFile;
        if (ask || path.empty()) {
            auto p = saveFile(hwnd, {{"Haba Presentations", L"*.haba"}, {"All Files", L"*.*"}}, L"haba");
            if (!p) return false;
            path = *p;
        }
        HabaParser parser;
        HabaData data = parser.parse(presentation->rawText());
        data.script = presentation->scriptText();
        std::ofstream f(fs::u8path(path), std::ios::binary | std::ios::trunc);
        if (!f) { message(hwnd, "Save Failed", W(path), MB_OK | MB_ICONERROR); return false; }
        f << parser.build(data);
        currentFile = path;
        updateTitle();
        return true;
    }

    bool confirmExit() {
        if (graphics && !graphics->confirmClose()) return false;
        return true;
    }

    GraphicsView* activeGraphics(const char* feature) {
        if (graphicsActive && graphics) return graphics.get();
        message(hwnd, feature, W(format(tr("{feature} works on 2D/3D documents."), {{"feature", tr(feature)}})) + L"\n" +
                                   T("Use File > New... or File > Open... to create or open a .habab document."),
                MB_OK | MB_ICONINFORMATION);
        return nullptr;
    }

    // ---------------------------------------------------------------- settings
    void applySettings(const std::string& themeKey, const std::string& language) {
        bool langChanged = language != currentLanguage();
        settings.setTheme(themeKey);
        settings.setLanguage(language);
        if (!settings.save()) log(format(tr("Could not save settings to {path}"), {{"path", settings.path()}}));
        setCurrentTheme(settings.theme());
        if (langChanged) setLanguage(settings.language());
        theme().rebuild(currentLanguage());
        if (langChanged) retranslate();
        else {
            rebuildMenu();  // menu background brush was recreated
            if (graphics) graphics->onThemeChanged();
        }
        refreshTheme(hwnd);
        updateTitle();
    }

    void retranslate() {
        // Rebuild translated UI in place; documents (and unsaved state) are kept.
        std::string raw = presentation->rawText(), console = presentation->consoleText();
        bool recording = presentation->recording;
        auto macro = presentation->macro;
        presentation = std::make_unique<PresentationView>(hwnd, *this);
        presentation->onModelDemo = [this] { runModelDemo(); };
        presentation->setRawText(raw);
        presentation->setConsoleText(console);
        presentation->recording = recording;
        presentation->macro = macro;
        if (graphics) {
            int sel = graphics->selectedId();
            float frame = graphics->session().frame;
            std::unique_ptr<Session> s = graphics->releaseSession();
            graphics.reset();
            s->frame = frame;
            if (s->is3D()) graphics = std::make_unique<Editor3DView>(hwnd, std::move(s), *this);
            else graphics = std::make_unique<Editor2DView>(hwnd, std::move(s), *this);
            graphics->setSelectedId(sel);
            graphics->refreshPanels();
        }
        rebuildMenu();
        showWorkspace(graphicsActive);
    }

    // ---------------------------------------------------------------- presentation tools
    void runModelDemo() {
        if (activeProfile.empty()) {
            message(hwnd, "LLM Assistant", T("Please select an active profile from the External Models menu."), MB_OK | MB_ICONWARNING);
            return;
        }
        oauth = std::make_unique<OAuthClient>(configManager.getConfiguration(activeProfile));
        if (!oauth->isAuthenticated()) {
            oauth->initiateAuthorization();
            if (!oauth->finishAuthorization()) {
                message(hwnd, "LLM Assistant", T("Authentication failed. Please check your configuration."), MB_OK | MB_ICONERROR);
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
            message(hwnd, "LLM Assistant", T("Model demo finished. 'TODO' items have been updated."), MB_OK | MB_ICONINFORMATION);
        } else {
            message(hwnd, "LLM Assistant", T("No 'TODO:' items found to process."), MB_OK | MB_ICONINFORMATION);
        }
    }

    void exportHtml() {
        HabaParser parser;
        HabaData data = parser.parse(presentation->rawText());
        data.script = presentation->scriptText();
        auto p = saveFile(hwnd, {{"HTML Files", L"*.html"}, {"All Files", L"*.*"}}, L"html", "Export to HTML");
        if (!p) return;
        std::ofstream f(fs::u8path(*p), std::ios::binary | std::ios::trunc);
        if (!f) { message(hwnd, "Export Error", T("Failed to export HTML:") + L"\n" + W(*p), MB_OK | MB_ICONERROR); return; }
        f << generateHtml(data);
        message(hwnd, "Export Successful", T("HTML file exported successfully to:") + L"\n" + W(*p), MB_OK | MB_ICONINFORMATION);
    }

    std::string activePath() const {
        if (graphicsActive && graphics) return graphics->session().path;
        return currentFile;
    }

    std::wstring gitRoot() {
        std::string path = activePath();
        if (path.empty()) {
            message(hwnd, "Git Status", T("No file opened. Please open a file in a git repository."), MB_OK | MB_ICONERROR);
            return L"";
        }
        for (fs::path d = fs::absolute(fs::u8path(path)).parent_path();; d = d.parent_path()) {
            std::error_code ec;
            if (fs::exists(d / ".git", ec)) return d.wstring();
            if (d == d.parent_path()) break;
        }
        message(hwnd, "Git Status", T("The current file is not in a git repository."), MB_OK | MB_ICONERROR);
        return L"";
    }

    void git(const char* englishTitle, const std::wstring& args, const char* emptyMessage) {
        std::wstring root = gitRoot();
        if (root.empty()) return;
        std::string out;
        DWORD code = 0;
        if (!runCapture(L"git " + args, root, out, code)) {
            message(hwnd, englishTitle, T("Git command not found. Make sure git is installed and in your PATH."), MB_OK | MB_ICONERROR);
            return;
        }
        if (out.empty() && emptyMessage) out = tr(emptyMessage);
        showTextWindow(hwnd, T(englishTitle), W(out));
    }

    void gitCommit() {
        std::wstring root = gitRoot();
        if (root.empty()) return;
        auto msg = promptText(hwnd, "Git Commit...", "Enter commit message:", "");
        if (!msg) return;
        if (msg->empty()) { message(hwnd, "Git Commit...", T("Commit message cannot be empty."), MB_OK | MB_ICONERROR); return; }
        std::string out;
        DWORD code = 0;
        if (!runCapture(L"git commit -m " + quoteArg(W(*msg)), root, out, code)) {
            message(hwnd, "Git Commit...", T("Git command not found. Make sure git is installed and in your PATH."), MB_OK | MB_ICONERROR);
            return;
        }
        message(hwnd, "Git Commit...", code == 0 ? T("Changes committed successfully.") : W(out), MB_OK | (code == 0 ? MB_ICONINFORMATION : MB_ICONWARNING));
    }

    void documentInfo() {
        std::wstring body;
        if (graphicsActive && graphics) {
            HgDoc* d = graphics->session().doc();
            int n = hg_doc_info_json(d, nullptr, 0);
            std::string json(static_cast<size_t>(n) + 1, '\0');
            hg_doc_info_json(d, &json[0], n + 1);
            json.resize(static_cast<size_t>(n));
            body = W(json) + L"\n\n" + W(format(tr("engine: {version} ({threads} threads)"),
                                                {{"version", hg_version()}, {"threads", std::to_string(hg_thread_count())}}));
        } else {
            HabaParser parser;
            HabaData data = parser.parse(presentation->rawText());
            size_t lines = data.content.empty() ? 0 : std::count(data.content.begin(), data.content.end(), '\n') + 1;
            body = W(format(tr("Presentation: {name}"), {{"name", currentFile.empty() ? tr("Untitled.haba") : currentFile}})) + L"\n" +
                   W(format(tr("Content lines: {count}"), {{"count", std::to_string(lines)}})) + L"\n" +
                   W(format(tr("Styled containers: {count}"), {{"count", std::to_string(data.presentation_items.size())}})) + L"\n" +
                   W(format(tr("Script characters: {count}"), {{"count", std::to_string(presentation->scriptText().size())}}));
        }
        message(hwnd, "Document Info", body, MB_OK | MB_ICONINFORMATION);
    }

    // ---------------------------------------------------------------- commands
    void command(UINT id) {
        switch (id) {
            case CmdNew: newFile(); break;
            case CmdOpen: openFile(); break;
            case CmdSave: if (graphicsActive && graphics) graphics->save(); else savePresentation(currentFile.empty()); break;
            case CmdSaveAs: if (graphicsActive && graphics) graphics->saveAs(); else savePresentation(true); break;
            case CmdImportObj: if (auto g = activeGraphics("Import OBJ")) g->importObj(); break;
            case CmdExportObj: if (auto g = activeGraphics("Export OBJ")) g->exportObj(); break;
            case CmdExportPng:
            case CmdRenderImage: if (auto g = activeGraphics("Render Image")) g->renderImage(); break;
            case CmdRenderAnim:
                if (auto g = activeGraphics("Render Animation")) {
                    if (!g->session().animated() &&
                        message(hwnd, "Render Animation", T("This document is not animated. Render a single frame?"), MB_YESNO | MB_ICONQUESTION) != IDYES)
                        break;
                    g->renderAnimation();
                }
                break;
            case CmdSettings:
                showSettingsDialog(hwnd, settings.theme(), settings.language(),
                                   [this](const std::string& t, const std::string& l) { applySettings(t, l); });
                break;
            case CmdExit: if (confirmExit()) DestroyWindow(hwnd); break;
            case CmdUndo: if (graphicsActive && graphics) graphics->undo(); else presentation->undo(); break;
            case CmdRedo: if (graphicsActive && graphics) graphics->redo(); else presentation->redo(); break;
            case CmdFind:
                showWorkspace(false);
                if (auto t = promptText(hwnd, "Find...", "Find...", "")) {
                    if (!presentation->find(W(*t))) message(hwnd, "Find...", T("Text not found."), MB_OK | MB_ICONINFORMATION);
                }
                break;
            case CmdRecordMacro:
                presentation->recording = !presentation->recording;
                if (presentation->recording) presentation->macro.clear();
                log(presentation->recording ? tr("Macro recording started.") : tr("Macro recording stopped."));
                CheckMenuItem(GetMenu(hwnd), CmdRecordMacro, presentation->recording ? MF_CHECKED : MF_UNCHECKED);
                break;
            case CmdPlayMacro:
                if (!presentation->macro.empty()) {
                    showWorkspace(false);
                    HWND raw = FindWindowExW(presentation->hwnd(), nullptr, MSFTEDIT_CLASS, nullptr);
                    SetFocus(raw);
                    for (wchar_t c : std::vector<wchar_t>(presentation->macro)) SendMessageW(raw, WM_CHAR, c, 0);
                    log(tr("Macro playback finished."));
                }
                break;
            case CmdViewPresentation: showWorkspace(false); break;
            case CmdViewGraphics: showGraphics(); break;
            case CmdModelDemo: runModelDemo(); break;
            case CmdConfigure:
                message(hwnd, "Configure Profiles...",
                        T("Profiles are stored in oauth_profiles.json in your QuantaHaba configuration folder. "
                          "Edit that file to add, change or remove OAuth profiles, then restart the editor."),
                        MB_OK | MB_ICONINFORMATION);
                break;
            case CmdExportHtml: exportHtml(); break;
            case CmdDocInfo: documentInfo(); break;
            case CmdGitStatus: git("Git Status", L"status --porcelain", N_("Working tree clean.")); break;
            case CmdGitStage: {
                std::wstring root = gitRoot();
                if (root.empty()) break;
                std::string out;
                DWORD code = 0;
                runCapture(L"git add " + quoteArg(fs::absolute(fs::u8path(activePath())).wstring()), root, out, code);
                message(hwnd, "Git Stage Current File",
                        code == 0 ? W(format(tr("File '{name}' staged successfully."), {{"name", fs::u8path(activePath()).filename().u8string()}})) : W(out),
                        MB_OK | (code == 0 ? MB_ICONINFORMATION : MB_ICONERROR));
                break;
            }
            case CmdGitCommit: gitCommit(); break;
            case CmdGitLog: git("Git Log", L"log --graph --oneline --decorate --all", N_("No commits in repository.")); break;
            // Help Contents (F1), Keyboard Shortcuts and Graphics Guide share one help window.
            case CmdHelp: showHelp(hwnd); break;
            case CmdShortcuts: showHelp(hwnd, helpShortcutsTopic()); break;
            case CmdGuide: showHelp(hwnd, helpGraphicsTopic()); break;
            case CmdAbout:
                message(hwnd, "About Haba Editor",
                        T("Haba Editor") + L"\n\n" + T("Presentation, 2D, 3D and animation authoring for QuantaHaba.") + L"\n\n" +
                            W(hg_version()) + L" - " + std::to_wstring(hg_thread_count()) + L" threads",
                        MB_OK | MB_ICONINFORMATION);
                break;
            default:
                if (id >= CmdProfileBase && id < CmdProfileBase + 90) {
                    auto profiles = configManager.getProfileNames();
                    size_t i = id - CmdProfileBase;
                    if (i < profiles.size()) {
                        activeProfile = profiles[i];
                        log(format(tr("Active OAuth profile set to: {name}"), {{"name", activeProfile}}));
                        rebuildMenu();
                    }
                }
        }
    }

    static LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE)
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
        auto* w = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        LRESULT r = 0;
        if (handleThemeMessage(h, msg, wp, lp, r)) return r;
        switch (msg) {
            case WM_ERASEBKGND: paintBackground(h, reinterpret_cast<HDC>(wp)); return 1;
            case WM_SIZE: if (w) w->layout(); return 0;
            case WM_COMMAND: if (w && HIWORD(wp) <= 1 && lp == 0) w->command(LOWORD(wp)); return 0;
            case WM_CLOSE: if (w && w->confirmExit()) DestroyWindow(h); return 0;
            case WM_DESTROY:
                if (w) { w->graphics.reset(); w->presentation.reset(); }
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(h, msg, wp, lp);
    }
};

}  // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int nCmdShow) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_BAR_CLASSES | ICC_TAB_CLASSES | ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    LoadLibraryW(L"Msftedit.dll");

    // Shared catalogs live next to the executable (packaged) or in src/p/locales (source tree).
    for (const auto& dir : localeSearchPath(exeDirectory())) {
        std::error_code ec;
        if (fs::exists(fs::u8path(dir) / "es.json", ec)) { setLocaleDirectory(dir); break; }
    }
    auto* app = new MainWindow();
    setLanguage(app->settings.language());
    setCurrentTheme(app->settings.theme());
    theme().rebuild(currentLanguage());

    WNDCLASSW wc = {};
    wc.lpfnWndProc = MainWindow::Proc;
    wc.hInstance = hInstance;
    wc.lpszClassName = L"HabaGUIEditor";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    RegisterClassW(&wc);
    app->hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, L"HabaGUIEditor", T("Haba Editor").c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                CW_USEDEFAULT, CW_USEDEFAULT, 1320, 840, nullptr, nullptr, hInstance, app);
    if (!app->hwnd) return 1;
    app->presentation = std::make_unique<PresentationView>(app->hwnd, *app);
    app->presentation->onModelDemo = [app] { app->runModelDemo(); };
    app->buildMenu();
    app->createAccelerators();
    HHOOK menuHook = SetWindowsHookExW(WH_MSGFILTER, MenuTabHook, nullptr, GetCurrentThreadId());
    app->showWorkspace(false);
    refreshTheme(app->hwnd);

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc > 1) {
        std::string path = narrow(argv[1]);
        std::error_code ec;
        if (fs::exists(fs::u8path(path), ec)) app->openPath(path);
        else message(app->hwnd, "File Not Found", W(format(tr("The specified file does not exist: {path}"), {{"path", path}})), MB_OK | MB_ICONWARNING);
    }
    if (argv) LocalFree(argv);

    ShowWindow(app->hwnd, nCmdShow);
    UpdateWindow(app->hwnd);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (HWND help = helpWindow()) {  // keyboard navigation in the modeless help window
            if (IsChild(help, msg.hwnd) || msg.hwnd == help)
                if (IsDialogMessageW(help, &msg)) continue;
        }
        if (TranslateAcceleratorW(app->hwnd, app->accel, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (menuHook) UnhookWindowsHookEx(menuHook);
    delete app;
    CoUninitialize();
    return static_cast<int>(msg.wParam);
}

#else  // ----------------------------------------------------------------- non-Windows

#include <iostream>

// Built only when neither Win32 nor a native backend is available (Linux without the X11 /
// FreeType / fontconfig development files). The native editor lives in editor/native.
int main() {
    std::cout << "Haba GUI Editor (stub build)\n"
                 "This build has no GUI backend: the X11, Xext, FreeType and fontconfig development files\n"
                 "were not found when it was configured. Install them and rebuild, e.g. on Debian/Ubuntu:\n"
                 "  sudo apt-get install libx11-dev libxext-dev libfreetype-dev libfontconfig-dev pkg-config\n"
                 "  scripts/install.sh            (builds and installs the native editor)\n"
                 "The graphics CLI works without a GUI:  habab-tool --help\n";
    return 0;
}

#endif
