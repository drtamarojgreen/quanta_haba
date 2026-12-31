# Test coverage

How much of the source code the automated tests run. Regenerate with `make coverage` (or
`scripts/coverage.sh [--skip-cpp|--skip-python]`). The numbers below are the snapshot of 2026-12-31 on Linux/X11
(GCC 13, Python 3.12, Node.js 22), with a display available for the X11 tests.

## How it is measured

* **C++:** `scripts/coverage.sh` builds an instrumented copy of `src/c` in `build/coverage/cpp-build`
  (`-DHABA_COVERAGE=ON`, Debug, gcov). It also rebuilds instrumented SDD cards in `build/coverage/sdd-bin`. It runs
  each suite with its counters reset, so every suite gets its own figures, and gcovr merges them into the combined
  report. Test sources are excluded. Every compiled file counts, including files no test runs (shown as 0%).
* **The "C++ unit tests" suite** is everything in CTest except the BDD runner:
  * `HabaParserTest` (parser, script analyzer, HTML, CLI editor, string utilities);
  * `GraphicsTests` (engine and C API);
  * `AppTests` (editor core);
  * `NetworkTests` (OAuth client);
  * `UiTests` (the native editor headless, with its dialogs and widgets);
  * `X11Tests` (the X11 backend; passes without running anything if there is no display);
  * `CliTools` (every command of `habab-tool`, `haba-converter`, `sorrel` and `cli_editor`);
  * the `habab-tool` smoke tests.
* **Python:** coverage.py with branch measurement over `src/p`, running `tests/p` and the root-level `tests/test_*.py`.
  Test files in `src/p` are excluded. The Python tests call the instrumented engine library (`HABAGFX_LIB`), so they
  also count in the C++ figures.
* **Reports** (generated, git-ignored): `build/coverage/summary.md`, `build/coverage/cpp/index.html` (line and branch
  detail for each file) and `build/coverage/python/index.html`. The Python HTML headline combines statements and
  branches; the tables below list them separately.
* Only the Linux build is measured. The Win32 editor (`src/c/editor/win32`, `gui_editor.cpp`) and the Cocoa backend are
  not compiled here. The Win32 build's own tests run under Wine (`make test-win`) without coverage.

## Before and after (C++ unit tests)

| | Before | After |
|---|---:|---:|
| Lines | 64.7% (7198/11121) | **90.5% (10234/11305)** |
| Functions | 62.8% (1017/1619) | **87.6% (1445/1650)** |
| Branches | 46.6% (7351/15768) | **69.6% (11158/16027)** |

The largest gains came from files that were at 0%:
* `MainWindow.cpp`, the native editor's menus and commands: now 95%;
* `OAuthClient.cpp`: now 90%;
* `X11Platform.cpp`: now 84%;
* the Sorrel CLI and `haba-converter`: now 100% and 93%.

`cli_editor.cpp` went from 10% to 97%.

## Results

## C++ (`src/c`, gcov)

73 instrumented source files (Linux build: the Win32 and Cocoa sources are not compiled here).

| Suite | Lines | Functions | Branches |
|---|---:|---:|---:|
| C++ unit tests (CTest) | 90.5% (10234/11305) | 87.6% (1445/1650) | 69.6% (11158/16027) |
| BDD scenarios | 31.3% (3535/11305) | 33.6% (554/1650) | 19.8% (3167/16027) |
| SDD cards | 32.6% (3684/11305) | 33.6% (555/1650) | 19.9% (3189/16027) |
| Python tests, through the engine library | 24.1% (2728/11305) | 25.0% (412/1650) | 14.1% (2253/15973) |
| **All suites combined** | **91.3% (10320/11305)** | **87.8% (1449/1650)** | **71.0% (11384/16027)** |

### Line coverage by area

| Area | Files | unit | bdd | sdd | python | Combined |
|---|---:|---:|---:|---:|---:|---:|
| native editor views (X11/Cocoa UI) (`editor/native/`) | 10 | 86.3% | 0.0% | 0.0% | 0.0% | **86.3% (2297/2663)** |
| editor logic (`editor/`) | 2 | 96.0% | 0.0% | 8.9% | 0.0% | **96.0% (216/225)** |
| graphics engine (`graphics/`) | 22 | 94.3% | 48.4% | 55.6% | 79.2% | **94.4% (3251/3445)** |
| editor core (app) (`app/`) | 17 | 92.3% | 57.3% | 44.4% | 0.0% | **92.8% (1649/1777)** |
| toolkit backends (`ui/platform/`) | 4 | 84.8% | 5.9% | 5.9% | 0.0% | **84.8% (490/578)** |
| toolkit widgets (`ui/`) | 8 | 92.8% | 27.0% | 32.6% | 0.0% | **92.8% (1554/1675)** |
| parser (`parser/`) | 2 | 60.8% | 92.6% | 98.3% | 0.0% | **98.3% (173/176)** |
| core (`core/`) | 4 | 84.7% | 56.6% | 60.8% | 0.0% | **87.5% (252/288)** |
| network (OAuth) (`network/`) | 1 | 90.1% | 0.0% | 0.0% | 0.0% | **90.1% (346/384)** |
| HTML export (`export/`) | 2 | 96.9% | 53.8% | 50.8% | 0.0% | **96.9% (63/65)** |
| Sorrel CLI (`sorrel/`) | 1 | 100.0% | 0.0% | 0.0% | 0.0% | **100.0% (29/29)** |

