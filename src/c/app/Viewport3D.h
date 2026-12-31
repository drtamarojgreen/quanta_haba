// Viewport3D.h - 3D modeling/sculpting interaction logic (toolkit independent).
// Port of src/p/graphics_editor_3d.py; the Win32 view forwards input and draws the result.
#pragma once
#include "Session.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace haba {

class Viewport3D {
public:
    enum class Mode { Object, Sculpt };
    static const std::vector<const char*>& shadingNames();   // English
    static const std::vector<const char*>& primitiveNames();
    static const std::vector<const char*>& brushNames();

    explicit Viewport3D(Session& session);

    // ---- view state
    Mode mode = Mode::Object;
    int shading = HG_SHADE_SOLID;
    bool wireframe = false;
    bool grid = true;
    int brush = HG_BRUSH_DRAW;
    int brushRadiusPx = 50;
    float brushStrength = 0.5f;
    bool brushInvert = false;
    bool symmetry = true;
    int keyInterp = HG_INTERP_EASE;
    int selected = 0;  // the active object (0 = none); see selection() for multi-selection

    void resize(int w, int h);
    int width() const { return w_; }
    int height() const { return h_; }
    double render(std::vector<uint8_t>& rgba);  // returns milliseconds
    double lastRenderMs() const { return lastMs_; }
    std::string hudText() const;                // translated

    // Brush ring overlay (screen pixels)
    bool brushRingVisible() const { return mode == Mode::Sculpt && hover_; }
    int hoverX() const { return hx_; }
    int hoverY() const { return hy_; }

    // ---- selection. Shift/Ctrl+click adds or removes objects, dragging on empty space selects
    // the objects whose origin lies in the box (Shift/Ctrl: add), Ctrl+A selects everything.
    // Actions (delete, duplicate, move, hide, key, material, subdivide, smooth) apply to all of them.
    std::vector<int> selection() const;  // active object first; empty when nothing is selected
    bool isSelected(int id) const;
    Feedback toggleSelect(int id);
    Feedback setSelection(const std::vector<int>& ids, int active = 0);
    Feedback selectAll();
    bool boxRect(int r[4]) const;        // rubber band being dragged (x0, y0, x1, y1)
    int contextNode() const { return contextNode_; }  // object under the last right click (0 = empty space)

    // Location on the ground grid under the cursor, for the viewport's status readout.
    bool hoverGrid(float& gx, float& gz) const;
    std::string locationText() const;    // "X 1.25  Z -0.50" ("" when the cursor is outside)

    // ---- scene queries
    std::vector<int> nodeIds() const;
    std::string nodeName(int id) const;
    bool nodeVisible(int id) const;
    std::array<float, 9> displayedTransform() const;  // selection (animated pose when animated)
    std::array<float, 7> material() const;            // rgba roughness metallic emission
    std::pair<int, int> meshStats() const;            // selection vertices/triangles
    std::vector<float> keyFrames() const;             // selection, or all keys when nothing is selected

    // ---- actions
    Feedback select(int id);
    Feedback addPrimitive(int primitive);
    Feedback duplicate();
    Feedback deleteSelected();
    int subdivideResultTriangles() const;  // for the confirmation prompt
    Feedback subdivide();
    Feedback smooth();
    Feedback frameSelected();
    Feedback frameAll();
    Feedback toggleVisible();
    Feedback rename(const std::string& name);
    Feedback applyTransform(const std::array<float, 9>& values);
    Feedback setMaterialColor(float r, float g, float b);
    Feedback setMaterialParams(float roughness, float metallic, float emission);
    Feedback keySelected(float frame);
    Feedback keyCamera(float frame);
    Feedback deleteKey(float frame);
    Feedback importObj(const std::string& path);
    Feedback exportObj(const std::string& path);
    Feedback setMode(Mode m);

    // ---- input
    Feedback mouseDown(MouseButton b, int x, int y, Mods m);
    Feedback mouseMove(int x, int y, Mods m, bool anyButtonDown);
    Feedback mouseUp(int x, int y);
    Feedback wheel(int steps);  // >0 zooms in
    Feedback mouseLeave();
    Feedback resizeBrush(float factor);

private:
    struct V3 { float x, y, z; };
    enum class Drag { None, Nav, Move, Sculpt, Box };
    bool cameraRay(float x, float y, V3& origin, V3& dir) const;
    std::array<float, 9> nodeTransform(int id) const;  // evaluated pose when animated
    bool requireSelection(Feedback& fb);
    void setTransformInternal(int id, const std::array<float, 9>& values, const std::array<float, 9>& current);
    bool viewPlanePoint(int x, int y, const V3& anchor, V3& out) const;
    float worldRadius(const V3& p) const;
    Feedback dab(const V3& pos, const V3& normal);

    Session& s_;
    int w_ = 16, h_ = 16;
    double lastMs_ = 0;
    bool hover_ = false;
    int hx_ = 0, hy_ = 0;
    // drag state
    Drag drag_ = Drag::None;
    int dragNode_ = 0;
    int lastX_ = 0, lastY_ = 0;
    V3 anchor_{0, 0, 0}, last_{0, 0, 0}, normal_{0, 1, 0};
    bool moved_ = false;
    bool strokeInvert_ = false;
    int dabs_ = 0;
    std::vector<int> selection_;  // selection order; `selected` is the active member
    bool rightPending_ = false;   // right button down, not dragged yet -> context menu on release
    int pressX_ = 0, pressY_ = 0;
    Mods pressMods_;
    int boxX1_ = 0, boxY1_ = 0;
    int contextNode_ = 0;
};

}  // namespace haba
