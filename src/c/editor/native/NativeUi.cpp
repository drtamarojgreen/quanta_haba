#include "NativeUi.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>

namespace fs = std::filesystem;

namespace haba {
namespace ui {

int textWidth(const std::string& utf8, bool bold) { return Painter::measure(utf8, uiFont(0, bold)); }

std::string fmtFloat(float v, int decimals) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, static_cast<double>(v));
    std::string s = buf;
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}

std::optional<float> parseFloat(const std::string& s) {
    std::string t = s;
    std::replace(t.begin(), t.end(), ',', '.');  // decimal comma (de/fr/es users)
    const char* b = t.c_str();
    char* end = nullptr;
    double v = std::strtod(b, &end);
    if (end == b || !std::isfinite(v)) return std::nullopt;
    return static_cast<float>(v);
}

Color toColor(float r, float g, float b) {
    auto c = [](float v) { return static_cast<Color>(std::lround(std::max(0.0f, std::min(1.0f, v)) * 255.0f)); };
    return (c(r) << 16) | (c(g) << 8) | c(b);
}

void fromColor(Color c, float rgb[3]) {
    rgb[0] = ((c >> 16) & 255) / 255.0f;
    rgb[1] = ((c >> 8) & 255) / 255.0f;
    rgb[2] = (c & 255) / 255.0f;
}

LineEdit* enterEdit(Widget* parent, std::function<void()> apply) {
    auto* e = new LineEdit(parent);
    e->onCommit = std::move(apply);
    return e;
}

// ------------------------------------------------------------------ Dialog
Dialog::Dialog(Window* owner, const std::string& title, int w, int h) : Window(title, w, h, owner) {
    addShortcut(KeyEscape, false, false, [this] {
        if (onEscape) onEscape();
        else close();
    });
}

void Dialog::setDefault(std::function<void()> fn) { addShortcut(KeyReturn, false, false, std::move(fn)); }

// ------------------------------------------------------------------ message box
Answer message(Window* owner, const std::string& englishTitle, const std::string& body, Buttons buttons, Icon icon) {
    const int w = 460, textX = 64, textW = w - textX - 18;
    FontSpec f = uiFont();
    auto lines = Painter::wrap(body, textW, f);
    int lh = Painter::metrics(f).lineHeight;
    int textH = std::max(40, static_cast<int>(lines.size()) * lh);
    int h = std::min(640, textH + 84);
    Dialog d(owner, T(englishTitle), w, h);
    Answer result = buttons == Buttons::Ok ? Answer::Ok : buttons == Buttons::YesNo ? Answer::No : Answer::Cancel;

    auto* mark = new Canvas(d.body());
    mark->onPaint = [icon](Painter& p) {
        Color c = icon == Icon::Error ? 0xc0392b : icon == Icon::Warning ? 0xe0a020 : icon == Icon::Question ? 0x2f7fc1 : 0x3f9b44;
        p.fillPolygon({{16, 0}, {28, 4}, {32, 16}, {28, 28}, {16, 32}, {4, 28}, {0, 16}, {4, 4}}, c);
        const char* g = icon == Icon::Error ? "\xC3\x97" : icon == Icon::Warning ? "!" : icon == Icon::Question ? "?" : "i";
        p.textIn(Rect(0, 0, 32, 32), g, 0xffffff, uiFont(5, true), AlignCenter, false);
    };
    move(mark, 18, 16, 32, 32);
    auto* text = new Label(d.body(), body);
    text->wrap = true;
    move(text, textX, 16, textW, textH);

    std::vector<std::pair<std::string, Answer>> defs;
    if (buttons == Buttons::Ok) defs = {{T("OK"), Answer::Ok}};
    else if (buttons == Buttons::YesNo) defs = {{T("Yes"), Answer::Yes}, {T("No"), Answer::No}};
    else defs = {{T("Yes"), Answer::Yes}, {T("No"), Answer::No}, {T("Cancel"), Answer::Cancel}};
    int x = w - 14;
    Button* first = nullptr;
    for (auto it = defs.rbegin(); it != defs.rend(); ++it) {
        auto* b = new Button(d.body(), it->first, Button::Push, it == defs.rend() - 1 ? "accent" : "");
        int bw = std::max(84, b->preferredWidth());
        x -= bw;
        move(b, x, h - 44, bw, 30);
        x -= 8;
        Answer a = it->second;
        b->onClick = [&d, &result, a] { result = a; d.close(); };
        first = b;
    }
    d.setDefault([&d, &result, &defs] { result = defs.front().second; d.close(); });
    if (first) first->setFocus();
    d.exec();
    return result;
}

