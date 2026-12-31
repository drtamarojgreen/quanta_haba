// PresentationView.cpp - the .haba presentation workspace (raw text, live WYSIWYG preview,
// symbol outline, TODO explorer, console, actionable tasks, script layer) on the native toolkit.
#include "Views.h"
#include "HabaParser.h"
#include "I18n.h"
#include "ScriptAnalyzer.h"
#include <algorithm>
#include <regex>
#include <sstream>

namespace haba {
namespace ui {

namespace {
const char* kTabs[] = {N_("WYSIWYG Preview"), N_("Symbol Outline"), N_("TODO Explorer"), N_("Console Output"), N_("Actionable Tasks")};
}  // namespace

PresentationView::PresentationView(Widget* parent, Host& host) : Widget(parent), host_(host) {
    rawLabel_ = new Label(this, T("Raw .haba Text"));
    raw_ = new TextEdit(this, true);
    raw_->onChange = [this] { schedule(previewTimer_, &PresentationView::updatePreview); };  // live preview
    raw_->onTyped = [this](const std::string& s) { if (recording) macro += s; };
    tabs_ = new TabWidget(this);
    preview_ = new TextEdit(tabs_->addTab(T(kTabs[0])), false);
    preview_->readOnly = true;
    preview_->paper = true;
    symbols_ = new ListBox(tabs_->addTab(T(kTabs[1])));
    todos_ = new ListBox(tabs_->addTab(T(kTabs[2])));
    console_ = new TextEdit(tabs_->addTab(T(kTabs[3])), true);
    console_->readOnly = true;
    tasks_ = new ListBox(tabs_->addTab(T(kTabs[4])));
    scriptLabel_ = new Label(this, T("Script Layer (.js)"));
    script_ = new TextEdit(this, true);
    script_->onChange = [this] { if (!suppress_) schedule(analysisTimer_, &PresentationView::updateAnalysis); };
    updateBtn_ = new Button(this, T("Update Preview"));
    updateBtn_->onClick = [this] { updatePreview(); };
    demoBtn_ = new Button(this, T("Run Model Demo"));
    demoBtn_->onClick = [this] { if (onModelDemo) onModelDemo(); };
}

PresentationView::~PresentationView() {
    Application& app = Application::instance();
    if (previewTimer_) app.removeTimer(previewTimer_);
    if (analysisTimer_) app.removeTimer(analysisTimer_);
}

void PresentationView::schedule(int& timer, void (PresentationView::*fn)()) {
    Application& app = Application::instance();
    if (timer) app.removeTimer(timer);
    int* slot = &timer;
    timer = app.addTimer(250, false, [this, slot, fn] {
        *slot = 0;
        (this->*fn)();
    });
}

void PresentationView::layout() {
    int w = width(), h = height();
    int pad = 6, top = h * 55 / 100;
    int half = (w - 3 * pad) / 2;
    move(rawLabel_, pad, pad, half, 20);
    move(raw_, pad, pad + 22, half, top - pad - 22);
    move(tabs_, 2 * pad + half, pad, half, top);
    int sy = top + pad + 4;
    move(scriptLabel_, pad, sy + 6, 300, 20);
    int dw = std::max(150, demoBtn_->preferredWidth()), uw = std::max(150, updateBtn_->preferredWidth());
    move(demoBtn_, w - pad - dw, sy, dw, 28);
    move(updateBtn_, w - pad - dw - 6 - uw, sy, uw, 28);
    move(script_, pad, sy + 34, w - 2 * pad, h - sy - 34 - pad);
}

std::string PresentationView::rawText() const { return raw_->text(); }

void PresentationView::setRawText(const std::string& t) {
    raw_->setText(t);
    updatePreview();
}

std::string PresentationView::scriptText() const { return script_->text(); }
std::string PresentationView::consoleText() const { return console_->text(); }
void PresentationView::setConsoleText(const std::string& t) { console_->setText(t); }
void PresentationView::log(const std::string& m) { console_->append(m); }
void PresentationView::focusRaw() { raw_->setFocus(); }

void PresentationView::updatePreview() {
    HabaParser parser;
    HabaData data;
    std::string out;
    std::vector<LineStyle> styles;
    try {
        data = parser.parse(rawText());
        std::stringstream ss(data.content);
        std::string line;
        size_t i = 0;
        static const std::regex pair(R"(([\w-]+)\s*:\s*'([^']*)')");
        while (std::getline(ss, line)) {
            LineStyle st;
            st.custom = true;
            st.color = 0x000000;
            if (i < data.presentation_items.size()) {
                const std::string& style = data.presentation_items[i].second;
                for (auto it = std::sregex_iterator(style.begin(), style.end(), pair); it != std::sregex_iterator(); ++it) {
                    std::string key = (*it)[1], value = (*it)[2];
                    if (key == "color" && value.size() == 7 && value[0] == '#') {
                        st.color = static_cast<Color>(std::stoul(value.substr(1), nullptr, 16));
                    } else if (key == "font-size") {
                        std::string digits;
                        for (char c : value) if (c >= '0' && c <= '9') digits += c;
                        if (!digits.empty() && digits.size() < 5) st.size = std::max(6, std::min(200, std::stoi(digits)));
                    } else if (key == "font-weight") {
                        st.bold = value == "bold" || value == "700" || value == "800" || value == "900";
                    }
                }
            }
            if (!out.empty() || i > 0) out += '\n';
            out += line;
            styles.push_back(st);
            ++i;
        }
    } catch (const std::exception& e) {
        LineStyle st;
        st.custom = true;
        st.color = 0xc00000;
        out = T("Parse error: ") + e.what();
        styles = {st};
    }
    preview_->setText(out);
    preview_->setLineStyles(styles);

    // Like the Python editor, the script panel mirrors the document's script layer.
    if (script_->text() != data.script) {
        suppress_ = true;
        script_->setText(data.script);
        suppress_ = false;
    }
    updateAnalysis();
}

void PresentationView::updateAnalysis() {
    std::string script = scriptText();
    std::vector<std::string> syms, todos, tasks;
    for (const auto& s : findSymbols(script))
        syms.push_back(s.name + " (" + s.type + ", " + format(tr("line {line}"), {{"line", std::to_string(s.line)}}) + ")");
    for (const auto& t : findTodos(script)) {
        todos.push_back(t.text + " (" + format(tr("line {line}"), {{"line", std::to_string(t.line)}}) + ")");
        tasks.push_back("[TODO] " + t.text);
    }
    symbols_->setItems(syms);
    todos_->setItems(todos);
    tasks_->setItems(tasks);
}

void PresentationView::undo() { (script_->hasFocus() ? script_ : raw_)->undo(); }
void PresentationView::redo() { (script_->hasFocus() ? script_ : raw_)->redo(); }

bool PresentationView::find(const std::string& needle) {
    if (!raw_->find(needle)) return false;
    raw_->setFocus();
    return true;
}

void PresentationView::playMacro() {
    if (macro.empty()) return;
    raw_->setFocus();
    bool was = recording;
    recording = false;  // never record the playback itself
    raw_->insertText(macro);
    recording = was;
}

}  // namespace ui
}  // namespace haba
