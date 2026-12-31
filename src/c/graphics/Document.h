// Document.h - a .habab document: 2D canvas or 3D scene, optionally animated.
#pragma once
#include "Animation.h"
#include "Canvas2D.h"
#include "Scene3D.h"
#include <deque>
#include <map>
#include <string>
#include <vector>

namespace hg {

enum class DocType : uint8_t { Image2D = 1, Scene3D = 2, Anim2D = 3, Anim3D = 4 };

inline bool isValidDocType(int t) { return t >= 1 && t <= 4; }
inline bool is3D(DocType t) { return t == DocType::Scene3D || t == DocType::Anim3D; }
inline bool isAnimated(DocType t) { return t == DocType::Anim2D || t == DocType::Anim3D; }

class Document {
public:
    DocType type = DocType::Scene3D;
    std::map<std::string, std::string> meta;
    Scene3D scene;
    Canvas2D canvas;
    Timeline timeline;

    explicit Document(DocType t = DocType::Scene3D);

    // Evaluated copies for a frame (meshes are shared, not copied).
    Scene3D evaluateScene(float frame) const;
    Canvas2D evaluateCanvas(float frame) const;
    // Reads a property's authored (rest) value.
    bool getProperty(TargetKind kind, uint32_t id, Prop p, float& out) const;
    bool setProperty(TargetKind kind, uint32_t id, Prop p, float value);
    // Keys the standard transform channels of a target at a frame.
    int keyTransform(TargetKind kind, uint32_t id, float frame, Interp interp);

    // Undo/redo via serialized snapshots.
    void pushUndo();
    bool undo();
    bool redo();
    size_t undoDepth() const { return undo_.size(); }
    static constexpr size_t kMaxUndo = 40;

private:
    void restoreKeepingView(Document&& restored);
    std::deque<std::vector<uint8_t>> undo_;
    std::deque<std::vector<uint8_t>> redo_;
};

// Applies one property value to a node / camera / shape.
void applyProperty(Node& n, Prop p, float v);
void applyProperty(Camera& c, Prop p, float v);
void applyProperty(Shape& s, Prop p, float v);
bool readProperty(const Node& n, Prop p, float& v);
bool readProperty(const Camera& c, Prop p, float& v);
bool readProperty(const Shape& s, Prop p, float& v);

} // namespace hg
