.PHONY: all build-cpp test-cpp test-p test-bdd test-sdd coverage build-win test-win i18n-check install install-with-python uninstall package clean

# Per-user install on Linux/macOS of the C++ editor (override with: make install PREFIX=/opt/quanta-haba);
# `make install-with-python` adds the Python editor (haba-editor-py).
PREFIX ?= $(HOME)/.local

all: build-cpp test-cpp test-p test-sdd

build-cpp:
	mkdir -p src/c/build
	cd src/c/build && cmake .. && cmake --build .

test-cpp: build-cpp
	cd src/c/build && ctest

test-p:
	python3 -m unittest discover -s tests/p
	python3 -m unittest tests.test_cli_runner tests.test_linter tests.test_script_runner

# Behaviour-driven scenarios (tests/bdd/features, native C++ runner; also part of `make test-cpp` via CTest).
test-bdd:
	$(MAKE) -C tests/bdd test ARGS="$(ARGS)"

# Sorrel SDD cards: fact-grounded evidence (tests/sdd/facts, tests/sdd/cards).
test-sdd:
	$(MAKE) -C tests/sdd test

# Test coverage of the C++ (unit, BDD, SDD, Python-via-engine) and Python sources: build/coverage/summary.md
# and HTML reports. Needs GCC or Clang; installs coverage/gcovr into build/coverage/venv on first use.
coverage:
	bash scripts/coverage.sh

# Windows build of the Win32 GUI editor, habab-tool and libhabagfx.dll (MinGW-w64 cross compiler).
build-win:
	cmake -S src/c -B src/c/build-win -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake
	cmake --build src/c/build-win -j

# Runs the Windows test binaries under Wine (uses a throw-away Wine prefix inside the build dir).
test-win: build-win
	cd src/c/build-win && WINEPREFIX=$(CURDIR)/src/c/build-win/wineprefix WINEDEBUG=-all ctest --output-on-failure

install:
	bash scripts/install.sh --prefix "$(PREFIX)" --yes

install-with-python:
	bash scripts/install.sh --prefix "$(PREFIX)" --with-python --yes

uninstall:
	bash scripts/install.sh --prefix "$(PREFIX)" --uninstall --yes

# Translation catalogs must cover every tr()/N_() string of both editors.
i18n-check:
	python3 scripts/i18n_extract.py --check

package: build-cpp
	bash scripts/package_haba.sh

clean:
	rm -rf src/c/build src/c/build-win src/c/build-install src/c/build-native tests/bdd/bin tests/sdd/bin tests/sdd/checkouts
	rm -rf dist/
	rm -rf build/
	rm -f src/p/*.egg-info
