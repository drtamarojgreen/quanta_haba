// EditorApp.h - the native editor's main window (menus, workspaces, file, export, LLM and Git
// commands) behind a small interface, so the editor can run as a program (main.cpp) and be driven
// headlessly by tests (tests/c/test_ui.cpp on the NullPlatform backend).
#pragma once
#include <memory>
#include <string>
#include <vector>

namespace haba {
class Session;
class PageLibrary;
namespace ui {

class ContextView;
class Window;
class PresentationView;
class MainWindow;

class EditorApp {
public:
    EditorApp();  // reads settings from configDirectory() (QUANTA_HABA_CONFIG_DIR in tests)
    ~EditorApp();
    EditorApp(const EditorApp&) = delete;
    EditorApp& operator=(const EditorApp&) = delete;

    // Applies the saved language and theme and builds the window (not shown yet).
    void create();
    Window* window() const;
    bool openPath(const std::string& path);
    bool openInContext(const std::string& path);  // as a large text document
    void offerPageStore();  // asks to install TissDB if it is missing (at start-up)
    void setPageLibrary(std::unique_ptr<PageLibrary> library);  // before the context editor is used (tests)

    // Runs a menu item by its English labels, e.g. ("File", "Save As..."); profile names match as
    // they are. False when the menu or item does not exist or is disabled.
    bool runMenuItem(const std::string& englishMenu, const std::string& englishItem);
    std::vector<std::string> menuTitles() const;  // translated, in menu bar order
    std::vector<std::string> menuItems(const std::string& englishMenu) const;  // translated labels

    // State, for tests.
    bool graphicsActive() const;
    Session* session() const;  // graphics document, or nullptr
    ContextView* context() const;  // null when another workspace is shown
    PresentationView* presentation() const;
    std::string currentFile() const;
    std::string activeProfile() const;

    void shutdown();  // closes documents and windows

private:
    std::unique_ptr<MainWindow> impl_;
};

// The gui_editor program: parses arguments, opens the display and runs the event loop.
int runEditor(int argc, char** argv);

}  // namespace ui
}  // namespace haba
