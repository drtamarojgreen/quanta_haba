// ContextPanel.h - the context editor (large text documents) in the Win32 editor. It is the same view as
// in the native editor (editor/native/ContextView), running on the portable toolkit in a child window.
//
// The portable toolkit and the Win32 editor both use the namespace haba::ui. On Windows the toolkit is
// compiled into haba::portable_ui instead (see CMakeLists.txt); this header is the border between them
// and must not include either.
#pragma once
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct HWND__;

namespace haba {

struct ContextHostCalls {  // dialogs and messages of the Win32 editor; text is UTF-8, titles are English
    enum Buttons { Ok, YesNo, YesNoCancel };
    enum Icon { Info, Warning, Error, Question };
    enum Answer { AnswerOk, AnswerYes, AnswerNo, AnswerCancel };
    std::function<Answer(const std::string& title, const std::string& body, Buttons, Icon)> message;
    std::function<std::optional<std::string>(const std::string& title, const std::string& label, const std::string& initial)> prompt;
    std::function<std::optional<std::string>()> askSavePath;
    std::function<void(const std::string&)> log;
    std::function<bool()> installPageStore;                      // asks the user to install TissDB; false: not now
    std::function<void()> stateChanged;                          // title, unsaved changes
    std::function<void(const std::string& dictionary, bool on)> spellingChanged;
    std::function<void(const std::vector<std::string>& dictionaries)> favoritesChanged;
};

class ContextPanel {
public:
    // `spelling`: saved choice of dictionary, "" for the default, "off". `favorites`: starred dictionaries.
    ContextPanel(HWND__* parent, const std::string& exeDirectory, const std::string& spelling, std::vector<std::string> favorites, ContextHostCalls calls);
    ~ContextPanel();
    HWND__* hwnd() const;
    void themeChanged();
    void languageChanged();  // rebuilds the view; the document stays

    void start();
    bool open(const std::string& path);
    void newDocument();
    bool save(bool ask);
    bool confirmClose();
    void undo();
    void redo();
    void find(bool replace);
    void findNext(bool forward);
    void nextMisspelling();
    void goToPage();
    void focus();
    std::string path() const;
    std::string displayName() const;  // with * when there are unsaved changes
    std::string info() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace haba
