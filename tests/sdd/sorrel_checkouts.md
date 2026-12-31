# Sorrel Checkouts - Packaging Haba

## Numeric Evidence Ledger
Source: tests/sdd/facts/packaging.facts

| Observation Key | Numeric Value |
|-----------------|---------------|
| discovered_file_count | 528 |
| discovered_dir_count | 211 |
| headless_logic_tests_passed | 4 |
| package_archives_generated | 1 |
| required_files_found | 5 |
| package_archive_size_bytes | 186885 |
| cpp_unit_tests_passed | 17 |
| package_integrity_operational | 1 |

## Completed Sips
- environment_discovery_sip: Verified via non-hardcoded sorrel CLI loading from discovery.xml.
- reasoning_gate_sip: Passed Interpretation and Constraint gates.
- python_headless_verify_sip: Successfully tested refactored editor logic.
- multi_language_orchestration_sip: Integrated build/package Makefile flow.
- package_integrity_audit_sip: Verified 5/5 artifacts via fact-grounded card with argv dispatch.

## Notes
- Rules engine established in /rules/ (XML/XSD).
- CLI refactored to eliminate all hardcoded path strings using discovery.xml.
- SDD card refactored for argv dispatch and numeric evidence.

## Test Expansion (v1.6)
- Harness: cards compare observations with facts (`Card::result`) and exit non-zero on a mismatch;
  `run_cards.sh` summarises the suite. The 15 cards that no longer compiled (missing include paths,
  `const char*` concatenation, stale `src/c/source/` paths) were repaired.
- New cards: HababFormatClass, GraphicsEngineClass, SelectionBehaviourClass, I18nCatalogClass,
  ThemeParityClass, InstallerContractClass, ParserRobustnessClass, UiToolkitClass.
- Defects found by the cards and fixed: ConfigManager wrote profile values without JSON escaping
  (a quote truncated the value on reload), the C++ outline ignored JavaScript classes.
- Documented gaps (facts = false): C++ CLI has no --to-json, C++ editors have no profile dialog,
  HabaEditor lacks toggle_comment (bound by the unused src/p/display.py), HTML export passes
  content through unescaped (by design in both exporters).

| Observation Key | Numeric Value |
|-----------------|---------------|
| sdd_cards_run | 25 |
| sdd_cards_passed | 25 |
| catalog_entries_per_language | 378 |
| large_document_lines_parsed | 40000 |
