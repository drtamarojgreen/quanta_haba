// Canvas2DEditor.h - 2D drawing/animation interaction logic (toolkit independent).
// Port of src/p/graphics_editor_2d.py.
#pragma once
#include "Session.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace haba {

class Canvas2DEditor {
public:
    enum class Tool { Select, Rectangle, Ellipse, Line, Pen, Polygon };
    static const std::vector<const char*>& toolNames();  // English
    static std::string toolHint(Tool t);                 // translated

    struct Color { float r, g, b, a; };
    struct Preview {  // transient tool preview, screen coordinates
        enum Kind { None, Rect, Ellipse, Line, Polyline, PolygonInProgress } kind = None;
        std::vector<std::pair<float, float>> points;
        float rubberX = 0, rubberY = 0;  // polygon rubber band end
        bool rubber = false;
    };
    struct Layer { int id; std::string name; bool visible, locked; };

    explicit Canvas2DEditor(Session& session);

    // ---- state
    Tool tool = Tool::Rectangle;
    Color fill{0.30f, 0.69f, 0.31f, 1.0f};
    Color stroke{0.21f, 0.45f, 0.22f, 1.0f};
    bool noFill = false, noStroke = false;
    float strokeWidth = 3.0f;
    float opacity = 1.0f;
    bool onion = true;
    int onionBefore = 1, onionAfter = 1;
    bool playing = false;  // onion skins are hidden during playback
    int keyInterp = HG_INTERP_EASE;
    int selected = 0;  // the active shape (0 = none); see selection() for multi-selection
    int activeLayer = 0;
    float zoom = 0.5f, panX = 20, panY = 20;

    void resize(int w, int h);
    int width() const { return w_; }
    int height() const { return h_; }
    void fit();
    Feedback setZoom(float z, float cx, float cy);
    void render(std::vector<uint8_t>& rgba);
    const Preview& preview() const { return preview_; }
    bool selectionBox(float out[4]) const;  // screen rectangle around the whole selection
    std::pair<float, float> toCanvas(float sx, float sy) const { return {(sx - panX) / zoom, (sy - panY) / zoom}; }
    std::pair<float, float> toScreen(float x, float y) const { return {x * zoom + panX, y * zoom + panY}; }

    // ---- layers
    std::vector<Layer> layers() const;  // bottom to top
    Feedback addLayer();
    Feedback deleteLayer();             // caller confirms first
    Feedback toggleLayerVisible();
    Feedback toggleLayerLock();
    Feedback renameLayer(const std::string& name);
    std::string layerName(int id) const;

    // ---- selection. Select tool: Shift/Ctrl+click adds or removes shapes, dragging on empty
    // canvas selects every shape the box touches (Ctrl: add), Ctrl+A selects everything.
    // Delete, duplicate, move, nudge, raise/lower, style, transform and keys apply to all of them.
    std::vector<int> selection() const;  // active shape first; empty when nothing is selected
    bool isSelected(int id) const;
    Feedback select(int id);
    Feedback toggleSelect(int id);
    Feedback setSelection(const std::vector<int>& ids, int active = 0);
    Feedback selectAll();
    bool boxRect(int r[4]) const;        // rubber band being dragged (screen x0, y0, x1, y1)
    int contextShape() const { return contextShape_; }  // shape under the last right click (0 = canvas)
    std::string locationText() const;    // canvas position under the cursor, "X 120  Y 340" ("" outside)
    Feedback mouseLeave();

    std::string selectionLabel() const;  // translated
    std::array<float, 5> displayedTransform() const;
    Feedback applyTransform(const std::array<float, 5>& values);
    void syncStyleFromSelection();       // toolbar reflects the selected shape
    Feedback applyStyleToSelection();    // toolbar style -> selected shape
    Feedback deleteSelected();
    Feedback duplicate();
    Feedback reorder(int delta);
    Feedback nudge(int dx, int dy, float amount);
    Feedback keySelected(float frame);
    Feedback deleteKey(float frame);
    std::vector<float> keyFrames() const;

    // ---- canvas
    std::array<float, 6> canvasInfo() const;  // w h bg rgba
    Feedback setCanvasSize(int w, int h);
    Feedback setBackground(float r, float g, float b);

    // ---- input
    Feedback setTool(Tool t);
    Feedback mouseDown(MouseButton b, int x, int y, Mods m);
    Feedback mouseMove(int x, int y, bool buttonDown);
    Feedback mouseUp(int x, int y);
    Feedback doubleClick();
    Feedback wheel(int x, int y, int steps);
    Feedback finishPolygon();
    Feedback cancelPolygon();

private:
    bool layerWritable(Feedback& fb) const;
    void setTransformInternal(int id, const std::array<float, 5>& nv, const std::array<float, 5>& cur);
    std::array<float, 10> currentStyle() const;

    Session& s_;
    int w_ = 16, h_ = 16;
    Preview preview_;
    std::vector<std::pair<float, float>> polygon_;  // canvas coordinates
    enum class Drag { None, Pan, Move, Draw, Box } drag_ = Drag::None;
    std::vector<int> shapeIds() const;
    std::vector<int> selection_;  // selection order; `selected` is the active member
    bool rightPending_ = false;   // right button down, not dragged yet -> context menu on release
    int pressX_ = 0, pressY_ = 0, boxX1_ = 0, boxY1_ = 0;
    Mods pressMods_;
    int contextShape_ = 0;
    bool hover_ = false;
    int hx_ = 0, hy_ = 0;
    Tool dragTool_ = Tool::Select;
    float lastSX_ = 0, lastSY_ = 0;      // screen (pan)
    float x0_ = 0, y0_ = 0, x1_ = 0, y1_ = 0, lastX_ = 0, lastY_ = 0;  // canvas
    std::vector<std::pair<float, float>> penPoints_;
    bool moved_ = false;
};

}  // namespace haba