### Least covered C++ files (40+ lines, combined)

| File | Lines | Uncovered lines |
|---|---:|---:|
| `graphics/Sculpt.cpp` | 63.3% (50/79) | 29 |
| `editor/native/Editor2DView.cpp` | 64.2% (256/399) | 143 |
| `graphics/Document.cpp` | 69.9% (130/186) | 56 |
| `editor/native/Editor3DView.cpp` | 72.6% (315/434) | 119 |
| `app/Json.cpp` | 81.2% (112/138) | 26 |
| `ui/platform/X11Platform.cpp` | 83.9% (437/521) | 84 |
| `core/ConfigManager.cpp` | 84.9% (157/185) | 28 |
| `app/Help.cpp` | 85.9% (67/78) | 11 |
| `app/Settings.cpp` | 88.5% (46/52) | 6 |
| `ui/Painter.cpp` | 89.7% (192/214) | 22 |
| `network/OAuthClient.cpp` | 90.1% (346/384) | 38 |
| `editor/native/GraphicsCommon.cpp` | 90.2% (222/246) | 24 |

## Python (`src/p`, coverage.py)

| | Statements | Branches |
|---|---:|---:|
| **All modules** | **59.5% (3238/5441)** | **44.5% (605/1360)** |

| Module | Statements | Branches | Missing lines |
|---|---:|---:|---:|
| `editor.py` | 46.8% (502/1073) | 21.8% (61/280) | 571 |
| `graphics_editor_3d.py` | 70.4% (519/737) | 58.5% (137/234) | 218 |
| `graphics_editor_2d.py` | 69.1% (505/731) | 57.8% (134/232) | 226 |
| `habagfx.py` | 86.5% (358/414) | 60.4% (29/48) | 56 |
| `graphics_common.py` | 43.0% (167/388) | 31.2% (25/80) | 221 |
| `menu.py` | 50.2% (151/301) | 7.9% (3/38) | 150 |
| `oauth_client.py` | 16.1% (37/230) | 0.0% (0/56) | 193 |
| `timeline_widget.py` | 64.9% (124/191) | 42.1% (16/38) | 67 |
| `help_window.py` | 95.4% (146/153) | 86.1% (31/36) | 7 |
| `search.py` | 0.0% (0/137) | 0.0% (0/66) | 137 |
| `script_runner.py` | 99.1% (114/115) | 88.2% (30/34) | 1 |
| `themes.py` | 96.5% (111/115) | 95.7% (44/46) | 4 |
| `display.py` | 0.0% (0/89) | 0.0% (0/2) | 89 |
| `settings_dialog.py` | 97.5% (79/81) | 50.0% (1/2) | 2 |
| `html_exporter.py` | 87.7% (64/73) | 65.0% (13/20) | 9 |
| `cli_runner.py` | 72.2% (52/72) | 70.0% (14/20) | 20 |
| `haba_parser.py` | 64.8% (46/71) | 65.0% (13/20) | 25 |
| `external_model_client.py` | 0.0% (0/68) | 0.0% (0/6) | 68 |
| `components.py` | 98.3% (58/59) | 88.9% (16/18) | 1 |
| `new_file_dialog.py` | 85.5% (47/55) | 100.0% (4/4) | 8 |
| `settings.py` | 96.1% (49/51) | 50.0% (1/2) | 2 |
| `config_manager.py` | 46.8% (22/47) | 37.5% (3/8) | 25 |
| `imports.py` | 0.0% (0/47) | 0.0% (0/26) | 47 |
| `i18n.py` | 88.1% (37/42) | 90.0% (9/10) | 5 |
| `linter.py` | 100.0% (36/36) | 95.5% (21/22) | 0 |
| `workspace_manager.py` | 38.9% (14/36) | 0.0% (0/6) | 22 |
| `files.py` | 0.0% (0/29) | 0.0% (0/6) | 29 |

## Reading the numbers

* **Well covered:**
  * the parser (98%), the HTML export (97%) and the graphics engine (94%);
  * the editor core in `app/` (93%) and the widget toolkit (93%);
  * the OAuth client (90%) and the native editor views (86%).
* **Remaining C++ gaps:**
  * *`Editor2DView.cpp` / `Editor3DView.cpp` (64% / 73%):* the side panels' less common buttons and the right-click
    menu items. Their controllers underneath (`Canvas2DEditor`, `Viewport3D`) are at 90%+.
  * *`Sculpt.cpp` (63%):* some brushes (pinch, crease, flatten) are only exercised through the UI.
  * *`Document.cpp` (70%):* property paths for rarely animated properties.
  * *`X11Platform.cpp` (84%):* the input method and incremental (INCR) clipboard transfers.
  * *The BDD and SDD suites* are written for behaviour and facts, not coverage. They add little on top of the unit
    tests, but each scenario or fact documents one requirement.
* **Python (59.5% of statements, 44.5% of branches):**
  * *`editor.py` (47%):* the largest gap. Mostly the Quanta demo window, the OAuth configuration dialog and the LLM
    flows, which need a model or a provider.
  * *At 0%:* `display.py` and `search.py` are not used by the editor. `imports.py`, `files.py` and
    `external_model_client.py` have no tests yet.
* **Every test passes:** `tests/p` 152/152, `tests/*.py` 5/5, CTest 11/11, BDD 78/78, SDD 25/25, Windows (Wine) 6/6.