// ------------------------------------------------------------------ prompt
std::optional<std::string> promptText(Window* owner, const std::string& englishTitle, const std::string& englishLabel,
                                      const std::string& initial) {
    std::optional<std::string> result;
    Dialog d(owner, T(englishTitle), 360, 124);
    move(new Label(d.body(), T(englishLabel)), 14, 12, 332, 20);
    auto* edit = new LineEdit(d.body(), initial);
    move(edit, 14, 36, 332, 26);
    auto accept = [&] { result = edit->text(); d.close(); };
    edit->onCommit = [&] { if (edit->hasFocus()) accept(); };
    auto* ok = new Button(d.body(), T("OK"), Button::Push, "accent");
    move(ok, 170, 80, 84, 30);
    ok->onClick = accept;
    auto* cancel = new Button(d.body(), T("Cancel"));
    move(cancel, 262, 80, 84, 30);
    cancel->onClick = [&] { d.close(); };
    d.setDefault(accept);
    edit->setFocus();
    edit->selectAll();
    d.exec();
    return result;
}

// ------------------------------------------------------------------ colour picker
bool chooseColor(Window* owner, float rgbIn[3]) {
    static const Color palette[] = {
        0x000000, 0x404040, 0x808080, 0xb0b0b0, 0xd8d8d8, 0xffffff, 0x7f0000, 0xc0392b, 0xff5c4d, 0xffb3a7,
        0x7a4a00, 0xe67e22, 0xf2b01e, 0xffe08a, 0x556b2f, 0x357438, 0x4caf50, 0xa8e0a8, 0x00695c, 0x1abc9c,
        0x7fdbca, 0x0d3b66, 0x2f7fc1, 0x5dade2, 0xaed6f1, 0x4a235a, 0x8e44ad, 0xc39bd3, 0x880e4f, 0xe91e63,
        0xf8bbd0, 0x5d4037, 0xa1887f, 0xd7ccc8, 0x263238, 0x607d8b,
    };
    const int cols = 12, cell = 24;
    Color original = toColor(rgbIn[0], rgbIn[1], rgbIn[2]);
    Color current = original;
    bool ok = false;
    Dialog d(owner, T("Choose Colour"), 360, 330);
    Slider* sliders[3];
    Label* values[3];
    LineEdit* hex = nullptr;
    Canvas* preview = nullptr;
    bool syncing = false;
    auto sync = [&](bool fromHex) {
        syncing = true;
        for (int i = 0; i < 3; ++i) {
            int v = static_cast<int>((current >> (16 - 8 * i)) & 255);
            sliders[i]->setValue(v);
            values[i]->setText(std::to_string(v));
        }
        if (!fromHex) {
            char b[8];
            std::snprintf(b, sizeof b, "#%06X", current & 0xffffff);
            hex->setText(b);
        }
        preview->update();
        syncing = false;
    };

    auto* grid = new Canvas(d.body());
    grid->cursorShape = Cursor::Hand;
    grid->onPaint = [&](Painter& p) {
        for (int i = 0; i < static_cast<int>(sizeof(palette) / sizeof(palette[0])); ++i) {
            Rect r((i % cols) * (cell + 4), (i / cols) * (cell + 4), cell, cell);
            p.fill(r, palette[i]);
            p.frame(r, palette[i] == current ? themeColor("select_bg") : themeColor("border"), palette[i] == current ? 2 : 1);
        }
    };
    grid->onMouseDown = [&](const MouseEvent& e) {
        int i = (e.y / (cell + 4)) * cols + e.x / (cell + 4);
        if (i >= 0 && i < static_cast<int>(sizeof(palette) / sizeof(palette[0])) && e.x % (cell + 4) < cell) {
            current = palette[i];
            sync(false);
        }
        return true;
    };
    move(grid, 14, 12, cols * (cell + 4), 3 * (cell + 4));
    const char* names[3] = {N_("Red"), N_("Green"), N_("Blue")};
    int y = 112;
    for (int i = 0; i < 3; ++i) {
        move(new Label(d.body(), T(names[i])), 14, y + 3, 70, 20);
        sliders[i] = new Slider(d.body(), 0, 255);
        move(sliders[i], 88, y, 206, 24);
        values[i] = new Label(d.body(), "0");
        move(values[i], 300, y + 3, 44, 20);
        int shift = 16 - 8 * i;
        sliders[i]->onChange = [&, shift](int v, bool) {
            if (syncing) return;
            current = (current & ~(0xffu << shift)) | (static_cast<Color>(v) << shift);
            sync(false);
        };
        y += 30;
    }
    move(new Label(d.body(), T("Hex")), 14, y + 4, 70, 20);
    hex = new LineEdit(d.body());
    move(hex, 88, y, 100, 26);
    hex->onChange = [&] {
        std::string t = hex->text();
        if (!t.empty() && t[0] == '#') t.erase(0, 1);
        if (t.size() == 6 && std::all_of(t.begin(), t.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)); })) {
            current = static_cast<Color>(std::strtoul(t.c_str(), nullptr, 16));
            sync(true);
        }
    };
    preview = new Canvas(d.body());
    preview->onPaint = [&](Painter& p) {
        p.fill(Rect(0, 0, 60, 26), original);
        p.fill(Rect(60, 0, 60, 26), current);
        p.frame(Rect(0, 0, 120, 26), themeColor("border"));
    };
    move(preview, 224, y, 120, 26);
    auto accept = [&] { ok = true; d.close(); };
    auto* okB = new Button(d.body(), T("OK"), Button::Push, "accent");
    move(okB, 168, 286, 84, 30);
    okB->onClick = accept;
    auto* cancel = new Button(d.body(), T("Cancel"));
    move(cancel, 260, 286, 84, 30);
    cancel->onClick = [&] { d.close(); };
    d.setDefault(accept);
    sync(false);
    d.exec();
    if (ok) fromColor(current, rgbIn);
    return ok;
}

