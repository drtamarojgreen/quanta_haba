#include "Session.h"
#include "I18n.h"
#include <filesystem>

namespace haba {

std::string lastEngineError() {
    const char* e = hg_last_error();
    return e ? e : "";
}

Session::Session(HgDoc* doc, std::string p) : path(std::move(p)), doc_(doc) {
    if (animated()) {
        float t[3];
        if (hg_time_get(doc_, t) == 0) frame = t[1];
    }
}

Session::~Session() { hg_doc_free(doc_); }

Session* Session::createNew(int docType) {
    HgDoc* d = hg_doc_new(docType);
    if (!d) return nullptr;
    if (docType == HG_DOC_3D || docType == HG_DOC_ANIM3D) {
        hg3_add_primitive(d, HG_PRIM_ICOSPHERE, 4, "Sphere");  // something to sculpt, like the Python editor
        hg3_camera_frame(d, 0);
    }
    return new Session(d);
}

Session* Session::open(const std::string& filePath, std::string& error) {
    HgDoc* d = hg_doc_load(filePath.c_str());
    if (!d) {
        error = lastEngineError();
        return nullptr;
    }
    return new Session(d, filePath);
}

bool Session::is3D() const { int t = type(); return t == HG_DOC_3D || t == HG_DOC_ANIM3D; }
bool Session::animated() const { int t = type(); return t == HG_DOC_ANIM2D || t == HG_DOC_ANIM3D; }

std::string Session::typeName() const {
    switch (type()) {
        case HG_DOC_2D: return "2D";
        case HG_DOC_3D: return "3D";
        case HG_DOC_ANIM2D: return "2D Animation";
        case HG_DOC_ANIM3D: return "3D Animation";
    }
    return "Graphics";
}

bool Session::save(const std::string& filePath, std::string& error) {
    if (hg_doc_save(doc_, filePath.c_str()) < 0) {
        error = lastEngineError();
        return false;
    }
    path = filePath;
    dirty = false;
    return true;
}

void Session::pushUndo() {
    hg_undo_push(doc_);
    dirty = true;
}

bool Session::undo() {
    if (hg_undo(doc_) == 1) { dirty = true; return true; }
    return false;
}

bool Session::redo() {
    if (hg_redo(doc_) == 1) { dirty = true; return true; }
    return false;
}

std::string Session::displayName() const {
    std::string name = path.empty() ? tr("Untitled.habab") : std::filesystem::u8path(path).filename().u8string();
    return (dirty ? "*" : "") + name;
}

}  // namespace haba
