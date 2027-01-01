#!/usr/bin/env bash
# install.sh - install QuantaHaba on Linux or macOS.
#
# Builds and installs the native C++ Haba Editor (`haba-editor`: presentation, 2D, 3D and
# animation editing; X11 on Linux/BSD, Cocoa on macOS - no Wine, no third-party GUI
# library) with the habab-tool / haba-converter command-line tools, and registers it with
# the desktop (.desktop entry + MIME types on Linux, an application bundle on macOS).
# The Python/Tk editor is optional (--with-python, installed as `haba-editor-py`).
# Re-running upgrades in place; --uninstall removes everything that was installed (tracked
# in a manifest).
#
# Usage: scripts/install.sh [options]
#   --prefix DIR      install root (default: ~/.local, or /usr/local with --system)
#   --system          system-wide install (default prefix /usr/local; needs write access, e.g. sudo)
#   --with-python     also install the Python editor (haba-editor-py) with its own virtual environment
#   --with-tissdb     also build TissDB now, where the context editor keeps large text documents (otherwise the
#                     editor asks where to install it from); from a quanta_tissu checkout next to this one,
#                     or downloaded from GitHub; installed for the current user in ~/.quanta_haba/tissdb
#   --python PATH     Python 3.8+ interpreter with Tk for --with-python (default: python3)
#   --no-venv         with --with-python: install packages for --python instead of a private venv
#   --no-build        do not build; use an existing build directory (see --build-dir)
#   --build-dir DIR   C++ build directory (default: src/c/build-install)
#   --no-desktop      skip desktop integration
#   --install-deps    install missing system packages with the detected package manager (asks first)
#   --uninstall       remove a previous installation from --prefix
#   --dry-run         print what would happen, change nothing
#   -y, --yes         do not ask questions
#   -h, --help        show this help
#
# Compatible with bash 3.2 (macOS default).

set -euo pipefail

APP_ID="quanta-haba"
APP_NAME="Haba Editor"
REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

PREFIX=""
SYSTEM=0
BUILD=1
BUILD_DIR=""
WITH_PYTHON=0
WITH_TISSDB=0
PYTHON="python3"
USE_VENV=1
DESKTOP=1
INSTALL_DEPS=0
UNINSTALL=0
DRY_RUN=0
ASSUME_YES=0

# ------------------------------------------------------------------ helpers
say()  { printf '\033[1;32m==>\033[0m %s\n' "$*"; }
info() { printf '    %s\n' "$*"; }
warn() { printf '\033[1;33mwarning:\033[0m %s\n' "$*" >&2; }
die()  { printf '\033[1;31merror:\033[0m %s\n' "$*" >&2; exit 1; }

run() {  # run a command, or print it in --dry-run mode
    if [ "$DRY_RUN" -eq 1 ]; then
        printf '    [dry-run] %s\n' "$*"
    else
        "$@"
    fi
}

confirm() {  # confirm "question" -> 0 yes / 1 no
    if [ "$ASSUME_YES" -eq 1 ]; then return 0; fi
    if [ ! -t 0 ]; then return 1; fi
    printf '%s [y/N] ' "$1"
    read -r reply
    case "$reply" in y|Y|yes|YES) return 0 ;; *) return 1 ;; esac
}

usage() {  # prints the header comment block
    awk 'NR == 1 { next } /^#/ { sub(/^# ?/, ""); print; next } { exit }' "${BASH_SOURCE[0]}"
}

OS="$(uname -s)"
case "$OS" in
    Linux|FreeBSD|OpenBSD|NetBSD) PLATFORM=linux; LIBNAME=libhabagfx.so ;;
    Darwin) PLATFORM=macos; LIBNAME=libhabagfx.dylib ;;
    *) die "unsupported system '$OS' (use scripts/install.ps1 on Windows)" ;;
esac

