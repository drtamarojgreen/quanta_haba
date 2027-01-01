// Views.h - Win32 workspaces of the Haba C++ editor (presentation, 3D, 2D) and dialogs.
#pragma once
#include "WinUi.h"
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
    virtual HWND mainWindow() = 0;
    virtual void log(const std::string& message) = 0;
    virtual void documentStateChanged() = 0;  // title / dirty indicator
};

// Right-click (item) menus, drawn with the themed owner-drawn menu style.
struct ContextItem {
    const char* english = nullptr;  // wrap literals in N_() so they reach the translation catalogs
    std::wstring accel;
    std::function<void()> action;
    bool enabled = true;
    bool separator = false;
    bool checked = false;
    bool radio = false;
    static ContextItem sep() { ContextItem c; c.separator = true; return c; }
};
// Shows the menu at a screen position and runs the chosen action (after the menu has closed).
void runContextMenu(HWND owner, POINT screen, const std::vector<ContextItem>& items);
// Viewport overlays shared by the 3D and 2D editors.
void drawLocationReadout(HDC dc, int viewWidth, const std::string& text);  // top-right corner
void drawSelectionBox(HDC dc, const int r[4]);
// Row of a list box under a screen point (-1 if none).
int listRowAt(HWND list, POINT screen);

// Vertically scrolling panel: `layout(yOffset, width)` positions children and returns the content height.
class ScrollPanel {
public:
    ScrollPanel(HWND parent, std::function<int(int, int)> layout);
    HWND hwnd() const { return hwnd_; }
    void place(int x, int y, int w, int h);
    void relayout();
private:
    static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
    HWND hwnd_;
    std::function<int(int, int)> layout_;
    int scroll_ = 0, content_ = 0;
};

// ------------------------------------------------------------------ timeline
class TimelineView {
public:
    struct Callbacks {
        std::function<void(int)> onFrame;
        std::function<void(float)> onKey;
        std::function<void(float)> onDeleteKey;
        std::function<std::vector<float>()> keyFrames;
        std::function<void()> onRangeChanged;
    };
    TimelineView(HWND parent, Session& s, Callbacks cb,
                 std::vector<std::pair<std::wstring, std::function<void()>>> extraButtons, int extraRowHeight = 0);
    HWND hwnd() const { return hwnd_; }
    int height() const { return 78 + extraRow_; }
    void place(int x, int y, int w);
    void redraw();
    void setFrame(int f, bool notify = true);
    int frame() const { return model_.frame(); }
    bool playing() const { return model_.playing(); }
    void stop();
    int interpolation() const;
    std::function<void(int x, int y, int w)> layoutExtraRow;  // optional second row (2D onion skin)

private:
    static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK StripProc(HWND, UINT, WPARAM, LPARAM);
    void command(int id, int code);
    void applyRange();
    void paintStrip(HDC dc, const RECT& rc);
    Session& s_;
    TimelineModel model_;
    Callbacks cb_;
    HWND hwnd_, strip_;
    std::vector<HWND> buttons_;
    HWND loop_, frameEdit_, interp_, startEdit_, endEdit_, fpsEdit_, playBtn_, keyBtn_, delKeyBtn_;
    std::vector<HWND> extra_;
    std::vector<std::function<void()>> extraFns_;
    std::vector<HWND> labels_;
    int extraRow_;
};

// ------------------------------------------------------------------ graphics base
class GraphicsView {
public:
    GraphicsView(HWND parent, std::unique_ptr<Session> session, Host& host, const wchar_t* cls);
    virtual ~GraphicsView();
    HWND hwnd() const { return hwnd_; }
    Session& session() { return *session_; }
    std::unique_ptr<Session> releaseSession() { return std::move(session_); }

    virtual void layout(int w, int h) = 0;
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
    void attach();  // call at the end of derived constructors
    void apply(const Feedback& fb);
    virtual void onFrameChanged() {}
    virtual HWND viewport() const = 0;
    static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
    virtual bool handle(UINT msg, WPARAM wp, LPARAM lp, LRESULT& result) = 0;

    std::unique_ptr<Session> session_;
    Host& host_;
    HWND hwnd_ = nullptr;
    HWND status_ = nullptr;
    std::unique_ptr<TimelineView> timeline_;
    std::unique_ptr<ScrollPanel> side_;
    std::vector<uint8_t> pixels_;
    // The viewport re-renders the scene only when asked (or resized); overlay-only changes
    // (brush ring, selection box, location readout) repaint over the cached frame.
    bool renderPending_ = true;
    int renderedW_ = 0, renderedH_ = 0;
    bool needsRender(int w, int h) const { return renderPending_ || w != renderedW_ || h != renderedH_; }
    void rendered(int w, int h) { renderPending_ = false; renderedW_ = w; renderedH_ = h; }
};

class Editor3DView : public GraphicsView {
public:
    Editor3DView(HWND parent, std::unique_ptr<Session> s, Host& host);
    void layout(int w, int h) override;
    void refreshPanels() override;
    int selectedId() const override { return ctl_->selected; }
    void setSelectedId(int id) override { ctl_->selected = id; }
    void importObj() override;
    void exportObj() override;
    Viewport3D& controller() { return *ctl_; }

private:
    bool handle(UINT msg, WPARAM wp, LPARAM lp, LRESULT& result) override;
    HWND viewport() const override { return view_; }
    void onFrameChanged() override;
    void command(int id, int code, HWND from);
    void applyTransformFromFields();
    void setMode(Viewport3D::Mode m);
    void syncToolbar();
    void showContextMenu(POINT screen);
    static LRESULT CALLBACK ViewProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT viewMessage(UINT msg, WPARAM wp, LPARAM lp);
    int layoutSide(int y0, int w);

