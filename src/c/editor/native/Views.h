// Views.h - workspaces of the native Haba C++ editor (presentation, 3D, 2D) and its dialogs,
// built on the portable toolkit (src/c/ui). Mirrors src/c/editor/win32/Views.h.
#pragma once
#include "NativeUi.h"
#include "Canvas2DEditor.h"
#include "Session.h"
#include "TimelineModel.h"
#include "Viewport3D.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace haba {
struct TissDbOptions;
namespace ui {

// Implemented by the main window.
class Host {
public:
    virtual ~Host() = default;
    virtual Window* mainWindow() = 0;
    virtual void log(const std::string& message) = 0;
    virtual void documentStateChanged() = 0;  // title / dirty indicator
    virtual bool installPageStore() { return false; }  // asks the user to install TissDB; false: not now
};

// ------------------------------------------------------------------ timeline
class TimelineView : public Widget {
public:
    struct Callbacks {
        std::function<void(int)> onFrame;
        std::function<void(float)> onKey;
        std::function<void(float)> onDeleteKey;
        std::function<std::vector<float>()> keyFrames;
        std::function<void()> onRangeChanged;
    };
    TimelineView(Widget* parent, Session& s, Callbacks cb, std::vector<std::pair<std::string, std::function<void()>>> extraButtons,
                 int extraRowHeight = 0);
    ~TimelineView() override;
    int preferredHeight() const { return 78 + extraRow_; }
    void layout() override;
    bool paintsBackground() const override { return true; }
    void redraw();
    void setFrame(int f, bool notify = true);
    int frame() const { return model_.frame(); }
    bool playing() const { return model_.playing(); }
    void stop();
    int interpolation() const;
    std::function<void(int x, int y, int w)> layoutExtraRow;  // optional second row (2D onion skin)

private:
    void togglePlay();
    void applyRange();
    void paintStrip(Painter& p, int w, int h);
    Session& s_;
    TimelineModel model_;
    Callbacks cb_;
    std::vector<Button*> buttons_;
    Button *playBtn_, *keyBtn_, *delKeyBtn_, *loop_;
    LineEdit *frameEdit_, *startEdit_, *endEdit_, *fpsEdit_;
    ComboBox* interp_;
    Canvas* strip_;
    std::vector<Button*> extra_;
    std::vector<Label*> labels_;
    int extraRow_;
    int timer_ = 0;
};

// ------------------------------------------------------------------ graphics base
class GraphicsView : public Widget {
public:
    GraphicsView(Widget* parent, std::unique_ptr<Session> session, Host& host);
    ~GraphicsView() override;
    Session& session() { return *session_; }
    std::unique_ptr<Session> releaseSession() { return std::move(session_); }

    bool paintsBackground() const override { return true; }
    virtual void refreshPanels() = 0;
    virtual int selectedId() const = 0;
    virtual void setSelectedId(int id) = 0;
    virtual void importObj();
    virtual void exportObj();
    void requestRender();
    void onThemeChanged();

    bool save();
    bool saveAs();
    bool confirmClose();
    void undo();
    void redo();
    void renderImage();
    void renderAnimation();
    void setStatus(const std::string& s);

protected:
    void apply(const Feedback& fb);
    virtual void onFrameChanged() {}
    // Shared viewport plumbing: pixels are re-rendered only when requested or resized.
    void blitViewport(Painter& p, int w, int h, const std::function<void(std::vector<uint8_t>&)>& render);
    ScrollArea* makeSidePanel(std::function<int(int, int)> layoutFn);

    std::unique_ptr<Session> session_;
    Host& host_;
    Label* status_ = nullptr;
    TimelineView* timeline_ = nullptr;
    ScrollArea* side_ = nullptr;
    Canvas* view_ = nullptr;
    std::vector<uint8_t> pixels_;
    bool renderPending_ = true;
    int renderedW_ = 0, renderedH_ = 0;
};

class Editor3DView : public GraphicsView {
public:
    Editor3DView(Widget* parent, std::unique_ptr<Session> s, Host& host);
    void layout() override;
    void refreshPanels() override;
    int selectedId() const override { return ctl_->selected; }
    void setSelectedId(int id) override { ctl_->selected = id; }
    void importObj() override;
    void exportObj() override;
    Viewport3D& controller() { return *ctl_; }

private:
    void onFrameChanged() override;
    void applyTransformFromFields();
    void setMode(Viewport3D::Mode m);
    void syncToolbar();
    void showAddMenu();
    void subdivide();
    void rename();
    void pickColor();
    void materialChanged(bool final);
    int layoutSide(int y0, int w);
    bool viewKey(int k, Mods m);
    void showContextMenu(int x, int y);  // window coordinates
    std::vector<MenuItem> objectMenu();
    std::vector<MenuItem> sceneMenu();
    std::vector<MenuItem> sculptMenu();

