# Performance: C++ editor vs Python editor

Both editors edit the same documents through the same multithreaded C++ engine (`habagfx`). This comparison measures
what differs: the editor layer around the engine. That covers start-up, memory, and how quickly each editor responds
to input while you orbit, sculpt, pan or type.

## Summary

| Area | C++ editor is … |
|------|-----------------|
| Start-up (launch → window visible) | **5–8× faster** (0.11–0.14 s vs 0.65–0.93 s) |
| Memory after start-up | **about half** (39–57 MiB vs 84–115 MiB) |
| 3D viewport: orbit, sculpt, redraw | **1.5–3.9× faster per event** (e.g. 11 ms vs 44 ms orbiting a 5k-triangle model) |
| 2D canvas with 800 shapes: pan and zoom | **1.5× faster per event** |
| Live presentation preview | **50–900× faster**, and the C++ time barely grows with document size |
| Renders and exports (engine work) | **the same**: both call the same library |

Viewport rendering is multithreaded engine work in both editors, so the gap is largest for small scenes, where the
editor's own per-frame overhead dominates. As scenes grow, both converge towards the engine's render time.

## Results

Measured 2026-12-31 on Intel(R) Xeon(R) Processor @ 2.60GHz (16 hardware threads), Linux-6.18.44-fc-v5701-x86_64-with-glibc2.39, Python 3.12.3 / Tk 8.6, engine `habagfx 1.0.0 (habab 1.0)` (16 threads), viewport 960×600 in both editors. Medians; lower is better.

**Start-up and memory** (launch → window visible; resident memory after 2 s idle)

| Document | C++ start | Python start | Ratio | C++ RSS | Python RSS |
|---|---:|---:|---:|---:|---:|
| demo presentation (.haba) | 111 ms | 925 ms | 8.3× | 39 MiB | 84 MiB |
| 3D model, 82k triangles (.habab) | 136 ms | 649 ms | 4.8× | 57 MiB | 115 MiB |

**3D viewport** (per input event, including engine render and display)

| Mesh | Orbit C++ | Orbit Python | Ratio | Sculpt C++ | Sculpt Python | Ratio | Redraw C++ | Redraw Python | Ratio |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 5,120 triangles | 11.4 ms | 44.2 ms | 3.9× | 8.6 ms | 24.3 ms | 2.8× | 11.6 ms | 42.6 ms | 3.7× |
| 20,480 triangles | 18.7 ms | 45.9 ms | 2.5× | 12.6 ms | 26.9 ms | 2.1× | 18.5 ms | 45.5 ms | 2.5× |
| 81,920 triangles | 19.4 ms | 50.8 ms | 2.6× | 12.9 ms | 29.2 ms | 2.3× | 19.1 ms | 51.5 ms | 2.7× |
| 327,680 triangles | 53.5 ms | 85.4 ms | 1.6× | 32.3 ms | 48.1 ms | 1.5× | 54.0 ms | 83.4 ms | 1.5× |

**2D canvas** (800 shapes, per input event)

| Action | C++ | Python | Ratio |
|---|---:|---:|---:|
| Pan (Shift+drag) | 25.4 ms | 37.0 ms | 1.5× |
| Wheel zoom | 29.3 ms | 43.3 ms | 1.5× |

**Presentation editor** (live WYSIWYG preview)

| Document | Preview rebuild C++ | Python | Ratio | Keystroke→screen C++ | Python | Ratio |
|---|---:|---:|---:|---:|---:|---:|
| 7 styled lines | 2.7 ms | 141 ms | 52.2× | 2.1 ms | 277 ms | 132.4× |
| 126 styled lines | 2.7 ms | 2,449 ms | 897.1× | 2.8 ms | 4,966 ms | 1800.7× |
| 2002 styled lines | 7.4 ms | not run (> 200 lines) | – | 7.1 ms | not run | – |

**Engine parity:** ray-traced 640×360 render, 8 samples/pixel, of the 82k-triangle mesh (same library, called from each language): C++ (`habab-tool`, incl. process start) 399 ms, Python (ctypes, in-process) 337 ms.

## Why the numbers differ

* **Start-up:**
  - **Python:** the Python editor starts an interpreter and imports Tk, numpy, requests, selenium (no longer a dependency since v1.8) and its own modules
    before it can show a window.
  - **C++:** the C++ editor is one executable that opens its window straight away.
* **Getting a frame on screen:**
  - **Python:** for every viewport frame the Python editor converts the engine's RGBA buffer to PPM. Tk then decodes
    it into a new `PhotoImage` and copies it to the X server. This is why a plain redraw of a small 5k-triangle scene
    costs 43 ms in the Python editor, against 12 ms in the C++ editor, although the engine render is the same.
  - **C++:** the C++ editor draws into its framebuffer and shows it through X11 shared memory (MIT-SHM).
* **Presentation preview:**
  - **Python:** the Python editor rebuilds the styled preview synchronously on every keystroke. Each rebuild creates a
    new Tk named font for every styled line (`editor.py`, `_apply_styles`), which costs about 17–20 ms per line: 2.5 s
    for a 126-line document. A 2,000-line document would take about 35 s per keystroke, so the harness skips it.
  - **C++:** the C++ editor reuses cached glyphs, rebuilds the preview in a few milliseconds even for 2,000 lines, and
    debounces the rebuild by 250 ms while you type. The table compares it with an immediate rebuild, to match what the
    Python editor does.
* **Sculpting:**
  - **Both editors:** a stroke makes the same 25 dabs over the same 45 mouse events.
  - **Between dabs:** only the brush ring moves. The C++ editor repaints it over the cached frame, and the Python
    editor moves a canvas oval.

## Issues found and fixed in the C++ editor while benchmarking

* **Crash on large presentations:** `HabaParser` used `std::regex` patterns that libstdc++ evaluates recursively. A
  presentation of about 2,000 lines overflowed the stack. This affected both C++ editors, `cli_editor` and
  `haba-converter`. It now uses plain substring search, and a regression test parses a 600 KB document.
* **Needless 3D re-renders in sculpt mode:** every mouse move re-rendered the whole scene just to move the brush ring.
  The ring is now an overlay, which cut sculpt-stroke events on the 328k-triangle model from 60 ms to 32 ms.

The Python preview cost is reported but not changed here. Reusing fonts per style, and debouncing the rebuild as the
C++ editor does, would remove most of it.

## Method

See [`bench/README.md`](../bench/README.md). In brief:
- **Same inputs:** both editors get the same documents and a 960×600 viewport.
- **Same engine build:** the Python editor loads the same `libhabagfx.so`.
- **Same event sequences:** each editor's real event handlers receive the same synthetic events.
- **What is timed:** every event is timed until the frame has been drawn by the X server.
- **Start-up:** cold start-up is timed from process launch until the first window is visible, median of 5 runs.
- **Memory:** resident memory is sampled after 2 s idle.
- **Reproducing:** `python3 bench/run_editor_benchmarks.py --build src/c/build --python <venv python>`. Raw data is in
  `bench/results/latest.json`.

The measurements are from a 16-thread Xeon VM with a software X server, so absolute times will differ on other
machines. The ratios are the meaningful part. The Windows (Win32) and macOS builds were not benchmarked.