// ------------------------------------------------------------------ file / folder browser
namespace {
enum class FileMode { Open, Save, Folder };

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool glob(const char* p, const char* s) {
    if (!*p) return !*s;
    if (*p == '*') return glob(p + 1, s) || (*s && glob(p, s + 1));
    if (*s && (*p == '?' || *p == *s)) return glob(p + 1, s + 1);
    return false;
}

bool matches(const std::string& name, const std::string& patterns) {
    std::string n = lower(name);
    size_t start = 0;
    while (start <= patterns.size()) {
        size_t semi = patterns.find(';', start);
        std::string pat = lower(patterns.substr(start, semi == std::string::npos ? std::string::npos : semi - start));
        if (pat == "*.*" || pat == "*" || glob(pat.c_str(), n.c_str())) return true;
        if (semi == std::string::npos) break;
        start = semi + 1;
    }
    return false;
}

std::string homeDir() {
    const char* h = std::getenv("HOME");
    return h && *h ? h : "/";
}

std::string& lastDirectory() {
    static std::string d;
    return d;
}

std::optional<std::string> fileDialog(Window* owner, FileMode mode, const std::vector<FileFilter>& filters, const std::string& defExt,
                                      const std::string& title, const std::string& initialDir) {
    std::optional<std::string> result;
    std::string dir = initialDir;
    std::error_code ec;
    if (dir.empty() || !fs::is_directory(fs::u8path(dir), ec)) dir = lastDirectory();
    if (dir.empty() || !fs::is_directory(fs::u8path(dir), ec)) dir = homeDir();
    const int W = 640, H = 460;
    Dialog d(owner, title, W, H);
    d.setMinimumSize(480, 340);
    auto* up = new Button(d.body(), "\xE2\x86\x91 " + T("Up"));
    auto* home = new Button(d.body(), T("Home"));
    auto* path = new LineEdit(d.body(), dir);
    auto* list = new ListBox(d.body());
    auto* nameLabel = new Label(d.body(), T("File name:"));
    auto* name = new LineEdit(d.body());
    auto* filterBox = new ComboBox(d.body());
    auto* hidden = new Button(d.body(), T("Show hidden files"), Button::Check);
    auto* status = new Label(d.body(), "", "muted");
    const char* okText = mode == FileMode::Open ? N_("Open") : mode == FileMode::Save ? N_("Save") : N_("Select Folder");
    auto* ok = new Button(d.body(), T(okText), Button::Push, "accent");
    auto* cancel = new Button(d.body(), T("Cancel"));
    if (mode == FileMode::Folder) { nameLabel->setVisible(false); name->setVisible(false); filterBox->setVisible(false); }
    std::vector<std::string> filterNames;
    for (const auto& f : filters) filterNames.push_back(T(f.englishLabel) + "  (" + f.patterns + ")");
    filterBox->setItems(filterNames);
    filterBox->setCurrent(0);

    // The extension that belongs to the chosen file type ("*.habad"), or the default one.
    auto extension = [&] {
        int i = filterBox->current();
        std::string p = i >= 0 && i < static_cast<int>(filters.size()) ? filters[i].patterns : "";
        return p.size() > 2 && p.compare(0, 2, "*.") == 0 && p.find_first_of("*?;", 2) == std::string::npos ? p.substr(2) : defExt;
    };

    struct Entry { std::string name; bool dir; };
    std::vector<Entry> entries;
    auto refresh = [&] {
        entries.clear();
        std::error_code e2;
        fs::directory_iterator it(fs::u8path(dir), fs::directory_options::skip_permission_denied, e2);
        if (e2) status->setText(e2.message());
        else status->setText("");
        for (; !e2 && it != fs::directory_iterator(); it.increment(e2)) {
            std::string n = it->path().filename().u8string();
            if (!hidden->checked() && !n.empty() && n[0] == '.') continue;
            std::error_code e3;
            bool isDir = it->is_directory(e3);
            if (!isDir) {
                if (mode == FileMode::Folder) continue;
                int fi = filterBox->current();
                if (fi >= 0 && fi < static_cast<int>(filters.size()) && !matches(n, filters[fi].patterns)) continue;
            }
            entries.push_back({n, isDir});
        }
        std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
            if (a.dir != b.dir) return a.dir;
            return lower(a.name) < lower(b.name);
        });
        std::vector<std::string> items;
        for (const auto& en : entries) items.push_back(en.dir ? "\xF0\x9F\x93\x81 " + en.name + "/" : "    " + en.name);
        list->setItems(items);
        list->setCurrent(-1);
        path->setText(dir);
    };
    auto enter = [&](const std::string& target) {
        std::error_code e2;
        fs::path p = fs::u8path(target);
        if (p.is_relative()) p = fs::u8path(dir) / p;
        p = fs::weakly_canonical(p, e2);
        if (fs::is_directory(p, e2)) {
            dir = p.u8string();
            refresh();
            return true;
        }
        return false;
    };
    auto accept = [&] {
        if (mode == FileMode::Folder) {
            int i = list->current();
            std::string chosen = dir;
            if (i >= 0 && i < static_cast<int>(entries.size()) && entries[i].dir) chosen = (fs::u8path(dir) / fs::u8path(entries[i].name)).u8string();
            result = chosen;
            lastDirectory() = dir;
            d.close();
            return;
        }
        std::string n = name->text();
        if (n.empty()) {
            int i = list->current();
            if (i >= 0 && i < static_cast<int>(entries.size()) && entries[i].dir) enter(entries[i].name);
            return;
        }
        if (enter(n)) { name->setText(""); return; }
        fs::path p = fs::u8path(n);
        if (!n.empty() && n[0] == '~') p = fs::u8path(homeDir() + n.substr(1));
        if (p.is_relative()) p = fs::u8path(dir) / p;
        std::error_code e2;
        if (mode == FileMode::Open) {
            if (!fs::exists(p, e2)) {
                message(&d, "Open", format(tr("The specified file does not exist: {path}"), {{"path", p.u8string()}}), Buttons::Ok, Icon::Warning);
                return;
            }
        } else {
            if (!extension().empty() && p.extension().empty()) p += "." + extension();
            if (!fs::is_directory(p.parent_path(), e2)) {
                message(&d, "Save Failed", p.parent_path().u8string(), Buttons::Ok, Icon::Error);
                return;
            }
            if (fs::exists(p, e2) &&
                message(&d, "Save", format(tr("{name} already exists. Replace it?"), {{"name", p.filename().u8string()}}), Buttons::YesNo,
                        Icon::Question) != Answer::Yes)
                return;
        }
        result = p.u8string();
        lastDirectory() = p.parent_path().u8string();
        d.close();
    };

    up->onClick = [&] { enter(fs::u8path(dir).parent_path().u8string()); };
    home->onClick = [&] { enter(homeDir()); };
    path->onCommit = [&] { if (!enter(path->text())) { path->setText(dir); status->setText(T("Folder not found")); } };
    hidden->onClick = refresh;
    filterBox->onChange = [&](int) {
        // Saving: a name that has the extension of another type gets the one of this type.
        fs::path n = fs::u8path(name->text());
        bool known = false;
        for (const auto& f : filters) known = known || (f.patterns != "*" && matches(n.filename().u8string(), f.patterns));
        if (mode == FileMode::Save && known && !matches(n.filename().u8string(), filters[filterBox->current()].patterns))
            name->setText(n.replace_extension(extension()).u8string());
        refresh();
    };
    list->onSelect = [&](int i) {
        if (mode != FileMode::Folder && i >= 0 && i < static_cast<int>(entries.size()) && !entries[i].dir) name->setText(entries[i].name);
    };
    list->onActivate = [&](int i) {
        if (i < 0 || i >= static_cast<int>(entries.size())) return;
        if (entries[i].dir) enter(entries[i].name);
        else if (mode != FileMode::Folder) { name->setText(entries[i].name); accept(); }
    };
    name->onCommit = [&] { if (name->hasFocus()) accept(); };
    ok->onClick = accept;
    cancel->onClick = [&] { d.close(); };
    d.setDefault(accept);

    d.onLayout = [&] {
        int w = d.width(), h = d.height();
        int x = 12;
        int uw = std::max(70, up->preferredWidth()), hw = std::max(70, home->preferredWidth());
        move(up, x, 10, uw, 28);
        move(home, x + uw + 6, 10, hw, 28);
        move(path, x + uw + hw + 12, 11, w - (x + uw + hw + 12) - 12, 26);
        int bottom = mode == FileMode::Folder ? h - 54 : h - 120;
        move(list, 12, 46, w - 24, bottom - 46);
        int y = bottom + 8;
        if (mode != FileMode::Folder) {
            int lw = std::max(90, nameLabel->preferredWidth());
            move(nameLabel, 12, y + 4, lw, 20);
            move(name, 12 + lw + 6, y, w - lw - 30, 26);
            y += 32;
            move(filterBox, 12 + lw + 6, y, w - lw - 30, 26);
            y += 34;
        }
        int hw2 = hidden->preferredWidth();
        move(hidden, 12, h - 42, hw2, 24);
        move(status, 20 + hw2, h - 42, w - hw2 - 240, 24);
        int bw = std::max(90, ok->preferredWidth());
        move(cancel, w - 12 - 90, h - 44, 90, 30);
        move(ok, w - 12 - 90 - 8 - bw, h - 44, bw, 30);
    };
    d.onLayout();
    refresh();
    if (mode == FileMode::Folder) list->setFocus();
    else name->setFocus();
    d.exec();
    return result;
}
}  // namespace