    std::unique_ptr<Viewport3D> ctl_;
    std::vector<Widget*> toolbar_;
    Button *modeObj_, *modeSculpt_, *addBtn_, *wire_, *grid_, *render_;
    ComboBox* shadingCombo_;
    GroupBox *outlinerBox_, *xfBox_, *matBox_, *brushBox_;
    ListBox* outliner_;
    Button *showHide_, *rename_;
    Label *stats_, *xfHint_, *xfLabels_[3], *colorLabel_, *matLabels_[3], *matValues_[3];
    LineEdit* xf_[9];
    Button* color_;
    Slider *mat_[3], *radius_, *strength_;
    Button* brushes_[7];
    Label *radiusLabel_, *radiusValue_, *strengthLabel_, *strengthValue_, *hint_;
    Button *invert_, *symmetry_;
    std::vector<int> outlinerIds_;
};

class Editor2DView : public GraphicsView {
public:
    Editor2DView(Widget* parent, std::unique_ptr<Session> s, Host& host);
    void layout() override;
    void refreshPanels() override;
    int selectedId() const override { return ctl_->selected; }
    void setSelectedId(int id) override { ctl_->selected = id; }
    Canvas2DEditor& controller() { return *ctl_; }

private:
    void onFrameChanged() override;
    void syncToolbar();
    void readToolbarStyle();
    void pickStyleColor(bool fill);
    void paintOverlay(Painter& p);
    int layoutSide(int y0, int w);
    bool viewKey(int k, Mods m);
    void showContextMenu(int x, int y);      // window coordinates
    void showLayerMenu(int x, int y);
    void deleteLayerConfirmed();
    void renameLayer();

    std::unique_ptr<Canvas2DEditor> ctl_;
    bool fitted_ = false;
    Button* tools_[6];
    Label *fillLabel_, *strokeLabel_, *opacityLabel_;
    Button *fill_, *noFill_, *stroke_, *noStroke_, *zoom100_, *fit_, *render_;
    LineEdit* width_;
    Slider* opacity_;
    GroupBox *layersBox_, *shapeBox_, *canvasBox_;
    ListBox* layers_;
    Button* layerBtns_[4];
    Label *shapeLabel_, *xfLabels_[5], *canvasX_, *hint_;
    LineEdit *xf_[5], *canvasW_, *canvasH_;
    Button *shapeBtns_[4], *canvasApply_, *bg_;
    Button* onion_ = nullptr;
    LineEdit *onionBefore_ = nullptr, *onionAfter_ = nullptr;
    Label *onionBeforeLabel_ = nullptr, *onionAfterLabel_ = nullptr;
    std::vector<int> layerIds_;  // top first
};

// ------------------------------------------------------------------ presentation workspace
class PresentationView : public Widget {
public:
    PresentationView(Widget* parent, Host& host);
    ~PresentationView() override;
    void layout() override;
    bool paintsBackground() const override { return true; }
    std::string rawText() const;
    void setRawText(const std::string& t);
    std::string scriptText() const;
    void log(const std::string& m);
    std::string consoleText() const;
    void setConsoleText(const std::string& t);
    void updatePreview();
    void undo();
    void redo();
    bool find(const std::string& needle);
    void playMacro();
    void focusRaw();
    // Macro recording on the raw text editor.
    bool recording = false;
    std::string macro;
    std::function<void()> onModelDemo;

private:
    void updateAnalysis();
    void schedule(int& timer, void (PresentationView::*fn)());
    Host& host_;
    Label *rawLabel_, *scriptLabel_;
    TextEdit *raw_, *preview_, *console_, *script_;
    TabWidget* tabs_;
    ListBox *symbols_, *todos_, *tasks_;
    Button *updateBtn_, *demoBtn_;
    std::vector<std::string> consoleLines_;
    bool suppress_ = false;
    int previewTimer_ = 0, analysisTimer_ = 0;
};

// ------------------------------------------------------------------ dialogs
std::optional<std::string> askNewDocumentKind(Window* owner, const std::string& initial);  // "presentation", "2d", ...
// Asks where to install TissDB from (the repository or a folder) and does it. False: not installed.
bool showInstallTissDbDialog(Window* owner, const TissDbOptions& options);
void showSettingsDialog(Window* owner, const std::string& theme, const std::string& language,
                        std::function<void(const std::string&, const std::string&)> apply);
void showRenderImageDialog(Window* owner, Session& s);
void showRenderAnimationDialog(Window* owner, Session& s, Host& host);
void showImageViewer(Window* owner, std::vector<uint8_t> rgba, int w, int h, const std::string& title);
void showTextWindow(Window* owner, const std::string& title, const std::string& body);
// Help ▸ Help Contents…: a modeless window with the help topics of the current language, opened at
// `topicId` ("" keeps the current topic; see Help.h). Opening it again reuses the same window.
void showHelp(Window* owner, const std::string& topicId = "");
struct HelpState {  // what the help window shows (tests)
    bool open = false;
    std::string topic;
    std::vector<std::string> titles;
    std::string text;
};
HelpState helpState();
void setHelpQuery(const std::string& query);

extern const std::vector<std::pair<const char*, const char*>> kDocumentKinds;  // key, English title

}  // namespace ui
}  // namespace haba