# ------------------------------------------------------------------ arguments
while [ $# -gt 0 ]; do
    case "$1" in
        --prefix) [ $# -ge 2 ] || die "--prefix needs a directory"; PREFIX="$2"; shift ;;
        --prefix=*) PREFIX="${1#*=}" ;;
        --system) SYSTEM=1 ;;
        --with-python) WITH_PYTHON=1 ;;
        --with-tissdb) WITH_TISSDB=1 ;;
        --python) [ $# -ge 2 ] || die "--python needs a path"; PYTHON="$2"; shift ;;
        --python=*) PYTHON="${1#*=}" ;;
        --no-venv) USE_VENV=0 ;;
        --no-build) BUILD=0 ;;
        --build-dir) [ $# -ge 2 ] || die "--build-dir needs a directory"; BUILD_DIR="$2"; shift ;;
        --build-dir=*) BUILD_DIR="${1#*=}" ;;
        --no-desktop) DESKTOP=0 ;;
        --install-deps) INSTALL_DEPS=1 ;;
        --uninstall) UNINSTALL=1 ;;
        --dry-run) DRY_RUN=1 ;;
        -y|--yes) ASSUME_YES=1 ;;
        -h|--help) usage; exit 0 ;;
        *) die "unknown option '$1' (see --help)" ;;
    esac
    shift
done

if [ -z "$PREFIX" ]; then
    if [ "$SYSTEM" -eq 1 ]; then PREFIX=/usr/local; else PREFIX="$HOME/.local"; fi