    std::unique_ptr<Viewport3D> ctl_;
    HWND view_ = nullptr;
    std::vector<HWND> toolbar_;
    HWND modeObj_, modeSculpt_, shadingCombo_, wire_, grid_, render_;
    HWND outlinerBox_, outliner_, showHide_, rename_, stats_;
    HWND xfBox_, xfHint_, xfLabels_[3], xf_[9];
    HWND matBox_, colorLabel_, color_, matLabels_[3], mat_[3], matValues_[3];
    HWND brushBox_, brushes_[7], radiusLabel_, radius_, radiusValue_, strengthLabel_, strength_, strengthValue_, invert_, symmetry_;
    HWND hint_;
    std::vector<int> outlinerIds_;
};

class Editor2DView : public GraphicsView {
public:
    Editor2DView(HWND parent, std::unique_ptr<Session> s, Host& host);
    void layout(int w, int h) override;
    void refreshPanels() override;
    int selectedId() const override { return ctl_->selected; }
    void setSelectedId(int id) override { ctl_->selected = id; }
    Canvas2DEditor& controller() { return *ctl_; }

private:
    bool handle(UINT msg, WPARAM wp, LPARAM lp, LRESULT& result) override;
    HWND viewport() const override { return view_; }
    void onFrameChanged() override;
    void command(int id, int code, HWND from);
    void syncToolbar();
    void readToolbarStyle();
    void showContextMenu(POINT screen);
    void showLayerMenu(POINT screen);
    static LRESULT CALLBACK ViewProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT viewMessage(UINT msg, WPARAM wp, LPARAM lp);
    int layoutSide(int y0, int w);

    std::unique_ptr<Canvas2DEditor> ctl_;
    HWND view_ = nullptr;
    bool fitted_ = false;
    std::vector<HWND> toolbar_;
    HWND tools_[6], fillLabel_, fill_, noFill_, strokeLabel_, stroke_, noStroke_, width_, opacityLabel_, opacity_;
    HWND zoom100_, fit_, render_;
    HWND layersBox_, layers_, layerBtns_[4];
    HWND shapeBox_, shapeLabel_, xfLabels_[5], xf_[5], shapeBtns_[4];
    HWND canvasBox_, canvasW_, canvasX_, canvasH_, canvasApply_, bg_;
    HWND hint_;
    HWND onion_ = nullptr, onionBefore_ = nullptr, onionAfter_ = nullptr, onionBeforeLabel_ = nullptr, onionAfterLabel_ = nullptr;
    std::vector<int> layerIds_;  // top first
};

// ------------------------------------------------------------------ presentation workspace
class PresentationView {
public:
    PresentationView(HWND parent, Host& host);
    ~PresentationView();
    HWND hwnd() const { return hwnd_; }
    void layout(int w, int h);
    std::string rawText() const;
    void setRawText(const std::string& t);
    std::string scriptText() const;
    void log(const std::string& m);
    std::string consoleText() const;
    void setConsoleText(const std::string& t);
    void updatePreview();
    void undo();
    void redo();
    bool find(const std::wstring& needle);
    // Macro recording on the raw text editor.
    bool recording = false;
    std::vector<wchar_t> macro;
    std::function<void()> onModelDemo;

private:
    static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK RawProc(HWND, UINT, WPARAM, LPARAM);
    void showPage(int i);
    void updateAnalysis();
    Host& host_;
    HWND hwnd_, rawLabel_, raw_, tabs_, preview_, symbols_, todos_, console_, tasks_, scriptLabel_, script_;
    HWND updateBtn_, demoBtn_;
    WNDPROC rawOld_ = nullptr;
    bool suppress_ = false;
};

// ------------------------------------------------------------------ dialogs
std::optional<std::string> askNewDocumentKind(HWND owner, const std::string& initial);  // "presentation", "2d", ...
// Asks where to install TissDB from (the repository or a folder) and does it. False: not installed.
bool showInstallTissDbDialog(HWND owner, const TissDbOptions& options);
void showSettingsDialog(HWND owner, const std::string& theme, const std::string& language,
                        std::function<void(const std::string&, const std::string&)> apply);
void showRenderImageDialog(HWND owner, Session& s);
void showRenderAnimationDialog(HWND owner, Session& s, Host& host);
void showImageViewer(HWND owner, std::vector<uint8_t> rgba, int w, int h, const std::wstring& title);
void showTextWindow(HWND owner, const std::wstring& title, const std::wstring& body);
// Help ▸ Help Contents…: a modeless window with the help topics of the current language, opened at
// `topicId` ("" keeps the current topic; see Help.h). Opening it again reuses the window.
void showHelp(HWND owner, const std::string& topicId = "");
HWND helpWindow();  // the open help window (for IsDialogMessage), or nullptr

extern const std::vector<std::pair<const char*, const char*>> kDocumentKinds;  // key, English title

}  // namespace ui
}  // namespace haba
