![QuantaHaba Logo](docs/images/logo.jpg)

QuantaHaba 🌱

QuantaHaba is a Velo-integrated, LLM-powered design editor that blends structured authoring with practical developer tooling. It edits structured presentations (`.haba`), large text documents, and 2D, 3D and animation documents (`.habab`). What is new: [CHANGELOG.md](CHANGELOG.md).

This repository ships:
- **The Haba Editor in C++:** the default editor, native on Windows, Linux and macOS.
- **A Python/Tk editor** with the same features, except the context editor.
- **The context editor** (C++ editor): large text documents edited as a graph of pages stored in TissDB.
- **`habagfx`:** a multithreaded C++ graphics engine shared by both editors.
- **C++ command-line tools:** parser, converter and `habab-tool`.
- **Test suites** across C++, Python, and SDD-style flows (Sorrel: Standardizing of Resilient and Reliable Equipment Learning).

## Demo Video

[![Watch the video](https://img.youtube.com/vi/3Mglddunz5s/0.jpg)](https://www.youtube.com/watch?v=3Mglddunz5s)

## Interactive Demo

To help you get started with QuantaHaba quickly, a fully configured interactive demo file (`demo.haba`) is included in the root directory. This demo highlights the core features of the editor:
- **Multi-layered Structure**: Demonstrates `<content_layer>`, `<presentation_layer>` (styles mapped to containers by order), `<script_layer>` (JS execution), and `<to_do>` layer.
- **WYSIWYG Preview**: Live rendering with styles like `color` and `font-size`.
- **Developer Panels**: Populates the symbol outline, TODO explorer, and linting panels.

### Running the Demo

After installing (see [Installation](#installation)), open the demo with the C++ editor:

```bash
haba-editor demo.haba                       # installed C++ editor
src/c/build/gui_editor demo.haba            # or straight from a build tree (make build-cpp)
python3 src/p/editor.py demo.haba           # the Python editor
```

Here is the C++ editor with the loaded `demo.haba` file: the raw document on the left, the live styled preview
on the right, and the script layer below.

![The Haba Editor showing demo.haba: raw text, live WYSIWYG preview and script layer](docs/images/demo_screenshot.png)

## Installation

The installers work from a source checkout. By default they build and install the **C++ Haba Editor**
(`haba-editor`) with the `habab-tool` / `haba-converter` command-line tools, and register `.haba` / `.habad` / `.habab` files
with the desktop. The Python/Tk editor is optional (`--with-python` / `-WithPython`). Re-running an installer
upgrades in place.

**Linux / BSD / macOS**: requires CMake 3.16+ and a C++17 compiler. On Linux the editor also needs the X11, Xext,
FreeType and fontconfig development files. On macOS it uses Cocoa, which comes with the system (install the Xcode
command line tools). No Wine or third-party GUI library is involved.

```bash
scripts/install.sh                 # per user: ~/.local/bin/haba-editor, habab-tool, haba-converter
scripts/install.sh --with-tissdb   # also build TissDB for the context editor now (otherwise the editor asks)
scripts/install.sh --with-python   # also install the Python editor as haba-editor-py (needs Python 3.8+ with Tk)
sudo scripts/install.sh --system   # system-wide under /usr/local
scripts/install.sh --install-deps  # also offer to install missing packages (apt/dnf/pacman/zypper/pkg/brew)
scripts/install.sh --uninstall     # remove it again (settings in ~/.quanta_haba are kept)
```

Debian/Ubuntu build dependencies: `sudo apt-get install cmake g++ make pkg-config libx11-dev libxext-dev libfreetype-dev libfontconfig-dev`
(`--install-deps` finds the right names for Fedora, Arch, openSUSE and FreeBSD).

On Linux the installer adds a menu entry and MIME types. On macOS it creates `~/Applications/Haba Editor.app`. `make install` /
`make uninstall` are shortcuts for the per-user install. Run `scripts/install.sh --help` for all options, including
`--dry-run`, `--prefix` and `--no-desktop`.

**Windows** (no administrator rights needed):

```bat
scripts\install.cmd                :: installs to %LOCALAPPDATA%\Programs\QuantaHaba
scripts\install.cmd -WithPython    :: also install the Python editor (haba-editor-py.cmd)
scripts\install.cmd -AddToPath     :: also put habab-tool / gui_editor on your PATH
scripts\install.cmd -Uninstall
```

This installs the C++ Haba Editor (`gui_editor.exe`), `habab-tool.exe` and `haba-converter.exe`. With `-WithPython`
it also installs the Python editor (needs Python 3.8+ with Tk). It adds Start-menu shortcuts and per-user `.haba` /
`.habad` / `.habab` associations. The binaries come from `src\c\build-win` (`make build-win`), or are built with CMake
(Visual Studio or MinGW-w64) when none are found. See `Get-Help scripts\install.ps1` for all options (`-Prefix`,
`-BuildDir`, `-WithPython`, `-DryRun`, ...).

## 2D / 3D Graphics, Sculpting, Rendering & Animation

The Haba editor now also authors graphics. **File ▸ New…** asks which kind of document to create:

| Choice | Saved as | Workspace |
|--------|----------|-----------|
| Presentation | `.haba` (text) or `.habad` (binary) | The original presentation editor (also available via **View ▸ Presentation Editor**) |
| 2D Graphics | `.habab` (binary) | Vector drawing: layers, rectangles, ellipses, lines, freehand pen, polygons |
| 3D Model | `.habab` | Modeling, sculpting (Draw, Inflate, Smooth, Flatten, Pinch, Grab, Crease) and rendering |
| 2D Animation | `.habab` | Keyframed 2D animation with onion skinning |
| 3D Animation | `.habab` | Keyframed 3D animation with ray-traced frame export |
| Large Text Document | `.habad` (binary) or `.txt` | The [context editor](#context-editor-large-text-documents) (C++ editor only) |

![2D animation workspace: three selected shapes at frame 30 with onion skins, the side panels and the timeline](docs/images/editor_2d_animation.png)

All geometry, sculpting, rendering and animation work runs in **libhabagfx**, a multithreaded C++17 engine
(`src/c/graphics`). It has a tile-based rasterizer for the interactive viewport, a BVH ray tracer for final
renders, an anti-aliased 2D rasterizer, and a keyframe evaluator. The Tk editor calls it through `src/p/habagfx.py` (ctypes).
The integration tools (LLM Assistant, External Models, Run Script, HTML export, Git under **Tools**) remain
available in every workspace. For 3D pipelines the engine adds OBJ import/export and the `habab-tool` CLI:

```bash
make build-cpp                                   # builds libhabagfx, habab-tool and the tests
python3 src/p/editor.py scene.habab              # open a graphics document directly
src/c/build/habab-tool new anim3d demo.habab --demo
src/c/build/habab-tool info demo.habab
src/c/build/habab-tool render demo.habab out.png --raytrace --samples 16 --frame 24
src/c/build/habab-tool render-seq demo.habab frames/ --width 640 --height 360
src/c/build/habab-tool export-obj demo.habab demo.obj
```

### Selecting, right-click menus and the location readout

To regenerate the screenshots in this README from a build, run `scripts/capture_screenshots.sh src/c/build` (needs an
X display, `xdotool` and ImageMagick; the pictures of the context editor also need TissDB).

The C++ editor (on all platforms) and the Python editor behave the same way:

- **Selecting several objects:**
  - **3D:** Shift/Ctrl+click adds or removes objects. Dragging on empty space draws a box that selects every object
    whose origin lies inside it; hold Shift or Ctrl to add to the current selection.
  - **2D (Select tool):** Shift/Ctrl+click adds or removes shapes. Dragging on empty canvas selects every shape the box
    touches; hold Ctrl to add.
  - **Both:** Ctrl+A selects everything, and the outliner accepts Ctrl/Shift+click.
  - **What applies to the selection:** delete, duplicate, drag-move, nudge, hide, material/style, subdivide, smooth,
    raise/lower and keyframes act on the whole selection. Transform fields move every selected item by the same
    amount.
- **Right click** opens a menu for the item under the cursor, which is selected first if it wasn't already. On empty
  space it opens a scene menu (*Add Object*, *Select All*, *Frame All*). In sculpt mode it shows the brushes. The 3D
  outliner and the 2D layer list have menus too. Right-*drag* still orbits (3D) or pans (2D).
![3D workspace: the whole scene box-selected, the right-click item menu, and the grid location readout in the top-right corner](docs/images/editor_3d.png)

- **Location readout:** the top-right corner of the viewport shows the position under the cursor. In 3D that is the
  ground-grid coordinates (X, Z); in 2D it is the canvas position in pixels.

### C++ editor (Windows, Linux, macOS)

The C++ GUI editor is the default editor. It has the features of the Python editor, and the context editor:

- **File ▸ New…** prompt for the six document kinds, with the presentation editor, the context editor and the graphics editors as switchable workspaces.
- **Graphics:** 3D modeling, sculpting and animation, 2D drawing and animation, a timeline with onion skins, ray-traced rendering and OBJ import/export.
- **Settings:** live colour themes and languages.
- **Existing tools kept:** the live WYSIWYG preview, symbol/TODO panels, model demo, External Models profiles, macros, Find, HTML export and the Git tools.

It shares `~/.quanta_haba/settings.json` and the translation catalogs in `src/p/locales/` with the Python editor.
There are two front ends over one toolkit-independent core (`src/c/app/`: settings, themes, i18n and the
3D/2D/timeline controllers, unit-tested on every platform):

- **Windows:** native Win32 (`src/c/editor/gui_editor.cpp`, `src/c/editor/win32/`).
- **Linux/BSD and macOS:** the editor's own small widget toolkit (`src/c/ui/`). It software-renders every widget
  into a framebuffer and has thin backends written directly against the OS: Xlib + MIT-SHM with FreeType /
  fontconfig text on X11 (`ui/platform/X11Platform.cpp`), and AppKit + CoreText on macOS
  (`ui/platform/CocoaPlatform.mm`). The editor views live in `src/c/editor/native/`. A headless backend runs the
  toolkit and views in the unit tests (`ctest -R UiTests`).

```bash
make build-cpp && src/c/build/gui_editor demo.haba   # Linux/macOS: the native editor
make build-win    # cross-compile gui_editor.exe, habab-tool.exe, libhabagfx.dll (and tissdb.exe) with MinGW-w64
make test-win     # run the Windows test binaries under Wine (testing only; the Linux editor does not use Wine)
```

On Windows you can also build natively with CMake (Visual Studio or MinGW). If the X11/FreeType/fontconfig headers are
missing on Linux, CMake warns and builds `gui_editor` as a stub that explains what to install.

> **macOS status:** the Cocoa backend has been written but not yet compiled or run on a Mac. The Linux (X11) and
> Windows editors have been built and exercised. Please report build problems on macOS.

### Keyboard access to the menus

All editors can be driven from the keyboard:
- **Opening a menu:** F10 (or Alt) opens the menu bar. In the C++ editor on Linux/macOS, Tab also reaches the menu
  bar, and Alt+*first letter* opens a menu directly.
- **Inside a menu:** Tab / Shift+Tab (like → / ←) move to the next or previous menu, ↑/↓ choose an item, Enter runs it,
  and Esc closes the menu. In the C++ editor the first Esc returns to the menu bar, and a second Esc returns the focus
  to where you were.
- **Python editor:** Tab navigation works on Linux, where Tk draws the menus itself. On Windows and macOS Tk uses
  native menus that scripts cannot intercept.

### Help

**Help ▸ Help Contents… (F1)** opens a help window in every editor. It has a topic list, a search field (it finds
topics containing every word you type) and the topic text. The topics cover getting started, the presentation
editor, the context editor, 3D modeling and sculpting, 2D drawing, selection and item menus, animation, rendering and export, keyboard
shortcuts, the LLM assistant and Git, and themes and languages. **Help ▸ Keyboard Shortcuts** opens the window at the
shortcut list, and **Graphics Guide** opens it at 3D modeling. The window stays open while you work; pressing F1 again
brings it back.

The help follows the interface language. Its text lives in `src/p/help/<code>.json`, shared by all three editors and
installed next to the translation catalogs. Each file holds a list of topics (`id`, `title`, `body`; body lines starting
with `## ` are subheadings). Topics missing from a translation are shown in English. Every language must keep the
same topic ids in the same order; the app, BDD, SDD and Python tests check this.

### Context editor: large text documents

![The context editor in the middle of a 10 MB document, with the page graph on the right](docs/images/editor_context.png)

**File ▸ Open in Context Editor… (Ctrl+Shift+O)**, **View ▸ Context Editor** or `haba-editor --context notes.txt` edits
text of any size. It is part of the C++ editor on Windows, Linux and macOS.

- **Pages as a graph:** the document is stored page by page in [TissDB](https://github.com/drtamarojgreen/quanta_tissu).
  Only the current page and its nearest neighbours are in the editor's memory.
- **Graph panel:** the panel on the right scrolls through all pages. The nearer a page is, the larger its preview. Selecting a
  page loads it and its neighbours from TissDB.
- **Find and replace** (Ctrl+F, Ctrl+H) over the whole document, with the matching pages marked in the graph. *Replace All* is
  one undo step.
- **Spelling** with Hunspell (on Windows with the system's spelling checker), for the pages in memory only: right-click for suggestions, F7 for the next misspelling.
- **Insert and overwrite:** the Insert key or the button in the status bar switches; when overwriting, the cursor is a block.
- **Crash safe:** edits reach TissDB half a second after you stop typing and are restored when the file is opened again. The file
  itself changes only when you save.

#### Fonts and styles

The toolbar sets font, size, bold, italics and underline for the selected text, or for what you type next. `.habad` files keep them, text files cannot
([format](docs/habad_format.md)). *Save As* writes `.habad` for presentations too.

![A formatted document: the title is selected, and the toolbar shows its font, size and bold](docs/images/editor_styles.png)

| Fonts: type to find one | Dictionaries: starred ones are listed first |
|---|---|
| ![The list of installed fonts, with DejaVu Serif found by typing](docs/images/editor_fonts.png) | ![The list of spelling dictionaries with four favorites at the top](docs/images/editor_dictionaries.png) |

#### Compared with other editors

**Editing a thousand pages.** The same edits, made in the middle of a text of 999 pages in LibreOffice Writer (3.9 MB, 628,000 words):

| | Context editor | LibreOffice Writer | GNOME Text Editor |
|---|---:|---:|---:|
| Open, until loaded and idle | **0.3 s** | 20.7 s | 6.1 s |
| Type: key to screen, median (95%) | 5 ms (**6 ms**) | **4 ms** (18 ms) | 6 ms (23 ms) |
| Start a new line | **17 ms** | 362 ms | 31 ms |
| Paste a page of text | **15 ms** | 1.1 s | 25 ms |
| Undo the paste | **18 ms** | 443 ms | 220 ms |
| Replace a word everywhere (2,716 matches) | **0.9 s** | 4.5 s | 1.5 s |
| Undo the replacement | **1.1 s** | 8.3 s | 4.0 s |
| Save | 0.4 s | 0.5 s | **0.2 s** |
| Memory after all edits | **39 MB** | 362 MB | 445 MB |

Medians of 5 runs on Linux; the best value is bold. Times count until the program has finished reacting. Writer does more: it lays out real pages, and checks
the spelling of the whole document while it opens. GNOME Text Editor marked no misspellings in a text of this size. The context editor checks the pages you are on.
[How it was measured](docs/large_document_comparison.md#editing-a-thousand-pages).

**Ten megabytes**, also with GNU Emacs:

| 10 MB document (2900 pages) | Context editor | LibreOffice Writer | GNOME Text Editor | GNU Emacs |
|---|---:|---:|---:|---:|
| First page on screen | 0.12 s | 4.8 s | 2.3 s | 0.5 s |
| Typing at the start, median (95%) | 5 ms (5 ms) | 8 ms (27 ms) | 7 ms (28 ms) | 7 ms (62 ms) |
| Replace all, 6694 matches | 2.1 s | 11.2 s | 4.5 s | 0.6 s |
| Save | 0.8 s | 0.5 s | 0.5 s | 0.2 s |
| Memory | 48 MB (16 of it TissDB) | 406 MB | 263 MB | 116 MB |

Other sizes, and how it was measured: [`docs/large_document_comparison.md`](docs/large_document_comparison.md).

#### Installing TissDB

If TissDB is missing, the editor asks at start-up whether to install it from the repository on GitHub or from a local
folder (this needs `make` and `g++`, and `git` for GitHub).

![The question at start-up: install TissDB from the repository or from a local folder](docs/images/editor_install_tissdb.png)

On Windows `make build-win` builds it with the editor. A separate
[patch for TissDB](docs/tissdb_patch.md) fixes bugs in its log, indexes and `LIKE`; the editor works with and without it. Design and limits: [`docs/context_editor.md`](docs/context_editor.md).

### Performance: C++ vs Python editor

Both editors use the same multithreaded engine, so renders and exports take the same time. The C++ editor's interface
responds faster. Measured on Linux/X11 with the same documents and viewport:

| | C++ editor | Python editor |
|---|---:|---:|
| Start-up to visible window | 0.11–0.14 s | 0.65–0.93 s |
| Memory after start-up | 39–57 MiB | 84–115 MiB |
| 3D orbit, per event (5k / 328k triangles) | 11 / 54 ms | 44 / 85 ms |
| 2D pan with 800 shapes, per event | 25 ms | 37 ms |
| Preview rebuild, 126-line presentation | 3 ms | 2.4 s (on every keystroke) |

Benchmarking also found and fixed a crash on very large presentations and needless re-renders while sculpting in the
C++ editor. Details and method are in [`docs/performance_comparison.md`](docs/performance_comparison.md). To reproduce
the numbers, see [`bench/`](bench/README.md).

### Settings: colour theme & language

![The 3D animation workspace in the Dark theme with the Japanese interface](docs/images/editor_dark_ja.png)

**File ▸ Settings… (Ctrl+,)** — also under **Tools** — lets you choose:

- **Colour theme:** Greenhouse (light, the default, following `docs/style_guide.md`), Classic, Dark or High Contrast.
- **Interface language:** English, Español, Français, Deutsch or 日本語. The first-run default follows the system locale.

Changes apply immediately without restarting, and open documents (including unsaved changes) are kept. Preferences are
stored in `~/.quanta_haba/settings.json`; set `QUANTA_HABA_CONFIG_DIR` to use another directory.

To add or update a translation, wrap UI text in `tr("...")` (or `N_("...")` for strings stored in lists) in either editor and run
`python3 scripts/i18n_extract.py --update` to sync the catalogs in `src/p/locales/*.json`. Then fill in the empty
entries and check the result with `python3 scripts/i18n_extract.py --check` (a unit test enforces complete catalogs).
To add a language, add its code to `LANGUAGES` in `src/p/i18n.py`, then create `src/p/locales/<code>.json` and a
translated `src/p/help/<code>.json`.

See [docs/graphics_design_plan.md](docs/graphics_design_plan.md) for the architecture, the `.habab` binary format
specification and the controls.

## Current Available Features

### Core Editing & Parsing
- Haba document parsing for structured content, styles, and script blocks.
- Two editors with the same preview-oriented workflow:
  - the C++ Haba Editor (Win32 on Windows; its own toolkit on X11 and Cocoa elsewhere);
  - the Python/Tkinter editor.
- 2D drawing, 3D modeling and sculpting, keyframe animation and ray-traced rendering in the binary `.habab` format.
- Large text documents with fonts and styles, spelling, and find and replace in the context editor (C++ editor), saved as text or in
  the binary `.habad` format.
- Symbol outline and TODO explorer side panels.
- HTML export pipeline for parsed Haba content.
- Live colour themes and five interface languages. Menus are fully keyboard accessible (F10, Alt+letter, and Tab
  between menus).
- Built-in, searchable, translated help (Help ▸ Help Contents…, F1) with a keyboard shortcut reference.
- Multi-selection (click modifiers, box select, Ctrl+A), right-click item menus, and a cursor location readout in
  the 2D and 3D viewports.

### Script Execution & Task Extraction
- JavaScript execution of the `.haba` script layer (Tools ▸ Run Script, `cli_runner.py`) with Node.js, Bun or Deno
  from the PATH (`QUANTA_HABA_JS` picks one). No browser or browser driver is needed. The script sees `window`, a
  minimal `document` whose body is the content layer, `alert` and timers. Without a runtime, Run Script reports
  how to install one.
- Console log capture and extraction of actionable TODO/FIXME items.
- JavaScript error capture with stack traces surfaced as tasks.
- Python script execution helper with timeout and stderr-based failure reporting.

### AI / Model Workflow
- Local model integration path for Quanta Tissu (when package + weights are available).
- External model client fallback path when authenticated.
- Stubbed-response fallback mode when no model backend is available.
- Prompt/task loop that converts `TODO:` items to `DONE:` while logging work products.

### Configuration & OAuth Support
- OAuth sign-in (authorization code with PKCE and state, token refresh) for the LLM Assistant in both editors. The
  browser returns to a local callback on the port in the profile's `redirect_uri`, and only this machine can reach it.
  The C++ editor uses WinHTTP on Windows. On Linux and macOS it has its own small HTTP client with no TLS library,
  so it reaches `http://` endpoints such as local model servers. `https://` providers need the Python editor there.
- Local profile/config persistence in `~/.quanta_haba/oauth_configs.json`.
- Save/load/delete configuration profiles through a dedicated config manager.

### Developer Tooling
- C++ `haba-converter` command-line workflow for `.haba` → `.html` conversion.
- `habab-tool` CLI for creating, inspecting, rendering and exporting `.habab` documents.
- C++ test binaries under `tests/c/`:
  - parser, config and script analyzer;
  - the graphics engine;
  - the editor core;
  - the editor UI, run headlessly.
- C++ vs Python editor benchmarks under `bench/`.
- Python unit-style tests for parser, editor, script runner, CLI runner, linter, and components.
- SDD card/fact harness under `tests/sdd/` (25 fact-grounded cards) and native C++ BDD scenarios under `tests/bdd/`.

## GitHub Workflow Features

QuantaHaba is organized for GitHub-native collaboration and delivery:
- Pull-request based development with reviewable docs/code changes.
- Multi-language test structure (`tests/p`, `tests/c`, `tests/bdd` and `tests/sdd`) suitable for CI matrix jobs.
- Documentation-first architecture decisions in `docs/` for issue/PR traceability.
- Modular source layout (`src/p`, `src/c`) that supports incremental feature branches and milestone planning.

## Developer Tools

### Haba C++ CLI Tool

The `haba-converter` is a command-line utility for converting `.haba` files into standard `.html` files.

**Usage:**
```bash
./haba-converter /path/to/your/file.haba
```

### Building and Testing the C++ Editor

```bash
cd src/c
mkdir -p build
cd build
cmake ..
cmake --build .
ctest                       # parser, engine, editor core and headless UI tests
./gui_editor ../../../demo.haba
```

On Linux, building the editor needs the X11, Xext, FreeType and fontconfig development packages (see
[Installation](#installation)). Without them, `gui_editor` is built as a stub that lists what to install. For Windows,
cross-compile with `make build-win` or build natively with CMake.

### Running the Python Editor

```bash
python3 src/p/editor.py
```

### Behaviour-driven (BDD) and specification-driven (SDD) tests

```bash
make test-bdd     # Gherkin scenarios in tests/bdd/features, run by a native C++ runner (also: ctest -R BddTests)
make test-sdd     # Sorrel SDD cards: observations checked against tests/sdd/facts
```

Neither needs anything beyond a C++17 compiler: the BDD runner and the SDD cards use the standard library
and the project's own sources. The toolkit runs on its headless backend, so no display is needed. See
[`tests/bdd/README.md`](tests/bdd/README.md) and [`tests/sdd/README.md`](tests/sdd/README.md).

### Running Python Tests

```bash
python3 -m unittest discover -s tests/p
```

The graphics tests (`tests/p/test_habagfx.py`, `tests/p/test_graphics_editors.py`) need the C++ engine built
(`make build-cpp`); the editor UI tests also need a display. They are skipped otherwise.
The Run Script tests use Node.js (or Bun or Deno) when one is installed, and are skipped otherwise.

### Test coverage

```bash
make coverage     # C++ unit, BDD, SDD and Python suites, instrumented: build/coverage/summary.md + HTML reports
```

Current figures: the C++ unit tests cover 90.7% of lines and 88.5% of functions; all suites
together cover 91.3%. The Python tests cover 59.5% of statements. Per-suite and per-area tables, a before/after
comparison and the remaining gaps are in [`docs/test_coverage.md`](docs/test_coverage.md). The first run installs `coverage`, `gcovr` and the Python editor's
dependencies into `build/coverage/venv`.

## Philosophy

QuantaHaba is built on a simple belief: creativity grows fastest when people feel safe to explore.

A greenhouse does not force growth—it creates the conditions for growth. QuantaHaba follows the same model for builders:
- **Safe experimentation**: You can iterate rapidly without losing structure.
- **Clear thinking over chaos**: Ideas move from rough sparks to intentional systems.
- **Human + AI partnership**: AI accelerates drafts; humans keep purpose, taste, and judgment.
- **Practical shipping mindset**: Inspiration is only complete when it becomes something real and usable.

We do not want tooling that is merely impressive—we want tooling that helps people make meaningful things, repeatedly, with confidence.

If design tools are usually a canvas, QuantaHaba aims to be a habitat: alive, adaptive, and focused on helping your best ideas take root.

## Future Enhancements

### Product Vision
- LLM-driven layout generation from natural-language prompts.
- Rich interactive plugin integrations (quiz, journaling, events, and community widgets).
- Collaborative editing with shared workspaces.
- Import/export bridges across Wix, Figma, and GitHub.

### UX and Design System Ideas
- “Bloom Mode” to generate theme palettes and typography from a single concept word.
- Guided “Haba Quests” for progressive learning and onboarding.
- Expanded component/template gallery with one-click insertion.

### Platform and Ecosystem
- Plugin marketplace for sharing and remixing QuantaHaba creations.
- Stronger CI automation and release packaging workflows.
- Deeper test hardening around parser contracts and SDD failure modes.

## Quick Start

1. Install the editor: `scripts/install.sh` on Linux/macOS, or `scripts\install.cmd` on Windows. Add
   `--with-python` / `-WithPython` for the Python editor.
2. Start it with `haba-editor demo.haba` (or from the menu). Use **File ▸ New…** to create a presentation, 2D, 3D,
   animation or large text document.
3. Run the tests: `make test-cpp` and `make test-p`.
