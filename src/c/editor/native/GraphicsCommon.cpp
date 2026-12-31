// GraphicsCommon.cpp - timeline view and the graphics workspace base class (native toolkit).
#include "Views.h"
#include "I18n.h"
#include <algorithm>
#include <cmath>

namespace haba {
namespace ui {

// ------------------------------------------------------------------ TimelineView
TimelineView::TimelineView(Widget* parent, Session& s, Callbacks cb,
                           std::vector<std::pair<std::string, std::function<void()>>> extraButtons, int extraRowHeight)
    : Widget(parent), s_(s), model_(s), cb_(std::move(cb)), extraRow_(extraRowHeight) {
    const char* glyphs[] = {"|<", "<\xE2\x97\x86", "<", "\xE2\x96\xB6", ">", "\xE2\x97\x86>", ">|"};
    for (int i = 0; i < 7; ++i) {
        auto* b = new Button(this, glyphs[i], Button::Push, i == 3 ? "accent" : "");
        buttons_.push_back(b);
    }
    playBtn_ = buttons_[3];
    auto keys = [this] { return cb_.keyFrames ? cb_.keyFrames() : std::vector<float>(); };
    buttons_[0]->onClick = [this] { setFrame(model_.start()); };
    buttons_[1]->onClick = [this, keys] { int k = model_.prevKey(keys()); if (k != -1) setFrame(k); };
    buttons_[2]->onClick = [this] { setFrame(model_.frame() - 1); };
    buttons_[3]->onClick = [this] { togglePlay(); };
    buttons_[4]->onClick = [this] { setFrame(model_.frame() + 1); };
    buttons_[5]->onClick = [this, keys] { int k = model_.nextKey(keys()); if (k != -1) setFrame(k); };
    buttons_[6]->onClick = [this] { setFrame(model_.end()); };
    loop_ = new Button(this, T("Loop"), Button::Check);
    loop_->setChecked(true);
    loop_->onClick = [this] { model_.loop = loop_->checked(); };
    labels_.push_back(new Label(this, T("Frame")));
    frameEdit_ = enterEdit(this, [this] { if (auto v = parseFloat(frameEdit_->text())) setFrame(static_cast<int>(*v)); });
    keyBtn_ = new Button(this, T("\xE2\x97\x86 Key"), Button::Push, "key");
    keyBtn_->onClick = [this] { if (cb_.onKey) cb_.onKey(static_cast<float>(model_.frame())); redraw(); };
    delKeyBtn_ = new Button(this, T("\xE2\x9C\x95 Key"));
    delKeyBtn_->onClick = [this] { if (cb_.onDeleteKey) cb_.onDeleteKey(static_cast<float>(model_.frame())); redraw(); };
    std::vector<std::string> interps;
    for (auto n : TimelineModel::interpolationNames()) interps.push_back(T(n));
    interp_ = new ComboBox(this, interps);
    interp_->setCurrent(HG_INTERP_EASE);
    for (auto& e : extraButtons) {
        auto* b = new Button(this, e.first);
        b->onClick = e.second;
        extra_.push_back(b);
    }
    labels_.push_back(new Label(this, T("Start")));
    startEdit_ = enterEdit(this, [this] { applyRange(); });
    labels_.push_back(new Label(this, T("End")));
    endEdit_ = enterEdit(this, [this] { applyRange(); });
    labels_.push_back(new Label(this, T("FPS")));
    fpsEdit_ = enterEdit(this, [this] { applyRange(); });
    strip_ = new Canvas(this);
    strip_->cursorShape = Cursor::SizeWE;
    strip_->onPaint = [this](Painter& p) { paintStrip(p, strip_->width(), strip_->height()); };
    auto scrub = [this](const MouseEvent& e) {
        int f = model_.frameForX(static_cast<float>(e.x), strip_->width());
        if (f != model_.frame()) setFrame(f);
        return true;
    };
    strip_->onMouseDown = scrub;
    strip_->onMouseMove = [scrub](const MouseEvent& e) { return e.buttonDown ? scrub(e) : false; };
    startEdit_->setText(std::to_string(model_.start()));
    endEdit_->setText(std::to_string(model_.end()));
    fpsEdit_->setText(fmtFloat(model_.fps(), 2));
    frameEdit_->setText(std::to_string(model_.frame()));
}

TimelineView::~TimelineView() {
    if (timer_) Application::instance().removeTimer(timer_);
}

int TimelineView::interpolation() const {
    int i = interp_->current();
    return i < 0 ? HG_INTERP_EASE : i;
}

void TimelineView::layout() {
    int w = width();
    int bx = 6, by = 6, bh = 26;
    for (int i = 0; i < 7; ++i) { move(buttons_[i], bx, by, i == 3 ? 44 : 34, bh); bx += (i == 3 ? 46 : 36); }
    int lw = loop_->preferredWidth();
    move(loop_, bx + 6, by + 3, lw, 20); bx += lw + 12;
    int fw = labels_[0]->preferredWidth();
    move(labels_[0], bx, by + 4, fw, 18); bx += fw + 4;
    move(frameEdit_, bx, by + 1, 56, 24); bx += 64;
    int kw = std::max(76, keyBtn_->preferredWidth());
    move(keyBtn_, bx, by, kw, bh); bx += kw + 4;
    int dw = std::max(76, delKeyBtn_->preferredWidth());
    move(delKeyBtn_, bx, by, dw, bh); bx += dw + 4;
    move(interp_, bx, by + 1, 110, 24); bx += 116;
    for (auto e : extra_) { int ew = std::max(96, e->preferredWidth()); move(e, bx, by, ew, bh); bx += ew + 4; }
    int rx = w - 6;
    rx -= 52; move(fpsEdit_, rx, by + 1, 52, 24);
    int l3 = labels_[3]->preferredWidth(); rx -= l3 + 2; move(labels_[3], rx, by + 4, l3, 18);
    rx -= 58; move(endEdit_, rx, by + 1, 54, 24);
    int l2 = labels_[2]->preferredWidth(); rx -= l2 + 4; move(labels_[2], rx, by + 4, l2, 18);
    rx -= 58; move(startEdit_, rx, by + 1, 54, 24);
    int l1 = labels_[1]->preferredWidth(); rx -= l1 + 4; move(labels_[1], rx, by + 4, l1, 18);
    move(strip_, 6, 38, w - 12, 34);
    if (layoutExtraRow) layoutExtraRow(6, 76, w - 12);
    redraw();
}

void TimelineView::redraw() {
    strip_->update();
    if (!frameEdit_->hasFocus()) frameEdit_->setText(std::to_string(model_.frame()));
    playBtn_->setText(model_.playing() ? "\xE2\x9D\x9A\xE2\x9D\x9A" : "\xE2\x96\xB6");
}

void TimelineView::setFrame(int f, bool notify) {
    model_.setFrame(f);
    frameEdit_->setText(std::to_string(model_.frame()));
    redraw();
    if (notify && cb_.onFrame) cb_.onFrame(model_.frame());
}

void TimelineView::stop() {
    model_.stop();
    if (timer_) { Application::instance().removeTimer(timer_); timer_ = 0; }
    redraw();
}

void TimelineView::togglePlay() {
    Application& app = Application::instance();
    model_.togglePlay(app.now());
    if (timer_) { app.removeTimer(timer_); timer_ = 0; }
    if (model_.playing()) {
        timer_ = app.addTimer(std::max(1, static_cast<int>(model_.intervalMs())), true, [this] {
            Application& a = Application::instance();
            if (model_.tick(a.now()) && cb_.onFrame) cb_.onFrame(model_.frame());
            if (!model_.playing() && timer_) { a.removeTimer(timer_); timer_ = 0; }
            redraw();
        });
    }
    if (cb_.onFrame) cb_.onFrame(model_.frame());  // onion skins hide/show with playback
    redraw();
}

void TimelineView::applyRange() {
    auto st = parseFloat(startEdit_->text()), en = parseFloat(endEdit_->text()), fp = parseFloat(fpsEdit_->text());
    int s = st ? static_cast<int>(*st) : model_.start();
    int e = en ? static_cast<int>(*en) : model_.end();
    float f = fp ? std::max(1.0f, std::min(240.0f, *fp)) : model_.fps();
    if (e < s) e = s;
    if (model_.setRange(f, s, e) && cb_.onRangeChanged) cb_.onRangeChanged();
    startEdit_->setText(std::to_string(model_.start()));
    endEdit_->setText(std::to_string(model_.end()));
    fpsEdit_->setText(fmtFloat(model_.fps(), 2));
    redraw();
}

void TimelineView::paintStrip(Painter& p, int w, int h) {
    p.fill(Rect(0, 0, w, h), themeColor("canvas_bg"));
    int step = model_.tickStep(w);
    Color tick = themeColor("tick"), label = themeColor("tick_label");
    FontSpec small = uiFont(-2);
    int s = model_.start(), e = model_.end();
    for (int f = s - (((s % step) + step) % step); f <= e; f += step) {
        if (f < s) continue;
        int x = static_cast<int>(model_.xForFrame(static_cast<float>(f), w));
        bool major = f % (step * 5) == 0;
        p.fill(Rect(x, 0, 1, major ? 10 : 6), tick);
        if (major) p.text(x + 2, 9, std::to_string(f), label, small);
    }
    Color mk = themeColor("marker"), outline = themeColor("marker_outline");
    for (float kf : cb_.keyFrames ? cb_.keyFrames() : std::vector<float>()) {
        int x = static_cast<int>(model_.xForFrame(kf, w));
        std::vector<std::pair<int, int>> pts = {{x, 18}, {x + 5, 24}, {x, 30}, {x - 5, 24}};
        p.fillPolygon(pts, mk);
        pts.push_back(pts.front());
        p.polyline(pts, outline);
    }
    int x = static_cast<int>(model_.xForFrame(static_cast<float>(model_.frame()), w));
    p.fill(Rect(x - 1, 0, 2, h), themeColor("playhead"));
}

// ------------------------------------------------------------------ GraphicsView
GraphicsView::GraphicsView(Widget* parent, std::unique_ptr<Session> session, Host& host)
    : Widget(parent), session_(std::move(session)), host_(host) {
    status_ = new Label(this, "", "status");
}

GraphicsView::~GraphicsView() {
    if (timeline_) timeline_->stop();
}

ScrollArea* GraphicsView::makeSidePanel(std::function<int(int, int)> layoutFn) {
    side_ = new ScrollArea(this);
    side_->layoutFn = std::move(layoutFn);
    return side_;
}

void GraphicsView::blitViewport(Painter& p, int w, int h, const std::function<void(std::vector<uint8_t>&)>& render) {
    if (w <= 0 || h <= 0) return;
    if (renderPending_ || w != renderedW_ || h != renderedH_ || pixels_.size() != static_cast<size_t>(w) * h * 4) {
        render(pixels_);
        renderedW_ = w;
        renderedH_ = h;
        renderPending_ = false;
    }
    if (pixels_.size() >= static_cast<size_t>(w) * h * 4) p.image(pixels_.data(), w, h, Rect(0, 0, w, h));
}

void GraphicsView::requestRender() {
    renderPending_ = true;
    if (view_) view_->update();
}

void GraphicsView::onThemeChanged() {
    if (timeline_) timeline_->redraw();
    requestRender();
}

void GraphicsView::setStatus(const std::string& s) { status_->setText(s); }

void GraphicsView::apply(const Feedback& fb) {
    if (!fb.status.empty()) setStatus(fb.status);
    if (fb.dirty) session_->dirty = true;
    if (fb.dirty || fb.panels) host_.documentStateChanged();
    if (fb.panels) refreshPanels();
    if (fb.render) requestRender();
    else if (fb.overlay && view_) view_->update();  // repaint the overlay over the cached frame
}

bool GraphicsView::saveAs() {
    auto path = saveFile(host_.mainWindow(), {{N_("Haba Graphics"), "*.habab"}, {N_("All Files"), "*"}}, "habab",
                         format(tr("Save {kind} Document"), {{"kind", tr(session_->is3D() ? "3D" : "2D")}}));
    if (!path) return false;
    std::string err;
    if (!session_->save(*path, err)) {
        message(host_.mainWindow(), "Save Failed", err, Buttons::Ok, Icon::Error);
        return false;
    }
    host_.log(format(tr("Saved {name}"), {{"name", *path}}));
    setStatus(format(tr("Saved {name}"), {{"name", session_->displayName()}}));
    host_.documentStateChanged();
    return true;
}

bool GraphicsView::save() {
    if (session_->path.empty()) return saveAs();
    std::string err;
    if (!session_->save(session_->path, err)) {
        message(host_.mainWindow(), "Save Failed", err, Buttons::Ok, Icon::Error);
        return false;
    }
    host_.log(format(tr("Saved {name}"), {{"name", session_->path}}));
    setStatus(format(tr("Saved {name}"), {{"name", session_->displayName()}}));
    host_.documentStateChanged();
    return true;
}

bool GraphicsView::confirmClose() {
    if (!session_->dirty) return true;
    std::string name = session_->displayName();
    if (!name.empty() && name[0] == '*') name.erase(0, 1);
    Answer a = message(host_.mainWindow(), "Unsaved Changes", format(tr("Save changes to {name}?"), {{"name", name}}),
                       Buttons::YesNoCancel, Icon::Question);
    if (a == Answer::Cancel) return false;
    if (a == Answer::Yes) return save();
    return true;
}

void GraphicsView::undo() {
    if (session_->undo()) {
        Feedback fb;
        fb.render = fb.panels = fb.dirty = true;
        fb.status = tr("Undo");
        apply(fb);
    } else {
        setStatus(tr("Nothing to undo"));
    }
}

void GraphicsView::redo() {
    if (session_->redo()) {
        Feedback fb;
        fb.render = fb.panels = fb.dirty = true;
        fb.status = tr("Redo");
        apply(fb);
    } else {
        setStatus(tr("Nothing to redo"));
    }
}

void GraphicsView::importObj() {
    message(host_.mainWindow(), "Import OBJ", T("OBJ import is available in 3D documents."));
}
void GraphicsView::exportObj() {
    message(host_.mainWindow(), "Export OBJ", T("OBJ export is available in 3D documents."));
}
void GraphicsView::renderImage() { showRenderImageDialog(host_.mainWindow(), *session_); }
void GraphicsView::renderAnimation() { showRenderAnimationDialog(host_.mainWindow(), *session_, host_); }

}  // namespace ui
}  // namespace haba
