#!/usr/bin/env bash
# capture_screenshots.sh - regenerates the README screenshots in docs/images from the C++ editor.
#
# Usage: scripts/capture_screenshots.sh [BUILD_DIR]      (default: src/c/build)
#
# Needs a running X display (DISPLAY), xdotool and ImageMagick's `import`, and a build with
# gui_editor and habab-tool. Each shot starts the editor with a throw-away HOME (so your own
# settings are never read or changed), sends keys only to the editor's window, and captures
# just that window. Do not use the mouse while it runs.
#
# The pictures of the context editor need TissDB ($QUANTA_HABA_TISSDB or the one the editor installed), those with
# fonts and spelling also DejaVu Serif and some Hunspell dictionaries.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="$(cd "${1:-$ROOT/src/c/build}" && pwd)"
OUT="$ROOT/docs/images"
EDITOR="$BUILD/gui_editor"
TOOL="$BUILD/habab-tool"
W=1280 H=760
for need in xdotool import; do command -v "$need" >/dev/null || { echo "missing: $need" >&2; exit 1; }; done
[ -x "$EDITOR" ] && [ -x "$TOOL" ] || { echo "build gui_editor and habab-tool in $BUILD first" >&2; exit 1; }
[ -n "${DISPLAY:-}" ] || { echo "DISPLAY is not set" >&2; exit 1; }

WORK="$(mktemp -d)"
PID=""
WIN=""
cleanup() { [ -n "$PID" ] && kill "$PID" 2>/dev/null || true; rm -rf "$WORK"; }
trap cleanup EXIT
mkdir -p "$OUT"

# start <file> <theme> <language> [option]: runs the editor and waits for its window. $SETTINGS: more settings (JSON).
# An empty $QUANTA_HABA_TISSDB makes it look for TissDB and ask; otherwise it does not.
SETTINGS=""
start() {
    local home="$WORK/home-$RANDOM"
    mkdir -p "$home/.quanta_haba"
    printf '{"theme": "%s", "language": "%s"%s}\n' "$2" "$3" "$SETTINGS" > "$home/.quanta_haba/settings.json"
    (cd "$home" && HOME="$home" QUANTA_HABA_TISSDB="${QUANTA_HABA_TISSDB-unused}" exec "$EDITOR" ${4:+"$4"} ${1:+"$1"}) > /dev/null 2>&1 &
    PID=$!
    WIN=""
    for _ in $(seq 1 100); do
        WIN="$(xdotool search --onlyvisible --pid "$PID" 2>/dev/null | head -n1 || true)"
        [ -n "$WIN" ] && break
        sleep 0.1
    done
    [ -n "$WIN" ] || { echo "the editor window did not appear" >&2; exit 1; }
    xdotool windowmove "$WIN" 0 0 windowsize "$WIN" "$W" "$H"
    sleep 1.2
}

stop() { kill "$PID" 2>/dev/null || true; wait "$PID" 2>/dev/null || true; PID=""; }
key() { xdotool key --window "$WIN" "$@"; sleep 0.3; }                 # only this window gets the keys
move() { xdotool mousemove --window "$WIN" "$1" "$2"; sleep 0.2; }
click() { move "$1" "$2"; xdotool click "${3:-1}"; sleep 0.5; }
drag() {  # drag x0 y0 x1 y1 [button]
    move "$1" "$2"; xdotool mousedown "${5:-1}"
    for i in 1 2 3 4 5 6 7 8; do
        xdotool mousemove --window "$WIN" $(( $1 + ($3 - $1) * i / 8 )) $(( $2 + ($4 - $2) * i / 8 )); sleep 0.04
    done
    xdotool mouseup "${5:-1}"; sleep 0.5
}
shot() { import -window "$WIN" ${2:+-crop "$2" +repage} "$OUT/$1"; echo "wrote docs/images/$1"; }  # shot <file> [WxH+X+Y]
quit() { xdotool key --window "$WIN" ctrl+q 2>/dev/null || true; wait "$PID" 2>/dev/null || true; PID=""; }  # the last editor also stops TissDB

