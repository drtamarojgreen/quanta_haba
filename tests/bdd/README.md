# Behaviour-driven tests (native C++)

Gherkin feature files describe the editor's behaviour in plain language. A small runner written
in C++17 executes them against the real code, with no external libraries (no Cucumber, no test
framework, no GUI toolkit; the editor's own toolkit runs on its headless backend).

```bash
make test-bdd                                  # standalone build with just g++ (tests/bdd/Makefile)
make test-bdd ARGS="--tags @modeling"          # only scenarios tagged @modeling
ctest -R BddTests                              # part of the CMake test suite (src/c/build)
src/c/build/bdd_tests --name "Box selection"   # scenarios whose name contains the text
src/c/build/bdd_tests --dry-run                # check that every step has a definition
```

Options: `--tags @a,@b` (include), `--exclude-tags @x`, `--name text`, `--dry-run`, `--quiet`,
followed by optional `.feature` files or directories (default: `tests/bdd/features`). The exit
status is non-zero when a scenario fails, a step is undefined or ambiguous, or nothing ran.

| Feature | Tags | Drives |
|---------|------|--------|
| `haba_documents.feature` | @parser | `HabaParser` (layers, build/parse and JSON round trips, 40,000-line documents), HTML export |
| `script_analysis.feature` | @parser | `findSymbols` / `findTodos` (outline and TODO panels) |
| `graphics_documents.feature` | @graphics | `.habab` save/load for every kind, objects, keys, signature, damaged files, undo/redo |
| `animation.feature` | @graphics @animation | keyframe interpolation, timeline playback with and without looping, range validation |
| `modeling_3d.feature` | @editor @modeling | `Viewport3D`: click/Ctrl+click/box selection, group move, duplicate/delete, right-click item menu vs right-drag orbit, grid location readout, sculpt stroke undo |
| `drawing_2d.feature` | @editor @drawing | `Canvas2DEditor`: drawing tools, Shift+click and box selection, nudge/delete, locked layers, right-click, location readout |
| `settings_and_languages.feature` | @settings | translations in five languages, placeholders, shared settings file, fallbacks, theme roles |
| `help.feature` | @help | help topics: the same topics in five languages, menu labels matching the menus, the shortcut list, search, English fallback |
| `menus_keyboard.feature` | @ui | toolkit menu bar: F10, Tab/Shift+Tab, Enter, Alt+letter, Escape (headless) |
| `config_profiles.feature` | @config @regression | OAuth profile storage with values that need JSON escaping |

## Writing steps

Step definitions live in `steps/*.cpp`:

```cpp
BDD_STEP("I drag a box from {int},{int} to {int},{int}", [](bdd::Context& ctx, const bdd::Args& a) {
    World3D& w = w3(ctx);                       // per-scenario state: ctx.set<T>/ctx.get<T>
    w.view->mouseDown(MouseButton::Left, a.i(0), a.i(1), Mods());
    ...
    bdd::expectEq(w.view->selection().size(), size_t(2), "selected objects");
});
```

- **Patterns:** use Cucumber expressions (`{int}`, `{float}`, `{string}` with `\"` escapes, `{word}`, `{}`), or a
  regular expression starting with `^`. `Given`, `When`, `Then`, `And` and `But` all share one registry. A step text
  that matches two definitions is reported as ambiguous.
- **Step data:** `ctx.docString()` returns the `"""` block, and `ctx.table()`/`ctx.rows()` return data tables.
  Scenario Outlines substitute `<placeholders>` everywhere, including tables and doc strings.
- **Cleanup:** `ctx.onCleanup(fn)` runs when the scenario ends, even after a failure. `steps::scratchDir()` gives a
  temporary directory that is removed afterwards.
- **Undefined steps:** the runner prints a ready-to-paste `BDD_STEP` snippet.
