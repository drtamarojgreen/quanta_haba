// ContextPanel.cpp - compiled with the portable toolkit, not with the Win32 editor (see ContextPanel.h).
#include "ContextPanel.h"
#include "ContextView.h"
#include "Settings.h"
#include "TissDbPages.h"
#include "Win32Embedded.h"
#include <windows.h>

namespace haba {
namespace ui {

// The parts of NativeUi.h the context view uses, with the dialogs of Windows.
namespace {
ContextHostCalls* hostCalls = nullptr;
}

Answer message(Window*, const std::string& title, const std::string& body, Buttons buttons, Icon icon) {
    return static_cast<Answer>(hostCalls->message(title, body, static_cast<ContextHostCalls::Buttons>(buttons), static_cast<ContextHostCalls::Icon>(icon)));
}

std::optional<std::string> promptText(Window*, const std::string& title, const std::string& label, const std::string& initial) {
    return hostCalls->prompt(title, label, initial);
}

std::optional<std::string> saveFile(Window*, const std::vector<FileFilter>&, const std::string&, const std::string&) { return hostCalls->askSavePath(); }

static_assert(int(Buttons::YesNoCancel) == ContextHostCalls::YesNoCancel && int(Icon::Question) == ContextHostCalls::Question &&
              int(Answer::Cancel) == ContextHostCalls::AnswerCancel, "same order as in NativeUi.h");

}  // namespace ui

struct ContextPanel::Impl : ui::Host {
    ContextHostCalls calls;
    ui::Win32Platform* platform = nullptr;
    std::unique_ptr<PageLibrary> library;
    std::unique_ptr<ui::Window> window;
    ui::ContextView* view = nullptr;

    ui::Window* mainWindow() override { return window.get(); }
    void log(const std::string& m) override { calls.log(m); }
    void documentStateChanged() override { calls.stateChanged(); }
    bool installPageStore() override { return calls.installPageStore(); }

    void build(ui::ContextView::State state) {
        view = new ui::ContextView(window->root(), *this, *library, std::move(state));
        view->onSpelling = calls.spellingChanged;
        view->onFavorites = calls.favoritesChanged;
        view->setGeometry(0, 0, window->width(), window->height());
    }
    // What the panel's methods do is drawn with the next WM_PAINT.
    struct Waker {
        ui::Win32Platform* p;
        ~Waker() { p->wake(); }
    };
    Waker use() { return Waker{platform}; }
};

ContextPanel::ContextPanel(HWND parent, const std::string& exeDirectory, const std::string& spelling, std::vector<std::string> favorites, ContextHostCalls calls) : impl_(std::make_unique<Impl>()) {
    Impl& d = *impl_;
    d.calls = std::move(calls);
    ui::hostCalls = &d.calls;
    d.platform = &ui::Win32Platform::install(parent);
    d.library = std::make_unique<TissDbLibrary>(TissDbOptions::fromEnvironment(configDirectory(), exeDirectory));
    d.window = std::make_unique<ui::Window>("", 800, 600);
    d.window->onLayout = [&d] { if (d.view) d.view->setGeometry(0, 0, d.window->width(), d.window->height()); };
    // As in the native editor; Ctrl+F, F3, ... are accelerators of the main window.
    ui::ContextView::State state;
    state.spelling = spelling != "off";
    if (state.spelling) state.dictionary = spelling;
    state.favorites = std::move(favorites);
    d.build(std::move(state));
}

ContextPanel::~ContextPanel() {
    delete impl_->view;
    impl_->view = nullptr;
    impl_->window.reset();
    impl_->library.reset();
}

HWND ContextPanel::hwnd() const { return impl_->platform->child(); }

void ContextPanel::themeChanged() {
    auto w = impl_->use();
    impl_->window->update();
}

void ContextPanel::languageChanged() {
    auto w = impl_->use();
    ui::ContextView::State state = impl_->view->release();
    delete impl_->view;
    impl_->build(std::move(state));
    impl_->window->update();
}

void ContextPanel::start() { auto w = impl_->use(); impl_->view->start(); }
bool ContextPanel::open(const std::string& path) { auto w = impl_->use(); return impl_->view->open(path); }
void ContextPanel::newDocument() { auto w = impl_->use(); impl_->view->newDocument(); }
bool ContextPanel::save(bool ask) { auto w = impl_->use(); return impl_->view->save(ask); }
bool ContextPanel::confirmClose() { auto w = impl_->use(); return impl_->view->confirmClose(); }
void ContextPanel::undo() { auto w = impl_->use(); impl_->view->undo(); }
void ContextPanel::redo() { auto w = impl_->use(); impl_->view->redo(); }
void ContextPanel::find(bool replace) { auto w = impl_->use(); focus(); impl_->view->showFind(replace); }
void ContextPanel::findNext(bool forward) { auto w = impl_->use(); impl_->view->findNext(forward); }
void ContextPanel::nextMisspelling() { auto w = impl_->use(); impl_->view->nextMisspelling(); }
void ContextPanel::goToPage() { auto w = impl_->use(); impl_->view->goToPageDialog(); focus(); }
void ContextPanel::focus() { SetFocus(hwnd()); }
std::string ContextPanel::path() const { return impl_->view->path(); }
std::string ContextPanel::info() const { return impl_->view->info(); }

std::string ContextPanel::displayName() const {
    bool dirty = impl_->view->document() && impl_->view->document()->dirty();
    return (dirty ? "*" : "") + impl_->view->displayName();
}

}  // namespace haba