"$TOOL" new 3d "$WORK/scene.habab" --demo > /dev/null
"$TOOL" new anim2d "$WORK/motion.habab" --demo > /dev/null
"$TOOL" new anim3d "$WORK/animation.habab" --demo > /dev/null

# 1. Presentation workspace with the demo document (live styled preview, script layer).
start "$ROOT/demo.haba" greenhouse en
shot demo_screenshot.png
stop

# 2. 3D modeling: box selection of the whole scene, right-click item menu, grid location readout.
start "$WORK/scene.habab" greenhouse en
drag 20 80 960 700          # rubber band over every object
click 480 400 3             # right click on the selection: the item menu
move 470 390                # keep the pointer over the viewport for the location readout
shot editor_3d.png
key Escape
stop

# 3. 2D animation: at frame 30 with onion skins, shapes selected with Ctrl+A, and the timeline.
start "$WORK/motion.habab" greenhouse en
click 430 646               # the timeline's frame field
key ctrl+a
xdotool type --window "$WIN" 30; key Return
click 500 120               # focus the canvas (empty area)
key ctrl+a
move 700 300
shot editor_2d_animation.png
stop

# 4. Live settings: the 3D animation workspace in the Dark theme and Japanese.
start "$WORK/animation.habab" dark ja
click 480 400               # select the object under the cursor
move 700 300
shot editor_dark_ja.png
stop

# 5. Asking for TissDB, with nothing installed. The dialog is a window of its own.
QUANTA_HABA_TISSDB="" PATH="/usr/bin:/bin" start "" greenhouse en
DIALOG=""
for _ in $(seq 1 50); do
    DIALOG="$(xdotool search --onlyvisible --name '^Install TissDB$' 2>/dev/null | head -n1 || true)"
    [ -n "$DIALOG" ] && break
    sleep 0.1
done
[ -n "$DIALOG" ] || { echo "the question about TissDB did not appear" >&2; exit 1; }
xdotool mousemove --window "$DIALOG" 300 105 click 1
xdotool key ctrl+a
xdotool type "/home/user/quanta_tissu"
move 1200 700
import -window "$DIALOG" "$OUT/editor_install_tissdb.png"; echo "wrote docs/images/editor_install_tissdb.png"
stop

TISSDB="${QUANTA_HABA_TISSDB:-$HOME/.quanta_haba/tissdb/bin/tissdb}"
if [ ! -x "$TISSDB" ]; then
    echo "skipped the pictures of the context editor: TissDB not found"
    exit 0
fi
export QUANTA_HABA_TISSDB="$TISSDB"

# 6. The context editor in the middle of a 10 MB document: search marks, misspellings, page graph.
python3 "$ROOT/bench/make_text_docs.py" "$WORK" 10
start "$WORK/text_10mb.txt" greenhouse en --context
sleep 1
click 1272 300              # the bar of all pages
key ctrl+h
xdotool type --window "$WIN" "quietly gather"; sleep 0.2
click 240 114
xdotool type --window "$WIN" "calmly collect"
click 240 80
key ctrl+a
xdotool type --window "$WIN" "curious painter"; sleep 0.6
key Return
move 700 500
shot editor_context.png
quit

# 7. Fonts and styles: a formatted document, with its title selected.
python3 "$ROOT/scripts/make_styled_sample.py" "$WORK/garden.habad"
start "$WORK/garden.habad" greenhouse en
click 200 125
key Home
key shift+End
move 700 600
shot editor_styles.png
quit

# 8. The dictionaries with favorites, and the list of fonts, in the dark theme.
SETTINGS=', "spelling": "en_US", "spelling_favorites": "en_US en_GB de_DE fr_FR"'
start "$WORK/garden.habad" dark en
click 915 47
move 850 190
shot editor_dictionaries.png 620x470+660+0
key Escape
click 225 47
xdotool type --window "$WIN" "dejavu se"; sleep 0.5
shot editor_fonts.png 620x470+0+0
key Escape
quit
