// Session.h - a .habab document being edited (shared by the 2D/3D controllers and timeline).
#pragma once
#include "habagfx_c.h"
#include <string>

namespace haba {

struct Feedback {
    bool render = false;   // viewport needs a redraw (the scene changed)
    bool overlay = false;  // only overlays changed (brush ring): repaint over the last rendered frame
    bool panels = false;   // side panels / outliner need a refresh
    bool dirty = false;    // document changed
    bool contextMenu = false;  // right click without dragging: show the item menu at (menuX, menuY)
    int menuX = 0, menuY = 0;  // viewport pixels
    std::string status;    // translated status-bar message (may be empty)
    Feedback& merge(const Feedback& o) {
        render |= o.render; overlay |= o.overlay; panels |= o.panels; dirty |= o.dirty;
        if (o.contextMenu) { contextMenu = true; menuX = o.menuX; menuY = o.menuY; }
        if (!o.status.empty()) status = o.status;
        return *this;
    }
};

struct Mods {
    bool shift = false, ctrl = false, alt = false;
};

enum class MouseButton { Left, Middle, Right };

class Session {
public:
    // Takes ownership of `doc`.
    explicit Session(HgDoc* doc, std::string path = std::string());
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    static Session* createNew(int docType);  // with a starter object for 3D documents
    static Session* open(const std::string& path, std::string& error);

    HgDoc* doc() const { return doc_; }
    int type() const { return hg_doc_type(doc_); }
    bool is3D() const;
    bool animated() const;
    std::string typeName() const;  // English: "2D", "3D", "2D Animation", "3D Animation"

    std::string path;
    bool dirty = false;
    float frame = 0.0f;

    bool save(const std::string& filePath, std::string& error);
    void pushUndo();  // call before a change; marks dirty
    bool undo();
    bool redo();
    std::string displayName() const;  // "*name.habab" when dirty

private:
    HgDoc* doc_;
};

std::string lastEngineError();

}  // namespace haba
