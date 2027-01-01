// ContextView.cpp - the context editor's workspace: find bar, spelling, jobs, files.
#include "ContextView.h"
#include "HabadFile.h"
#include "Settings.h"
#include <algorithm>
#include <filesystem>

namespace haba {
namespace ui {

namespace fs = std::filesystem;

namespace {
const int kPanelWidth = 300;
const int kBarHeight = 34;
const int kStatusHeight = 24;
const int kSizes[] = {8, 9, 10, 11, 12, 14, 16, 18, 20, 24, 28, 32, 36, 48, 60, 72};  // points
const int kUsualSize = 11;
const uint64_t kRestyleAtOnce = 1u << 17;  // longer selections are a job

std::string fileSize(uint64_t bytes) {
    char b[32];
    if (bytes < 10 * 1024) std::snprintf(b, sizeof b, "%llu B", static_cast<unsigned long long>(bytes));
    else if (bytes < 1024 * 1024) std::snprintf(b, sizeof b, "%.0f KB", static_cast<double>(bytes) / 1024.0);
    else std::snprintf(b, sizeof b, "%.1f MB", static_cast<double>(bytes) / 1048576.0);
    return b;
}

Button* push(Widget* parent, const std::string& text, std::function<void()> fn, Button::Kind kind = Button::Push) {
    auto* b = new Button(parent, text, kind);
    b->onClick = std::move(fn);
    return b;
}

// The find fields: Enter searches on, Esc closes the bar.
class FindEdit : public LineEdit {
public:
    FindEdit(Widget* parent, std::function<void(bool)> enter, std::function<void()> escape)
        : LineEdit(parent), enter_(std::move(enter)), escape_(std::move(escape)) {}
    bool claimsKey(int k, Mods m) const override { return k == KeyEscape || LineEdit::claimsKey(k, m); }
    bool key(int k, Mods m) override {
        if (k == KeyReturn) { enter_(!m.shift); return true; }
        if (k == KeyEscape) { escape_(); return true; }
        return LineEdit::key(k, m);
    }
private:
    std::function<void(bool)> enter_;
    std::function<void()> escape_;
};
}  // namespace

ContextView::ContextView(Widget* parent, Host& host, PageLibrary& library, State state)
    : Widget(parent), host_(host), library_(library), spell_((fs::u8path(configDirectory()) / "dictionary.txt").u8string()) {
    pages_ = new PageEditor(this, spell_);
    pages_->onEdited = [this] {
        message_.clear();
        if (!doc_) return;
        scheduleFlush();
        if (findVisible_) queryChanged();
        host_.documentStateChanged();
        refreshStatus();
        refreshStyle();
    };
    pages_->onMoved = [this] { graph_->update(); refreshStatus(); refreshStyle(); };
    pages_->onStyleKey = [this](char which) { toggleStyle(which); };
    pages_->onError = [this](const std::string& e) { message_ = e; refreshStatus(); };
    graph_ = new GraphPanel(this);
    graph_->onGoTo = [this](size_t page) {
        message_.clear();
        pages_->goToPage(page);
    };
    graph_->onType = [this](const std::string& text) {
        pages_->setFocus();
        if (!text.empty()) pages_->textInput(text);
    };
    status_ = new Label(this, "", "status");
    mode_ = push(this, "", [this] { setOverwriteMode(!overwriteMode()); refreshMode(); pages_->setFocus(); });
    mode_->focusOnClick = false;
    pages_->onMode = [this] { refreshMode(); };

    findBtn_ = push(this, T("Find and Replace"), [this] { if (findVisible_ && replaceVisible_) hideFind(); else showFind(true); });
    font_ = new ComboBox(this, {T("Default font")});
    font_->onOpen = [this] { fillFonts(); };
    font_->onChange = [this](int i) {
        StyleChange c;
        c.font = i > 0 ? font_->items()[static_cast<size_t>(i)] : "";
        restyle(c);
    };
    std::vector<std::string> sizes;
    for (int s : kSizes) sizes.push_back(std::to_string(s));
    size_ = new ComboBox(this, sizes);
    size_->onChange = [this](int i) {
        StyleChange c;
        c.size = kSizes[i] == kUsualSize ? 0 : kSizes[i];
        restyle(c);
    };
    auto styleButton = [&](const char* letter, char which) {
        Button* b = push(this, letter, [this, which] { toggleStyle(which); }, Button::Toggle);
        b->bold = which == 'B';
        b->italic = which == 'I';
        b->underline = which == 'U';
        return b;
    };
    bold_ = styleButton("B", 'B');
    italic_ = styleButton("I", 'I');
    underline_ = styleButton("U", 'U');
    copy_ = push(this, T("Copy"), [this] { pages_->copy(); });
    paste_ = push(this, T("Paste"), [this] { pages_->paste(); });
    for (Button* b : {bold_, italic_, underline_, copy_, paste_}) b->focusOnClick = false;  // typing goes on in the page
    spellLabel_ = new Label(this, T("Spelling"));
    spellLabel_->align = AlignRight;
    dictionary_ = new ComboBox(this);
    dictionary_->onChange = [this](int i) { chooseDictionary(i); };
    dictionary_->useFavorites = true;
    dictionary_->firstFavorite = 1;  // not "Off"
    dictionary_->favorites = state.favorites;
    dictionary_->favoritesTitle = T("Favorites");
    dictionary_->othersTitle = T("All dictionaries");
    dictionary_->onFavorites = [this] { if (onFavorites) onFavorites(dictionary_->favorites); };

    auto enter = [this](bool forward) { findNext(forward); };
    auto escape = [this] { hideFind(); };
    findLabel_ = new Label(this, T("Find"));
    findEdit_ = new FindEdit(this, enter, escape);
    findEdit_->onChange = [this] { queryChanged(); };
    prev_ = push(this, T("Previous"), [this] { findNext(false); });
    next_ = push(this, T("Next"), [this] { findNext(true); });
    case_ = push(this, T("Match case"), [this] { queryChanged(); }, Button::Check);
    word_ = push(this, T("Whole words"), [this] { queryChanged(); }, Button::Check);
    closeFind_ = push(this, "\xC3\x97", escape);
    findStatus_ = new Label(this, "", "secondary");
    replaceLabel_ = new Label(this, T("Replace with"));
    replaceEdit_ = new FindEdit(this, [this](bool) { replaceOne(); }, escape);
    replace_ = push(this, T("Replace"), [this] { replaceOne(); });
    replaceAll_ = push(this, T("Replace All"), [this] { replaceAll(); });
    retry_ = push(this, T("Try Again"), [this] { if (again_) { auto f = again_; f(); } });
    retry_->setVisible(false);

    dictionaries_ = SpellChecker::dictionaries();
    spelling_ = state.spelling;
    std::string name = state.dictionary;
    if (std::find(dictionaries_.begin(), dictionaries_.end(), name) == dictionaries_.end()) name = SpellChecker::dictionaryFor(currentLanguage(), dictionaries_);
    std::vector<std::string> items{T("Off")};
    items.insert(items.end(), dictionaries_.begin(), dictionaries_.end());
    dictionary_->setItems(items);
    auto it = std::find(dictionaries_.begin(), dictionaries_.end(), name);
    int index = spelling_ && it != dictionaries_.end() ? static_cast<int>(it - dictionaries_.begin()) + 1 : 0;
    dictionary_->setCurrent(index);
    if (index > 0 && !spell_.load(name)) { message_ = spell_.problem(); dictionary_->setCurrent(0); }
    else if (spelling_ && index == 0 && currentLanguage() != "ja") message_ = T("No spelling dictionary found for this language.");

    if (state.doc) {
        doc_ = std::move(state.doc);
        pages_->setDocument(doc_.get());
        graph_->setDocument(doc_.get());
        pages_->select(state.caret, state.caret);
    }
    hideFind();
    refreshStatus();
    refreshStyle();
    refreshMode();
}

ContextView::~ContextView() {
    cancel_ = true;
    if (running_) library_.cancel();
    if (thread_.joinable()) thread_.join();
    if (doc_) { pages_->setLocked(false); doc_->flush(); }
    Application& app = Application::instance();
    for (int t : {pollTimer_, flushTimer_, countTimer_}) if (t) app.removeTimer(t);
}

ContextView::State ContextView::release() {
    wait();
    State s;
    if (doc_) doc_->flush();
    s.caret = pages_->caret();
    int i = dictionary_->current();
    s.dictionary = i > 0 ? dictionaries_[static_cast<size_t>(i) - 1] : "";
    s.spelling = i > 0;
    s.favorites = dictionary_->favorites;
    pages_->setDocument(nullptr);
    graph_->setDocument(nullptr);
    s.doc = std::move(doc_);
    return s;
}

// ------------------------------------------------------------------ jobs
void ContextView::run(Job job) {
    if (running_) return;
    if (thread_.joinable()) thread_.join();
    Application& app = Application::instance();
    if (flushTimer_) { app.removeTimer(flushTimer_); flushTimer_ = 0; }
    job_ = std::move(job);
    jobError_.clear();
    message_.clear();
    running_ = true;
    finished_ = cancel_ = false;
    progress_ = 0;
    pages_->setLocked(true);
    for (Button* b : {prev_, next_, replace_, replaceAll_}) b->setEnabled(false);
    refreshStyle();
    auto work = job_.work;
    thread_ = std::thread([this, work] {
        try {
            work([this](double p) { progress_ = p; return !cancel_; });
        } catch (const std::exception& e) {
            jobError_ = e.what()[0] ? e.what() : "error";
        }
        finished_ = true;
    });
    if (!pollTimer_) pollTimer_ = app.addTimer(15, true, [this] { poll(); });
    refreshStatus();
}

void ContextView::poll() {
    if (!running_) return;
    bool finished = finished_;  // before looking at what the job left behind
    if (!doc_) {
        std::unique_lock<std::mutex> l(logMutex_);
        if (incoming_ && incoming_->pageCount() > 0) {
            doc_ = std::move(incoming_);
            l.unlock();
            pages_->setDocument(doc_.get());
            graph_->setDocument(doc_.get());
            pages_->goToPage(0);
            lastProgress_ = 0;
        }
    }
    if (!finished) {
        // Painting holds the document's lock: show progress, but do not slow the job down for it.
        double now = Application::instance().now();
        if (now - lastProgress_ < 0.1) return;
        lastProgress_ = now;
        refreshStatus();
        return;
    }
    thread_.join();
    running_ = false;
    if (pollTimer_) Application::instance().removeTimer(pollTimer_);
    pollTimer_ = 0;
    for (Button* b : {prev_, next_, replace_, replaceAll_}) b->setEnabled(true);
    auto done = std::move(job_.done);
    if (done) done(jobError_);
    if (!running_) pages_->setLocked(false);  // done() may have started the next job
    refreshStyle();
    if (findVisible_ && !running_) queryChanged();
    host_.documentStateChanged();
    refreshStatus();
    layout();
}

void ContextView::wait() {
    while (running_) {
        poll();
        if (!running_) break;
        if (Window* w = window()) if (w->dirty()) w->paintNow();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

// ------------------------------------------------------------------ documents
void ContextView::closeDocument(bool discard) {
    if (!doc_) return;
    plainText_.clear();
    pages_->setDocument(nullptr);
    graph_->setDocument(nullptr);
    graph_->setMatches({});
    // Kept: a saved document (opening it again is faster). Dropped: edits the user does not want, and empty documents.
    bool drop = discard || (!doc_->dirty() && doc_->source().empty());
    try {
        if (drop) doc_->store().drop();
        else doc_->flush();
    } catch (const StoreError& e) {
        host_.log(e.what());
    }
    doc_.reset();
}

void ContextView::start() {
    if (!doc_ && !running_) load("");
}

void ContextView::load(const std::string& path) {
    std::string before = doc_ ? doc_->source() : "";
    closeDocument(false);
    problem_.clear();
    again_ = [this, path] { load(path); };
    { std::lock_guard<std::mutex> l(logMutex_); log_.clear(); incoming_.reset(); }
    retry_->setVisible(false);
    if (!library_.available() && !host_.installPageStore()) {
        problem_ = T("TissDB is not installed.");
        retry_->setVisible(true);
        refreshStatus();
        layout();
        return;
    }
    auto recovered = std::make_shared<bool>(false), inUse = std::make_shared<bool>(false);
    Job job;
    job.label = path.empty() ? T("Preparing...") : format(tr("Opening {name}..."), {{"name", fs::u8path(path).filename().u8string()}});
    job.work = [this, path, recovered, inUse](const PageDocument::Progress& progress) {
        library_.prepare([this](const std::string& line) {
            std::lock_guard<std::mutex> l(logMutex_);
            log_.push_back(line);
            if (log_.size() > 400) log_.pop_front();
        });
        auto publish = [this](std::unique_ptr<PageDocument> d) {
            std::lock_guard<std::mutex> l(logMutex_);
            incoming_ = std::move(d);
        };
        std::unique_ptr<PageStore> store;
        try {
            store = library_.find(path);
        } catch (const StoreInUse&) {
            *inUse = true;
            throw;
        }
        if (store) {
            auto d = std::make_unique<PageDocument>(std::move(store));
            bool usable = true;
            try {
                d->loadGraph();
            } catch (const StoreError&) {
                if (d->store().meta()["dirty"] == "1") throw;  // never throw away unsaved edits silently
                usable = false;
            }
            if (usable && (d->dirty() || (!d->sourceChangedOnDisk() && !d->lossy()))) {
                *recovered = d->dirty();
                publish(std::move(d));
                return;
            }
            d->store().drop();
        }
        auto d = std::make_unique<PageDocument>(library_.create());
        PageDocument* raw = d.get();
        if (path.empty()) {
            raw->createEmpty();
            publish(std::move(d));
            return;
        }
        publish(std::move(d));  // its first pages are shown while the rest is read
        raw->importFile(path, progress);
    };
    job.done = [this, path, before, recovered, inUse](const std::string& error) {
        if (*inUse) {
            showInUse(path);
            load(before != path ? before : "");  // back to what was open, or an empty document
            return;
        }
        if (!error.empty()) {
            { std::lock_guard<std::mutex> l(logMutex_); incoming_.reset(); }
            closeDocument(true);
            problem_ = error;
            retry_->setVisible(true);
            return;
        }
        if (*recovered) {
            message_ = T("Unsaved edits were restored.");
            if (doc_ && doc_->sourceChangedOnDisk() &&
                message(host_.mainWindow(), "Unsaved Changes",
                        format(tr("{name} was changed by another program after your unsaved edits. Keep your edits? (No opens the file as it is now.)"),
                               {{"name", displayName()}}), Buttons::YesNo, Icon::Question) == Answer::No) {
                closeDocument(true);
                load(path);
                return;
            }
        }
        if (!path.empty()) host_.log(format(tr("Opened {path} ({kind})"), {{"path", path}, {"kind", tr("Context Editor")}}));
        pages_->setFocus();
    };
    run(std::move(job));
}

bool ContextView::open(const std::string& path) {
    std::error_code ec;
    if (!fs::is_regular_file(fs::u8path(path), ec)) {
        message(host_.mainWindow(), "File Load Error", format(tr("Could not load file: {error}"), {{"error", path}}), Buttons::Ok, Icon::Error);
        return false;
    }
    if (running_) return false;
    std::string full = fs::absolute(fs::u8path(path), ec).lexically_normal().u8string();
    // Before asking about unsaved changes: the document that is open stays. (Without one, load() finds out.)
    if (doc_ && doc_->source() != full && library_.inUse(full)) {
        showInUse(full);
        return false;
    }
    if (!confirmClose()) return false;
    load(full);
    return true;
}

void ContextView::showInUse(const std::string& path) {
    message(host_.mainWindow(), N_("File Already Open"), format(tr("{path} is already open in another editor window."), {{"path", path}}), Buttons::Ok, Icon::Warning);
}

void ContextView::newDocument() {
    if (!running_ && confirmClose()) load("");
}

std::string ContextView::displayName() const {
    if (!doc_) return T("Context Editor");
    return doc_->source().empty() ? T("Untitled.txt") : fs::u8path(doc_->source()).filename().u8string();
}

bool ContextView::save(bool ask) {
    if (!doc_) return false;
    wait();
    if (!doc_) return false;
    std::string path = doc_->source();
    if (ask || path.empty()) {
        auto p = saveFile(host_.mainWindow(), {{N_("Text Files"), "*.txt;*.md;*.haba"}, {N_("Binary Haba Documents"), "*.habad"}, {N_("All Files"), "*"}}, "txt");
        if (!p) return false;
        path = *p;
    } else if (doc_->sourceChangedOnDisk() &&
               message(host_.mainWindow(), "Save", format(tr("{name} was changed by another program. Overwrite it?"), {{"name", displayName()}}),
                       Buttons::YesNo, Icon::Warning) != Answer::Yes) {
        return false;
    }
    if (!hasExtension(path, ".habad") && path != plainText_ && doc_->formatted()) {
        Answer a = message(host_.mainWindow(), "Save",
                           T("A text file cannot keep fonts, sizes, bold, italics and underline. Save as a binary Haba document (.habad) instead?"),
                           Buttons::YesNoCancel, Icon::Question);
        if (a == Answer::Cancel) return false;
        if (a == Answer::No) plainText_ = path;
        if (a == Answer::Yes) {
            std::error_code ec;
            fs::path p = fs::u8path(path).replace_extension(".habad");
            if (fs::exists(p, ec) && message(host_.mainWindow(), "Save", format(tr("{name} already exists. Replace it?"), {{"name", p.filename().u8string()}}),
                                             Buttons::YesNo, Icon::Question) != Answer::Yes)
                return false;
            path = p.u8string();
        }
    }
    auto ok = std::make_shared<bool>(false);
    Job job;
    job.label = T("Saving...");
    job.work = [this, path](const PageDocument::Progress& progress) { doc_->save(path, progress); };
    job.done = [this, ok](const std::string& error) {
        *ok = error.empty();
        if (!*ok) fail("Save Failed", error);
        else message_ = T("Saved.");
    };
    run(std::move(job));
    wait();
    return *ok;
}

bool ContextView::confirmClose() {
    wait();
    if (!doc_) return true;
    if (!doc_->dirty()) return true;
    Answer a = message(host_.mainWindow(), "Unsaved Changes", format(tr("Save changes to {name}?"), {{"name", displayName()}}),
                       Buttons::YesNoCancel, Icon::Question);
    if (a == Answer::Cancel) return false;
    if (a == Answer::Yes) return save(false);
    closeDocument(true);
    return true;
}

void ContextView::fail(const std::string& title, const std::string& error) {
    message_ = error;
    message(host_.mainWindow(), title, error, Buttons::Ok, Icon::Error);
}

void ContextView::scheduleFlush() {
    // Edits reach TissDB half a second after the last key: a crash costs no more than that.
    Application& app = Application::instance();
    if (flushTimer_) app.removeTimer(flushTimer_);
    flushTimer_ = app.addTimer(500, false, [this] {
        flushTimer_ = 0;
        if (doc_ && !running_ && !doc_->flush()) { message_ = doc_->lastError(); refreshStatus(); }
        pages_->update();
    });
}

void ContextView::history(bool redo) {
    if (!doc_ || running_) return;
    if (!(redo ? doc_->canRedo() : doc_->canUndo())) {
        message_ = redo ? T("Nothing to redo") : T("Nothing to undo");
        refreshStatus();
        return;
    }
    auto caret = std::make_shared<std::optional<uint64_t>>();
    auto place = pages_->place();
    bool large = doc_->undoIsLarge(redo);  // a "replace all": stay on the page instead of going to the first match
    auto finish = [this, caret, place, large](const std::string& error) {
        if (!error.empty()) fail("Undo", error);
        if (*caret && !large) pages_->select(**caret, **caret);
        else pages_->restore(place);
        pages_->onEdited();
    };
    if (!large) {
        std::string error;
        try { *caret = redo ? doc_->redo() : doc_->undo(); } catch (const std::exception& e) { error = e.what(); }
        finish(error);
        return;
    }
    Job job;
    job.label = redo ? T("Redo") : T("Undo");
    job.work = [this, redo, caret](const PageDocument::Progress& p) { *caret = redo ? doc_->redo(p) : doc_->undo(p); };
    job.done = finish;
    run(std::move(job));
}

// ------------------------------------------------------------------ fonts and styles
void ContextView::restyle(const StyleChange& change) {
    if (!doc_ || running_ || doc_->pageCount() == 0) return;
    uint64_t from = pages_->selectionStart(), length = pages_->selectionEnd() - from;
    if (length == 0) {
        CharStyle s = pages_->style();
        change.apply(s);
        pages_->setTypingStyle(s);
        pages_->setFocus();
        refreshStyle();
        return;
    }
    auto finish = [this](const std::string& error) {
        if (!error.empty()) fail(N_("Font"), error);
        pages_->onEdited();
        pages_->setFocus();
    };
    if (length <= kRestyleAtOnce) {
        std::string error;
        try { doc_->restyle(from, length, change); } catch (const std::exception& e) { error = e.what(); }
        finish(error);
        return;
    }
    Job job;
    job.label = T("Formatting...");
    job.work = [this, from, length, change](const PageDocument::Progress& p) { doc_->restyle(from, length, change, p); };
    job.done = finish;
    run(std::move(job));
}

void ContextView::toggleStyle(char which) {
    CharStyle s = pages_->style();
    StyleChange c;
    if (which == 'B') c.bold = !s.bold;
    if (which == 'I') c.italic = !s.italic;
    if (which == 'U') c.underline = !s.underline;
    restyle(c);
}

void ContextView::fillFonts() {
    if (fontsListed_) return;
    fontsListed_ = true;
    std::vector<std::string> items = Platform::instance().text().families();
    items.insert(items.begin(), T("Default font"));
    font_->setItems(items);
    refreshStyle();
}

void ContextView::refreshMode() {
    std::string text = overwriteMode() ? T("Overwrite") : T("Insert");
    if (mode_->text() != text) mode_->setText(text);
}

// Shows the style at the caret in the toolbar.
void ContextView::refreshStyle() {
    bool on = doc_ && !running_ && doc_->pageCount() > 0;
    for (Widget* w : std::initializer_list<Widget*>{font_, size_, bold_, italic_, underline_, paste_}) w->setEnabled(on);
    copy_->setEnabled(on && pages_->selectionEnd() > pages_->selectionStart());
    if (!on) return;
    CharStyle s = pages_->style();
    bold_->setChecked(s.bold);
    italic_->setChecked(s.italic);
    underline_->setChecked(s.underline);
    int size = s.size ? s.size : kUsualSize, best = 0, n = static_cast<int>(sizeof kSizes / sizeof kSizes[0]);
    for (int i = 0; i < n; ++i) if (std::abs(kSizes[i] - size) < std::abs(kSizes[best] - size)) best = i;
    size_->setCurrent(best);
    int font = 0;
    if (!s.font.empty()) {
        std::vector<std::string> items = font_->items();
        auto it = std::find(items.begin() + 1, items.end(), s.font);
        font = static_cast<int>(it - items.begin());
        if (it == items.end()) {  // not listed yet, or not installed here
            items.push_back(s.font);
            font_->setItems(items);
        }
    }
    font_->setCurrent(font);
}

// ------------------------------------------------------------------ find and replace
TextQuery ContextView::query() const {
    TextQuery q;
    q.text = findEdit_->text();
    q.matchCase = case_->checked();
    q.wholeWord = word_->checked();
    return q;
}

void ContextView::showFind(bool replace) {
    if (!doc_) return;
    bool wasVisible = findVisible_;
    findVisible_ = true;
    replaceVisible_ = replace;
    std::string sel = pages_->selectionEnd() - pages_->selectionStart() <= 200 ? pages_->selectedText() : "";
    if (!sel.empty() && sel.find('\n') == std::string::npos && !(wasVisible && sel == findEdit_->text())) findEdit_->setText(sel);
    layout();
    findEdit_->setFocus();
    findEdit_->selectAll();
    queryChanged();
    update();
}

void ContextView::hideFind() {
    bool was = findVisible_;
    findVisible_ = replaceVisible_ = false;
    pages_->setHighlight({});
    graph_->setMatches({});
    layout();
    if (was) pages_->setFocus();
    update();
}

void ContextView::queryChanged() {
    pages_->setHighlight(query());
    findStatus_->setText("");
    Application& app = Application::instance();
    if (countTimer_) app.removeTimer(countTimer_);
    countTimer_ = app.addTimer(200, false, [this] { countTimer_ = 0; countMatches(); });
}

// Marks the pages with matches in the graph.
void ContextView::countMatches() {
    TextQuery q = query();
    if (!doc_ || running_ || !findVisible_) return;
    if (q.text.empty() || !PageDocument::isExact(q)) { graph_->setMatches({}); return; }
    try {
        std::vector<size_t> pages = doc_->candidates(q);
        graph_->setMatches(std::set<size_t>(pages.begin(), pages.end()));
        findStatus_->setText(pages.empty() ? T("Text not found.")
                                           : format(tr("On {count} of {total} pages"), {{"count", std::to_string(pages.size())},
                                                                                        {"total", std::to_string(doc_->pageCount())}}));
    } catch (const StoreError& e) {
        findStatus_->setText(e.what());
    }
}

void ContextView::findNext(bool forward) {
    if (!doc_ || running_) return;
    TextQuery q = query();
    if (q.text.empty()) { showFind(replaceVisible_); return; }
    try {
        uint64_t from = forward ? pages_->selectionEnd() : pages_->selectionStart();
        auto m = doc_->find(q, from, forward);
        if (!m) { findStatus_->setText(T("Text not found.")); return; }
        bool wrapped = forward ? m->offset < from : m->offset >= from;
        pages_->select(m->offset, m->offset + m->length);
        message_ = wrapped ? (forward ? T("Continued from the start.") : T("Continued from the end.")) : "";
        refreshStatus();
    } catch (const StoreError& e) {
        findStatus_->setText(e.what());
    }
}

void ContextView::replaceOne() {
    if (!doc_ || running_) return;
    TextQuery q = query();
    if (q.text.empty()) return;
    uint64_t from = pages_->selectionStart(), to = pages_->selectionEnd();
    // Only a match is replaced: find it again next to its surroundings (whole words).
    bool match = false;
    if (to - from == q.text.size()) {
        try {
            auto m = doc_->find(q, from);
            match = m && m->offset == from && m->length == to - from;
        } catch (const StoreError& e) {
            findStatus_->setText(e.what());
            return;
        }
    }
    if (match) {
        doc_->endUndoGroup();
        pages_->insert(replaceEdit_->text());
    }
    findNext(true);
}

void ContextView::replaceAll() {
    if (!doc_ || running_) return;
    TextQuery q = query();
    std::string with = replaceEdit_->text();
    if (q.text.empty()) return;
    auto count = std::make_shared<size_t>(0);
    Job job;
    job.label = T("Replacing...");
    job.work = [this, q, with, count](const PageDocument::Progress& p) { *count = doc_->replaceAll(q, with, p); };
    auto place = pages_->place();
    job.done = [this, count, place](const std::string& error) {
        pages_->restore(place);
        if (!error.empty()) fail("Replace All", error);
        else message_ = format(tr("Replaced {count} matches."), {{"count", std::to_string(*count)}});
    };
    run(std::move(job));
}

void ContextView::goToPageDialog() {
    if (!doc_) return;
    auto t = promptText(host_.mainWindow(), "Go to Page...", "Page number:", std::to_string(doc_->current() + 1));
    if (!t) return;
    long n = std::strtol(t->c_str(), nullptr, 10);
    if (n >= 1) pages_->goToPage(static_cast<size_t>(n) - 1);
    pages_->setFocus();
}

// ------------------------------------------------------------------ spelling
void ContextView::chooseDictionary(int item) {
    std::string name = item > 0 ? dictionaries_[static_cast<size_t>(item) - 1] : "";
    message_.clear();
    if (!spell_.load(name)) {
        message_ = spell_.problem();
        dictionary_->setCurrent(0);
    }
    spelling_ = spell_.active();
    if (onSpelling) onSpelling(name, spelling_);
    pages_->update();
    refreshStatus();
}

void ContextView::nextMisspelling() {
    if (!doc_) return;
    if (!spell_.active()) message_ = T("Spelling is off.");
    else if (pages_->nextMisspelling()) message_.clear();
    else message_ = T("No more misspellings on this page and the next.");
    pages_->setFocus();
    refreshStatus();
}

// ------------------------------------------------------------------ status and layout
void ContextView::refreshStatus() {
    std::string s;
    if (running_) {
        s = job_.label;
        if (progress_ > 0) s += " " + std::to_string(static_cast<int>(progress_ * 100)) + "%";
    } else if (doc_ && doc_->pageCount() > 0) {
        size_t cur = doc_->current(), n = doc_->pageCount();
        size_t first = cur - std::min(cur, PageDocument::kNeighbours), last = std::min(n - 1, cur + PageDocument::kNeighbours);
        s = format(tr("Page {page} of {total}"), {{"page", std::to_string(cur + 1)}, {"total", std::to_string(n)}}) + "   \xC2\xB7   " +
            fileSize(doc_->size()) + "   \xC2\xB7   " +
            format(tr("In memory: pages {first}-{last}"), {{"first", std::to_string(first + 1)}, {"last", std::to_string(last + 1)}}) +
            "   \xC2\xB7   " + library_.description();
    }
    if (!message_.empty()) s = message_ + (s.empty() ? "" : "   \xC2\xB7   ") + s;
    status_->setText(s);
    if (!doc_) update();
}

std::string ContextView::info() const {
    if (!doc_) return problem_;
    return format(tr("Text document: {name}"), {{"name", doc_->source().empty() ? displayName() : doc_->source()}}) + "\n" +
           format(tr("Size: {size}"), {{"size", fileSize(doc_->size())}}) + "\n" +
           format(tr("Pages: {count}"), {{"count", std::to_string(doc_->pageCount())}}) + "\n" +
           format(tr("Pages in memory: {count}"), {{"count", std::to_string(doc_->loadedPages())}}) + "\n" +
           format(tr("Stored in: {name}"), {{"name", library_.description()}});
}

void ContextView::layout() {
    int w = width(), h = height(), pw = std::min(kPanelWidth, w / 3), left = w - pw, y = 0;
    auto center = [&](Widget* x, int px, int pwid, int ph) { move(x, px, y + (kBarHeight - ph) / 2, pwid, ph); };
    int x = 8;
    // The tools continue on a second line when there is no room.
    int right = left - 8, tx = x;
    auto tool = [&](Widget* tw, int wide, int gap) {
        if (tx > x && tx + wide > right) { tx = x; y += kBarHeight; }
        center(tw, tx, wide, 26);
        tx += wide + gap;
    };
    tool(findBtn_, findBtn_->preferredWidth(), 12);
    tool(font_, 168, 4);
    tool(size_, 56, 10);
    for (Button* b : {bold_, italic_, underline_}) tool(b, 30, b == underline_ ? 10 : 2);
    tool(copy_, copy_->preferredWidth(), 4);
    tool(paste_, paste_->preferredWidth(), 10);
    int lw0 = spellLabel_->preferredWidth(), spelling = lw0 + 6 + 120;
    if (tx + spelling > right) y += kBarHeight;
    center(spellLabel_, right - spelling, lw0, 20);
    center(dictionary_, right - 120, 120, 26);
    y += kBarHeight;
    toolbar_ = y;

    bool showPages = doc_ != nullptr;
    for (Widget* c : std::initializer_list<Widget*>{findLabel_, findEdit_, prev_, next_, case_, word_, closeFind_, findStatus_})
        c->setVisible(findVisible_ && showPages);
    for (Widget* c : std::initializer_list<Widget*>{replaceLabel_, replaceEdit_, replace_, replaceAll_}) c->setVisible(replaceVisible_ && showPages);
    if (findVisible_ && showPages) {
        int lw = std::max(findLabel_->preferredWidth(), replaceVisible_ ? replaceLabel_->preferredWidth() : 0);
        int b1 = std::max(prev_->preferredWidth(), replace_->preferredWidth()), b2 = std::max(next_->preferredWidth(), replaceAll_->preferredWidth());
        int cw = case_->preferredWidth() + 4, ww = word_->preferredWidth() + 4;
        int field = std::max(90, std::min(300, left - 16 - lw - 8 - b1 - b2 - cw - ww - 26 - 5 * 6));
        int fx = x + lw + 8;
        center(findLabel_, x, lw, 20);
        center(findEdit_, fx, field, 26);
        int bx = fx + field + 6;
        center(prev_, bx, b1, 26);
        center(next_, bx + b1 + 6, b2, 26);
        int ox = bx + b1 + 6 + b2 + 10;
        center(case_, ox, cw, 24);
        center(word_, ox + cw + 6, ww, 24);
        center(closeFind_, left - 32, 26, 26);
        if (!replaceVisible_) {
            int sx = ox + cw + ww + 14;
            center(findStatus_, sx, std::max(0, left - 38 - sx), 20);
        }
        y += kBarHeight;
        if (replaceVisible_) {
            center(replaceLabel_, x, lw, 20);
            center(replaceEdit_, fx, field, 26);
            center(replace_, bx, b1, 26);
            center(replaceAll_, bx + b1 + 6, b2, 26);
            center(findStatus_, ox, std::max(0, left - ox - 8), 20);
            y += kBarHeight;
        }
    }
    pages_->setVisible(showPages);
    move(pages_, 0, y, left, h - y - kStatusHeight);
    move(graph_, left, 0, pw, h - kStatusHeight);
    int mw = 22 + std::max(Painter::measure(T("Insert"), uiFont()), Painter::measure(T("Overwrite"), uiFont()));
    move(status_, 0, h - kStatusHeight, w - mw, kStatusHeight);
    move(mode_, w - mw, h - kStatusHeight, mw, kStatusHeight);
    mode_->setVisible(showPages);
    int rw = retry_->preferredWidth() + 20;
    move(retry_, 24, h - kStatusHeight - 46, rw, 30);
}

void ContextView::paint(Painter& p) {
    refreshMode();  // may have been switched in another text box
    p.fill(Rect(0, 0, width(), height()), themeColor("bg"));
    p.fill(Rect(0, height() - kStatusHeight, width(), kStatusHeight), themeColor("status_bg"));
    if (doc_) {
        if (!pages_->visible()) layout();
        return;
    }
    // Nothing open yet: what is going on, or went wrong.
    if (pages_->visible()) layout();
    int y = toolbar_ + 16, w = width() - std::min(kPanelWidth, width() / 3) - 48;
    if (w < 50) return;
    std::string head = !problem_.empty() ? T("The document could not be opened.") : job_.label;
    p.text(24, y, head, themeColor("heading"), uiFont(2, true));
    y += 30;
    int lh = Painter::metrics(uiFont()).lineHeight;
    if (!problem_.empty()) {
        for (const auto& line : Painter::wrap(problem_, w, uiFont())) { p.text(24, y, line, themeColor("fg"), uiFont()); y += lh; }
        y += 10;
    }
    std::lock_guard<std::mutex> l(logMutex_);
    std::vector<std::string> rows;
    for (const auto& line : log_) for (const auto& r : Painter::wrap(line.substr(0, 2000), w, uiFont(-1))) rows.push_back(r);
    size_t room = static_cast<size_t>(std::max(0, (height() - kStatusHeight - 60 - y) / lh));
    for (size_t i = rows.size() > room ? rows.size() - room : 0; i < rows.size(); ++i, y += lh) p.text(24, y, rows[i], themeColor("muted"), uiFont(-1));
}

}  // namespace ui
}  // namespace haba