std::optional<std::string> openFile(Window* owner, const std::vector<FileFilter>& filters) {
    return fileDialog(owner, FileMode::Open, filters, "", T("Open..."), "");
}

std::optional<std::string> saveFile(Window* owner, const std::vector<FileFilter>& filters, const std::string& defExt,
                                    const std::string& englishTitle) {
    return fileDialog(owner, FileMode::Save, filters, defExt, T(englishTitle.empty() ? "Save As..." : englishTitle), "");
}

std::optional<std::string> browseFolder(Window* owner, const std::string& initial) {
    return fileDialog(owner, FileMode::Folder, {}, "", T("Select Folder"), initial);
}

// ------------------------------------------------------------------ viewport overlays
void drawLocationReadout(Painter& p, int viewWidth, const std::string& text) {
    if (text.empty()) return;
    FontSpec f = uiFont(-1);
    int tw = Painter::measure(text, f), th = Painter::metrics(f).lineHeight;
    Rect r(viewWidth - tw - 20, 6, tw + 14, th + 6);
    p.fillBlend(r, 0x000000, 120);
    p.textIn(r, text, 0xE8F0E8, f, AlignCenter, false);
}

void drawSelectionBox(Painter& p, const int r[4]) {
    Rect box(r[0], r[1], r[2] - r[0], r[3] - r[1]);
    p.fillBlend(box, 0xFF8C1A, 40);
    p.polyline({{r[0], r[1]}, {r[2], r[1]}, {r[2], r[3]}, {r[0], r[3]}, {r[0], r[1]}}, 0xFF8C1A, 1, true);
}

// ------------------------------------------------------------------ modeless windows
namespace {
std::vector<std::unique_ptr<Window>>& modeless() {
    static std::vector<std::unique_ptr<Window>> v;
    return v;
}
}  // namespace

void keepModeless(Window* w) {
    modeless().emplace_back(w);
    // Free closed windows on the next loop iteration (never from inside their own callbacks).
    w->canClose = [w] {
        w->close();
        Application::instance().post([w] {
            auto& v = modeless();
            v.erase(std::remove_if(v.begin(), v.end(), [w](const std::unique_ptr<Window>& p) { return p.get() == w; }), v.end());
        });
        return false;
    };
}

void destroyModelessWindows() { modeless().clear(); }

}  // namespace ui
}  // namespace haba
