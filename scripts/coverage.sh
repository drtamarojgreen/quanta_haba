#!/usr/bin/env bash
# coverage.sh - measures the test coverage of the C++ and Python sources (Linux/macOS, GCC or Clang).
#
# Usage: scripts/coverage.sh [--skip-python] [--skip-cpp]
#
# Builds an instrumented copy of src/c (build/coverage/cpp-build, -DHABA_COVERAGE=ON) and runs:
#   unit    CTest: parser, engine, app, toolkit/UI and habab-tool tests (everything except BddTests)
#   bdd     the Gherkin scenarios (tests/bdd, CTest BddTests)
#   sdd     the Sorrel SDD cards (tests/sdd), built instrumented in build/coverage/sdd-bin
#   python  the Python tests (tests/p), measured with coverage.py; the engine they call through
#           ctypes is the instrumented libhabagfx, so they also count towards the C++ figures
# C++ counters are reset between suites, giving a report per suite plus the combined one.
#
# Results in build/coverage/ (all generated, git-ignored):
#   summary.md               per-suite and per-directory tables (also printed)
#   cpp/index.html           combined C++ line/branch report (gcovr); combined-cpp.json, cpp-<suite>.json
#   python/index.html        Python report (coverage.py), python.json
# Tools (coverage, gcovr) and the Python editor's dependencies are installed into build/coverage/venv
# from the package index on first use; set COVERAGE_PYTHON to use an interpreter that already has them.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="$ROOT/build/coverage"
BUILD="$OUT/cpp-build"
SDD_BIN="$OUT/sdd-bin"
VENV="$OUT/venv"
RUN_CPP=1 RUN_PY=1
for arg in "$@"; do
    case "$arg" in
        --skip-python) RUN_PY=0 ;;
        --skip-cpp) RUN_CPP=0 ;;
        -h|--help) sed -n '2,20p' "$0"; exit 0 ;;
        *) echo "unknown option: $arg" >&2; exit 2 ;;
    esac
done
JOBS="$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)"
say() { printf '\n==> %s\n' "$*"; }
mkdir -p "$OUT"

# ------------------------------------------------------------------ tools
PY="${COVERAGE_PYTHON:-}"
if [ -z "$PY" ]; then
    PY="$VENV/bin/python"
    if ! "$PY" -c "import coverage, gcovr, numpy, requests, requests_oauthlib, keyring" 2>/dev/null; then
        say "Installing coverage tools and the Python editor's dependencies into $VENV"
        python3 -m venv --system-site-packages "$VENV"
        "$PY" -m pip install --quiet --upgrade pip
        "$PY" -m pip install --quiet coverage gcovr -r "$ROOT/src/p/requirements.txt"
    fi
fi
GCOVR=("$PY" -m gcovr)

# ------------------------------------------------------------------ C++ build
zero_counters() { find "$BUILD" "$SDD_BIN" -name '*.gcda' -delete 2>/dev/null || true; }
cpp_report() {  # cpp_report <suite>: per-suite gcovr JSON of the C++ sources (tests and generated code excluded)
    (cd "$ROOT" && "${GCOVR[@]}" --root "$ROOT" --filter 'src/c/' --exclude '.*/build[^/]*/' \
        --exclude-unreachable-branches --exclude-throw-branches --gcov-ignore-parse-errors=negative_hits.warn_once_per_file --gcov-ignore-errors=no_working_dir_found \
        --json "$OUT/cpp-$1.json" "$BUILD" "$SDD_BIN" >/dev/null)
}

if [ "$RUN_CPP" -eq 1 ]; then
    say "Building the instrumented C++ sources"
    cmake -S "$ROOT/src/c" -B "$BUILD" -DCMAKE_BUILD_TYPE=Debug -DHABA_COVERAGE=ON >/dev/null
    cmake --build "$BUILD" -j "$JOBS" >/dev/null
    # Instrumented SDD cards (same sources, standalone Makefile; absolute paths so gcov finds the sources).
    # Rebuilt from scratch: objects from an older checkout would disagree with the CMake build's.
    rm -rf "$SDD_BIN"
    make -s -C "$ROOT/tests/sdd" BIN_DIR="$SDD_BIN" SRC="$ROOT/src/c" CXXFLAGS="-std=c++17 -O0 -g --coverage -Wall -Wno-unused-parameter" \
        -j "$JOBS" all >/dev/null
    rm -f "$OUT"/cpp-*.json

    say "C++ unit tests (CTest without BddTests)"
    zero_counters
    (cd "$BUILD" && ctest -E '^BddTests$' --output-on-failure) || echo "(some unit tests failed; coverage still recorded)"
    cpp_report unit

    say "BDD scenarios"
    zero_counters
    (cd "$BUILD" && ctest -R '^BddTests$' --output-on-failure) || echo "(some scenarios failed; coverage still recorded)"
    cpp_report bdd

    say "SDD cards"
    zero_counters
    SDD_BIN_DIR="$SDD_BIN" sh "$ROOT/tests/sdd/run_cards.sh" | tail -n 2 || echo "(some cards failed; coverage still recorded)"
    cpp_report sdd
fi

# ------------------------------------------------------------------ Python
if [ "$RUN_PY" -eq 1 ]; then
    say "Python tests (coverage.py)"
    [ "$RUN_CPP" -eq 1 ] && zero_counters
    export COVERAGE_FILE="$OUT/.coverage"
    rm -f "$COVERAGE_FILE"
    (cd "$ROOT" && HABAGFX_LIB="$BUILD/libhabagfx.so" "$PY" -m coverage run --branch --source="$ROOT/src/p" --omit="*/test_*.py" \
        -m unittest discover -s tests/p 2>&1 | tail -n 4) || true
    (cd "$ROOT" && HABAGFX_LIB="$BUILD/libhabagfx.so" "$PY" -m coverage run --append --branch --source="$ROOT/src/p" \
        --omit="*/test_*.py" -m unittest tests.test_cli_runner tests.test_linter tests.test_script_runner 2>&1 | tail -n 3) || true
    [ "$RUN_CPP" -eq 1 ] && [ -f "$BUILD/libhabagfx.so" ] && cpp_report python
    (cd "$ROOT" && "$PY" -m coverage html -q -d "$OUT/python" --title "QuantaHaba Python coverage" --omit="*/test_*.py" \
        && "$PY" -m coverage json -q -o "$OUT/python.json" --omit="*/test_*.py")
fi

# ------------------------------------------------------------------ reports
say "Writing reports"
if [ "$RUN_CPP" -eq 1 ]; then
    mkdir -p "$OUT/cpp"
    adds=()
    for f in "$OUT"/cpp-*.json; do adds+=(--add-tracefile "$f"); done
    (cd "$ROOT" && "${GCOVR[@]}" --root "$ROOT" "${adds[@]}" --html-details "$OUT/cpp/index.html" \
        --html-title "QuantaHaba C++ coverage" --json "$OUT/combined-cpp.json" >/dev/null)
fi
"$PY" "$ROOT/scripts/coverage_summary.py" "$OUT" | tee "$OUT/summary.md"
echo
echo "HTML reports: $OUT/cpp/index.html and $OUT/python/index.html"