fi
case "$PREFIX" in /*) ;; *) PREFIX="$(pwd)/$PREFIX" ;; esac
[ -n "$BUILD_DIR" ] || BUILD_DIR="$REPO_ROOT/src/c/build-install"
case "$BUILD_DIR" in /*) ;; *) BUILD_DIR="$(pwd)/$BUILD_DIR" ;; esac

SHARE_DIR="$PREFIX/share/$APP_ID"
EDITOR_DIR="$SHARE_DIR/bin"        # native editor; finds ../locales
LOCALE_DIR="$SHARE_DIR/locales"
APP_DIR="$SHARE_DIR/app"           # Python editor (--with-python)
VENV_DIR="$SHARE_DIR/venv"
BIN_DIR="$PREFIX/bin"
MANIFEST="$SHARE_DIR/install-manifest.txt"
if [ "$PLATFORM" = linux ]; then
    if [ "$SYSTEM" -eq 1 ] || [ "$PREFIX" != "$HOME/.local" ]; then
        DATA_HOME="$PREFIX/share"
    else
        DATA_HOME="${XDG_DATA_HOME:-$HOME/.local/share}"
    fi
    DESKTOP_FILE="$DATA_HOME/applications/$APP_ID.desktop"
    DESKTOP_FILE_PY="$DATA_HOME/applications/$APP_ID-python.desktop"
    MIME_FILE="$DATA_HOME/mime/packages/$APP_ID.xml"
else
    if [ "$SYSTEM" -eq 1 ]; then MAC_APPS=/Applications; else MAC_APPS="$HOME/Applications"; fi
    MAC_BUNDLE="$MAC_APPS/$APP_NAME.app"
fi

# ------------------------------------------------------------------ uninstall
refresh_desktop_databases() {
    if command -v update-mime-database >/dev/null 2>&1 && [ -d "$DATA_HOME/mime" ]; then
        run update-mime-database "$DATA_HOME/mime" >/dev/null 2>&1 || true
    fi
    if command -v update-desktop-database >/dev/null 2>&1 && [ -d "$DATA_HOME/applications" ]; then
        run update-desktop-database "$DATA_HOME/applications" >/dev/null 2>&1 || true
    fi
}

uninstall() {
    say "Uninstalling $APP_NAME from $PREFIX"
    if [ ! -f "$MANIFEST" ]; then
        die "no installation found (missing $MANIFEST)"
    fi
    # Remove recorded files, deepest paths first; directories only when empty.
    sort -r "$MANIFEST" | while IFS= read -r path; do
        [ -n "$path" ] || continue
        if [ -d "$path" ] && [ ! -L "$path" ]; then
            case "$path" in
                "$SHARE_DIR"|"$SHARE_DIR"/*|*.app) run rm -rf "$path" ;;  # our own trees
                *) [ "$DRY_RUN" -eq 1 ] || rmdir "$path" 2>/dev/null || true ;;
            esac
        elif [ -e "$path" ] || [ -L "$path" ]; then
            run rm -f "$path"
        fi
    done
    run rm -rf "$SHARE_DIR"
    if [ "$PLATFORM" = linux ]; then
        refresh_desktop_databases
    fi
    say "Removed. Your settings in ~/.quanta_haba were kept."
}

if [ "$UNINSTALL" -eq 1 ]; then
    uninstall
    exit 0
fi

# ------------------------------------------------------------------ prerequisites
MISSING=""
need() {  # need <command> <package-hint>
    if ! command -v "$1" >/dev/null 2>&1; then MISSING="$MISSING $2"; return 1; fi
    return 0
}

check_python() {
    command -v "$PYTHON" >/dev/null 2>&1 || { MISSING="$MISSING python3"; return 1; }
    "$PYTHON" - <<'EOF' || return 1
import sys
if sys.version_info < (3, 8):
    sys.exit("Python 3.8 or newer is required (found %s)" % sys.version.split()[0])
EOF
    if ! "$PYTHON" -c "import tkinter" >/dev/null 2>&1; then MISSING="$MISSING python3-tk"; return 1; fi
    if [ "$USE_VENV" -eq 1 ] && ! "$PYTHON" -c "import venv, ensurepip" >/dev/null 2>&1; then
        MISSING="$MISSING python3-venv"
        return 1
    fi
    return 0
}

# The Linux editor draws with its own toolkit on plain Xlib; text uses FreeType + fontconfig.
check_gui_libraries() {
    [ "$PLATFORM" = linux ] || return 0  # macOS: Cocoa/CoreText ship with the system
    if ! command -v pkg-config >/dev/null 2>&1; then
        MISSING="$MISSING pkg-config x11-dev xext-dev freetype-dev fontconfig-dev"
        return 1
    fi
    pkg-config --exists x11 || MISSING="$MISSING x11-dev"
    pkg-config --exists xext || MISSING="$MISSING xext-dev"
    pkg-config --exists freetype2 || MISSING="$MISSING freetype-dev"
    pkg-config --exists fontconfig || MISSING="$MISSING fontconfig-dev"
    return 0
}

detect_pkg_manager() {
    if command -v apt-get >/dev/null 2>&1; then echo apt
    elif command -v dnf >/dev/null 2>&1; then echo dnf
    elif command -v pacman >/dev/null 2>&1; then echo pacman
    elif command -v zypper >/dev/null 2>&1; then echo zypper
    elif command -v pkg >/dev/null 2>&1 && [ "$OS" = FreeBSD ]; then echo freebsd
    elif command -v brew >/dev/null 2>&1; then echo brew
    else echo none
    fi
}

# Maps generic names to package names per package manager.
package_names() {
    pm="$1"; shift
    out=""
    for p in "$@"; do
        case "$pm:$p" in
            apt:cmake) out="$out cmake" ;;  apt:c++) out="$out g++" ;;  apt:make) out="$out make" ;;
            apt:pkg-config) out="$out pkg-config" ;;  apt:x11-dev) out="$out libx11-dev" ;;  apt:xext-dev) out="$out libxext-dev" ;;
            apt:freetype-dev) out="$out libfreetype-dev" ;;  apt:fontconfig-dev) out="$out libfontconfig-dev" ;;
            apt:python3) out="$out python3" ;;  apt:python3-tk) out="$out python3-tk" ;;  apt:python3-venv) out="$out python3-venv" ;;
            dnf:cmake) out="$out cmake" ;;  dnf:c++) out="$out gcc-c++" ;;  dnf:make) out="$out make" ;;
            dnf:pkg-config) out="$out pkgconf-pkg-config" ;;  dnf:x11-dev) out="$out libX11-devel" ;;  dnf:xext-dev) out="$out libXext-devel" ;;
            dnf:freetype-dev) out="$out freetype-devel" ;;  dnf:fontconfig-dev) out="$out fontconfig-devel" ;;
            dnf:python3) out="$out python3" ;;  dnf:python3-tk) out="$out python3-tkinter" ;;  dnf:python3-venv) out="$out python3" ;;
            pacman:cmake) out="$out cmake" ;;  pacman:c++) out="$out gcc" ;;  pacman:make) out="$out make" ;;
            pacman:pkg-config) out="$out pkgconf" ;;  pacman:x11-dev) out="$out libx11" ;;  pacman:xext-dev) out="$out libxext" ;;
            pacman:freetype-dev) out="$out freetype2" ;;  pacman:fontconfig-dev) out="$out fontconfig" ;;
            pacman:python3|pacman:python3-venv) out="$out python" ;;  pacman:python3-tk) out="$out tk" ;;
            zypper:cmake) out="$out cmake" ;;  zypper:c++) out="$out gcc-c++" ;;  zypper:make) out="$out make" ;;
            zypper:pkg-config) out="$out pkg-config" ;;  zypper:x11-dev) out="$out libX11-devel" ;;  zypper:xext-dev) out="$out libXext-devel" ;;
            zypper:freetype-dev) out="$out freetype2-devel" ;;  zypper:fontconfig-dev) out="$out fontconfig-devel" ;;
            zypper:python3|zypper:python3-venv) out="$out python3" ;;  zypper:python3-tk) out="$out python3-tk" ;;
            freebsd:cmake) out="$out cmake" ;;  freebsd:c++|freebsd:make) ;;  freebsd:pkg-config) out="$out pkgconf" ;;
            freebsd:x11-dev) out="$out libX11" ;;  freebsd:xext-dev) out="$out libXext" ;;
            freebsd:freetype-dev) out="$out freetype2" ;;  freebsd:fontconfig-dev) out="$out fontconfig" ;;
            freebsd:python3|freebsd:python3-venv) out="$out python3" ;;  freebsd:python3-tk) out="$out py311-tkinter" ;;
            brew:cmake) out="$out cmake" ;;  brew:python3|brew:python3-venv) out="$out python@3.12" ;;
            brew:python3-tk) out="$out python-tk@3.12" ;;  brew:c++|brew:make) ;;  # Xcode command line tools
            *) out="$out $p" ;;
        esac
    done
    echo "$out"
}

install_command() {
    pm="$1"; pkgs="$2"
    case "$pm" in
        apt) echo "sudo apt-get install -y$pkgs" ;;
        dnf) echo "sudo dnf install -y$pkgs" ;;
        pacman) echo "sudo pacman -S --needed$pkgs" ;;
        zypper) echo "sudo zypper install -y$pkgs" ;;
        freebsd) echo "sudo pkg install -y$pkgs" ;;
        brew) echo "brew install$pkgs" ;;
        *) echo "" ;;
    esac
}

check_prerequisites() {
    MISSING=""
    if [ "$BUILD" -eq 1 ]; then
        need cmake cmake || true
        if ! command -v c++ >/dev/null 2>&1 && ! command -v g++ >/dev/null 2>&1 && ! command -v clang++ >/dev/null 2>&1; then
            MISSING="$MISSING c++"
        fi
        command -v make >/dev/null 2>&1 || command -v ninja >/dev/null 2>&1 || MISSING="$MISSING make"
        check_gui_libraries || true
    fi
    if [ "$WITH_PYTHON" -eq 1 ]; then
        check_python || true
    fi
}

say "QuantaHaba installer ($PLATFORM)"
info "source:  $REPO_ROOT"
info "prefix:  $PREFIX"
if [ "$WITH_PYTHON" -eq 1 ]; then
    info "editors: C++ (haba-editor) + Python (haba-editor-py)"
else
    info "editors: C++ (haba-editor)   (add --with-python for the Python editor)"
fi
[ "$DRY_RUN" -eq 0 ] || info "dry run: nothing will be changed"

check_prerequisites
if [ -n "$MISSING" ]; then
    PM="$(detect_pkg_manager)"
    PKGS="$(package_names "$PM" $MISSING)"
    CMD="$(install_command "$PM" "$PKGS")"
    warn "missing prerequisites:$MISSING"
    if [ "$PLATFORM" = macos ] && echo "$MISSING" | grep -q "c++\|make"; then
        info "install the Xcode command line tools:  xcode-select --install"
    fi
    if [ "$DRY_RUN" -eq 1 ]; then
        info "[dry-run] would need: ${CMD:-$MISSING}"
    elif [ -n "$CMD" ] && [ -n "${PKGS// /}" ]; then
        if [ "$INSTALL_DEPS" -eq 1 ] && confirm "Run: $CMD ?"; then
            run sh -c "$CMD"
            check_prerequisites
            [ -z "$MISSING" ] || die "still missing:$MISSING"
        else
            die "install them first, e.g.:  $CMD   (or re-run with --install-deps)"
        fi
    else
        die "install the missing tools with your package manager and re-run"
    fi
fi
if [ "$WITH_PYTHON" -eq 1 ] && command -v "$PYTHON" >/dev/null 2>&1; then
    PY_VERSION="$("$PYTHON" -c 'import sys; print("%d.%d" % sys.version_info[:2])')"
    info "python:  $("$PYTHON" -c 'import sys; print(sys.executable)') ($PY_VERSION, tkinter ok)"
fi

# ------------------------------------------------------------------ build
TARGETS="gui_editor habab-tool haba-converter"
[ "$WITH_PYTHON" -eq 0 ] || TARGETS="$TARGETS habagfx"   # the Python editor loads the engine library
if [ "$BUILD" -eq 1 ]; then
    say "Building the C++ editor, engine and tools (Release)"
    JOBS="$( (getconf _NPROCESSORS_ONLN || sysctl -n hw.ncpu || echo 4) 2>/dev/null | head -n1)"
    run cmake -S "$REPO_ROOT/src/c" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release
    run cmake --build "$BUILD_DIR" --target $TARGETS -j "$JOBS"
fi
if [ "$DRY_RUN" -eq 0 ]; then
    for f in gui_editor habab-tool haba-converter; do
        [ -f "$BUILD_DIR/$f" ] || die "$BUILD_DIR/$f not found (build failed, or use --build-dir)"
    done
    [ "$WITH_PYTHON" -eq 0 ] || [ -f "$BUILD_DIR/$LIBNAME" ] || die "$BUILD_DIR/$LIBNAME not found"
    # A build without the GUI libraries produces a stub that only prints instructions.
    if ! HABA_UI_HEADLESS=1 HABA_UI_SMOKE_EXIT=1 HOME="${TMPDIR:-/tmp}" "$BUILD_DIR/gui_editor" --version 2>/dev/null | grep -q "^Haba Editor [0-9]"; then
        die "$BUILD_DIR/gui_editor is not the native editor (were the X11/FreeType/fontconfig headers missing at build time? re-run without --no-build)"
    fi
fi

# ------------------------------------------------------------------ install files
record() { [ "$DRY_RUN" -eq 1 ] || printf '%s\n' "$1" >> "$MANIFEST.new"; }

install_file() {  # install_file <src> <dst> <mode>
    run mkdir -p "$(dirname "$2")"
    run cp -f "$1" "$2"
    run chmod "$3" "$2"
    record "$2"
}

write_file() {  # write_file <dst> <mode>  (content on stdin)
    if [ "$DRY_RUN" -eq 1 ]; then
        printf '    [dry-run] write %s\n' "$1"
        cat >/dev/null
        return
    fi
    mkdir -p "$(dirname "$1")"
    cat > "$1"
    chmod "$2" "$1"
    record "$1"
}

copy_tree() {  # copy_tree <src-dir> <dst-dir>
    run rm -rf "$2"
    run mkdir -p "$2"
    if [ "$DRY_RUN" -eq 0 ]; then cp -R "$1/." "$2/"; else info "[dry-run] copy $1 -> $2"; fi
    record "$2"
}

say "Installing files"
run mkdir -p "$SHARE_DIR"
[ "$DRY_RUN" -eq 1 ] || : > "$MANIFEST.new"
record "$SHARE_DIR"

# The C++ editor, its translation catalogs and help topics (shared with the Python editor).
install_file "$BUILD_DIR/gui_editor" "$EDITOR_DIR/gui_editor" 0755
copy_tree "$REPO_ROOT/src/p/locales" "$LOCALE_DIR"
copy_tree "$REPO_ROOT/src/p/help" "$SHARE_DIR/help"      # help topics, found next to locales
install_file "$REPO_ROOT/demo.haba" "$SHARE_DIR/demo.haba" 0644
install_file "$REPO_ROOT/docs/images/logo.jpg" "$SHARE_DIR/logo.jpg" 0644
install_file "$BUILD_DIR/habab-tool" "$BIN_DIR/habab-tool" 0755
install_file "$BUILD_DIR/haba-converter" "$BIN_DIR/haba-converter" 0755

# ------------------------------------------------------------------ launchers
# Both editors run from ~/.quanta_haba so their working files (profiles in ./haba, .quanta)
# are shared and never clutter the current directory; file arguments are made absolute first.
write_launcher() {  # write_launcher <dst> <command...>
    dst="$1"; shift
    write_file "$dst" 0755 <<EOF
#!/bin/sh
# $(basename "$dst") - start the QuantaHaba editor (installed by scripts/install.sh).
CONFIG_DIR="\${QUANTA_HABA_CONFIG_DIR:-\$HOME/.quanta_haba}"
n=\$#
for a in "\$@"; do          # POSIX idiom: append converted args, then drop the originals
    case "\$a" in
        -*|/*) ;;
        *) [ -e "\$a" ] && a="\$(cd "\$(dirname "\$a")" && pwd)/\$(basename "\$a")" ;;
    esac
    set -- "\$@" "\$a"
done
shift "\$n"
mkdir -p "\$CONFIG_DIR" && cd "\$CONFIG_DIR" || exit 1
exec $* "\$@"
EOF
}

say "Creating the haba-editor launcher (C++ editor)"
write_launcher "$BIN_DIR/haba-editor" "\"$EDITOR_DIR/gui_editor\""

# ------------------------------------------------------------------ optional Python editor
REQUIREMENTS="numpy requests requests-oauthlib keyring"  # src/p/pyproject.toml dependencies (Run Script uses Node.js if installed)
if [ "$WITH_PYTHON" -eq 1 ]; then
    say "Installing the Python editor (sources, engine library)"
    run rm -rf "$APP_DIR"
    run mkdir -p "$APP_DIR"
    if [ "$DRY_RUN" -eq 0 ]; then
        (cd "$REPO_ROOT/src/p" && find . -type f \
            ! -path '*/__pycache__/*' ! -name '*.pyc' ! -name 'test_*.py' ! -name '*.egg-info' -print) |
        while IFS= read -r f; do
            mkdir -p "$APP_DIR/$(dirname "$f")"
            cp -f "$REPO_ROOT/src/p/$f" "$APP_DIR/$f"
        done
        cp -f "$REPO_ROOT/demo.haba" "$APP_DIR/demo.haba"
        mkdir -p "$APP_DIR/configuration"
        cp -f "$REPO_ROOT/configuration/"*.json "$APP_DIR/configuration/" 2>/dev/null || true
        cp -f "$REPO_ROOT/docs/images/logo.jpg" "$APP_DIR/logo.jpg"
    else
        info "[dry-run] copy $REPO_ROOT/src/p -> $APP_DIR"
    fi
    record "$APP_DIR"
    # habagfx.py loads the engine from its own directory.
    install_file "$BUILD_DIR/$LIBNAME" "$APP_DIR/$LIBNAME" 0755
    if [ "$USE_VENV" -eq 1 ]; then
        say "Creating the Python environment ($VENV_DIR)"
        run rm -rf "$VENV_DIR"
        run "$PYTHON" -m venv "$VENV_DIR"
        record "$VENV_DIR"
        APP_PYTHON="$VENV_DIR/bin/python"
        run "$APP_PYTHON" -m pip install --disable-pip-version-check --quiet --upgrade pip
        run "$APP_PYTHON" -m pip install --disable-pip-version-check --quiet $REQUIREMENTS
    else
        say "Installing Python packages for $PYTHON (--user)"
        APP_PYTHON="$("$PYTHON" -c 'import sys; print(sys.executable)')"
        run "$APP_PYTHON" -m pip install --disable-pip-version-check --quiet --user $REQUIREMENTS
    fi
    say "Creating the haba-editor-py launcher (Python editor)"
    write_launcher "$BIN_DIR/haba-editor-py" "\"$APP_PYTHON\" \"$APP_DIR/editor.py\""
elif [ -d "$APP_DIR" ] && [ "$DRY_RUN" -eq 0 ]; then
    # Upgrading an install that had the Python editor, without --with-python: remove it.
    info "removing the previously installed Python editor (re-run with --with-python to keep it)"
    rm -rf "$APP_DIR" "$VENV_DIR"
    rm -f "$BIN_DIR/haba-editor-py"
    [ "$PLATFORM" != linux ] || rm -f "$DESKTOP_FILE_PY"
fi

# ------------------------------------------------------------------ desktop integration
if [ "$DESKTOP" -eq 1 ] && [ "$PLATFORM" = linux ]; then
    say "Registering with the desktop (menu entry, .haba/.habad/.habab file types)"
    write_file "$MIME_FILE" 0644 <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<mime-info xmlns="http://www.freedesktop.org/standards/shared-mime-info">
  <mime-type type="application/x-haba">
    <comment>Haba presentation</comment>
    <glob pattern="*.haba"/>
  </mime-type>
  <mime-type type="application/x-habad">
    <comment>Haba binary document</comment>
    <magic priority="60"><match type="string" offset="0" value="\x89HABAD"/></magic>
    <glob pattern="*.habad"/>
  </mime-type>
  <mime-type type="application/x-habab">
    <comment>Haba graphics document</comment>
    <magic priority="60"><match type="string" offset="0" value="\x89HABAB"/></magic>
    <glob pattern="*.habab"/>
  </mime-type>
</mime-info>
EOF
    write_file "$DESKTOP_FILE" 0644 <<EOF
[Desktop Entry]
Type=Application
Name=$APP_NAME
GenericName=Design, 2D/3D and Animation Editor
Comment=QuantaHaba presentation, 2D, 3D and animation editor
Exec="$BIN_DIR/haba-editor" %f
Icon=$SHARE_DIR/logo.jpg
Terminal=false
StartupWMClass=HabaEditor
Categories=Graphics;3DGraphics;Development;
MimeType=application/x-haba;application/x-habad;application/x-habab;
EOF
    if [ "$WITH_PYTHON" -eq 1 ]; then
        write_file "$DESKTOP_FILE_PY" 0644 <<EOF
[Desktop Entry]
Type=Application
Name=$APP_NAME (Python)
Comment=QuantaHaba editor, Python/Tk version
Exec="$BIN_DIR/haba-editor-py" %f
Icon=$SHARE_DIR/logo.jpg
Terminal=false
Categories=Graphics;Development;
EOF
    fi
    refresh_desktop_databases
elif [ "$DESKTOP" -eq 1 ] && [ "$PLATFORM" = macos ]; then
    say "Creating $MAC_BUNDLE"
    run rm -rf "$MAC_BUNDLE"
    write_file "$MAC_BUNDLE/Contents/MacOS/haba-editor" 0755 <<EOF
#!/bin/sh
exec "$BIN_DIR/haba-editor" "\$@"
EOF
    write_file "$MAC_BUNDLE/Contents/Info.plist" 0644 <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>$APP_NAME</string>
  <key>CFBundleIdentifier</key><string>org.quantahaba.editor</string>
  <key>CFBundleExecutable</key><string>haba-editor</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>1.0.0</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>CFBundleDocumentTypes</key>
  <array>
    <dict>
      <key>CFBundleTypeName</key><string>Haba Document</string>
      <key>CFBundleTypeRole</key><string>Editor</string>
      <key>CFBundleTypeExtensions</key><array><string>haba</string><string>habad</string><string>habab</string></array>
    </dict>
  </array>
</dict>
</plist>
EOF
    record "$MAC_BUNDLE"
fi

# ------------------------------------------------------------------ finish
if [ "$DRY_RUN" -eq 0 ]; then
    { sort -u "$MANIFEST.new"; printf '%s\n' "$MANIFEST"; } > "$MANIFEST"
    rm -f "$MANIFEST.new"
fi

say "Verifying the installation"
if [ "$DRY_RUN" -eq 0 ]; then
    "$BIN_DIR/habab-tool" version
    "$EDITOR_DIR/gui_editor" --version | sed 's/^/    /'
    # Headless start-up: loads the translation catalogs and builds the whole UI without a display.
    HABA_UI_HEADLESS=1 HABA_UI_SMOKE_EXIT=3 QUANTA_HABA_CONFIG_DIR="${TMPDIR:-/tmp}/quanta-haba-install-check" \
        "$BIN_DIR/haba-editor" && info "C++ editor start-up: ok"
    if [ "$WITH_PYTHON" -eq 1 ]; then
        "$APP_PYTHON" -c "import sys; sys.path.insert(0, '$APP_DIR'); import habagfx; habagfx.load_library(); print('    python engine binding: ' + habagfx.version())"
        "$APP_PYTHON" -c "import numpy, requests, requests_oauthlib, keyring" \
            && info "python packages: ok"
    fi
fi

if [ "$WITH_TISSDB" -eq 1 ]; then
    say "Installing TissDB for the context editor"
    # From the build folder: it lies inside this checkout, next to which quanta_tissu is looked for.
    run "$BUILD_DIR/gui_editor" --install-tissdb
fi
if command -v hunspell >/dev/null 2>&1 || ls /usr/share/hunspell/*.dic >/dev/null 2>&1; then :; else
    info "For spell checking in the context editor, install hunspell and a dictionary (e.g. hunspell-en-us)."
fi

say "Done."
info "Start the editor with:  haba-editor [file.haba|file.habad|file.habab]"
[ "$WITH_PYTHON" -eq 0 ] || info "Python editor:          haba-editor-py [file]"
on_path() {  # also when PATH has the folder under another name, e.g. through a symbolic link
    local dir dirs
    IFS=: read -r -a dirs <<<"$PATH"
    for dir in "${dirs[@]}"; do
        if [ "$dir" = "$BIN_DIR" ] || [ "$dir" -ef "$BIN_DIR" ]; then return 0; fi
    done
    return 1
}
on_path || warn "$BIN_DIR is not on your PATH; add it, e.g.:  echo 'export PATH=\"$BIN_DIR:\$PATH\"' >> ~/.profile"
info "Uninstall with:  $REPO_ROOT/scripts/install.sh --uninstall --prefix \"$PREFIX\""
