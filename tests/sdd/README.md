# Sorrel SDD cards

SDD (specification-driven development, Sorrel: Standardizing of Resilient and Reliable Equipment
Learning) keeps **facts** about the system separate from the **cards** that observe it.

- `facts/*.facts` declare what is expected, one `Is <key> = <value>` per line. Known gaps are
  facts too (e.g. `Is cpp_cli_flag_to_json_present = false`, with a comment explaining why).
- `cards/*.cpp` are small programs, annotated `@Card` / `@Is` / `@Results`. Each one observes the code, by running it
  or by reading the sources, and reports every observation with `Card::result(key, observed)`.
- **Pass rule:** a card passes when every observation equals its fact; keys without a fact must be `true`.
  Numeric evidence (`Card::measure`) is printed and recorded but never compared.
- **Evidence:** each card appends its evidence to `tests/sdd/checkouts/<name>.checkout`, which is regenerated on
  every run.

```bash
make test-sdd                                   # build and run every card (exit status: failed cards)
make -C tests/sdd test CARD=HababFormatClass    # one card
SDD_PACKAGING=1 make -C tests/sdd test          # also the packaging audit (after `make package`)
```

`BIN_DIR=...` (Makefile) and `SDD_BIN_DIR=...` (`run_cards.sh`) build and run the cards in another directory;
`scripts/coverage.sh` uses them for an instrumented copy, leaving `tests/sdd/bin` alone.

Cards link a support library built from the project's own sources (`tests/sdd/Makefile`): the
parser, core, engine, editor core and the headless widget toolkit. Nothing outside the C++17
standard library is required. Cards run from a scratch directory and find the repository with
`SORREL_REPO_ROOT` (set by `run_cards.sh`) or by walking up to `src/c/CMakeLists.txt`.

| Card | Facts | Observes |
|------|-------|----------|
| HabaParserClass, ParserRobustnessClass | parser_parity, parser_robustness | parsing, JSON round trip, 40,000-line documents, unclosed layers, HTML pass-through |
| ScriptAnalyzerClass, PythonScriptAnalyzerParity | script_analyzer, parity | outline symbols and TODOs in both editors |
| ConfigManagerClass | config_manager | OAuth profile CRUD with values that need JSON escaping |
| EditorLogicParity, PythonEditorLogicParity | editor_logic_parity | toggle comment, include guards, Python main-guard check |
| Cli/DeepCli/PythonCli*/DeepPythonCli* | cli_parity | CLI flags of both implementations |
| Gui/DeepGui/PythonGui*/DeepPythonGui* | gui_parity | presentation panels and menus in the Win32, native and Python editors |
| DeepPythonParserEvaluation, PythonHabaParserParity | parser_parity, python_haba_parser | Python parser contract |
| HababFormatClass | habab_format | `.habab` signature, round trip, CRC corruption and truncation detection, all document kinds |
| GraphicsEngineClass | graphics_engine | threads, viewport render, multi-selection highlight, deterministic ray tracing, vector render, argument validation |
| SelectionBehaviourClass | selection | 3D/2D multi-selection, box select, group move/delete, item-menu requests, grid readout |
| I18nCatalogClass | i18n | identical message ids in every catalog, placeholders, runtime translation, settings round trip |
| ThemeParityClass | theme_parity | every colour of `src/p/themes.py` equals the generated C++ table |
| InstallerContractClass | installer | C++ editor by default, Python opt-in, no Wine, no third-party GUI toolkit, uninstall and dry run |
| UiToolkitClass | ui_toolkit | headless toolkit: menu keyboard navigation, Tab between menus, multi-select lists, text undo |
| PackagingAuditClass | packaging | release archive contents (opt-in) |
