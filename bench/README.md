# Editor benchmarks: C++ vs Python

Measures the native C++ editor (`src/c/editor/native`, X11) against the Python/Tk editor
(`src/p`) on the same machine, engine build, documents and viewport size. Results and analysis:
[`docs/performance_comparison.md`](../docs/performance_comparison.md).

```bash
cmake -S src/c -B src/c/build -DCMAKE_BUILD_TYPE=Release
cmake --build src/c/build --target gui_editor editor_bench habab-tool habagfx
python3 -m venv /tmp/haba-venv && /tmp/haba-venv/bin/pip install numpy requests requests-oauthlib keyring selenium
python3 bench/run_editor_benchmarks.py --build src/c/build --python /tmp/haba-venv/bin/python
```

Needs Linux with an X display and `xdotool`. Don't use the display while the benchmark runs
(about 3 minutes): windows open and close, and input events would disturb the timings.

| File | Role |
|------|------|
| `make_bench_docs.py` | Writes the test documents through the engine: ico spheres with 5k/20k/82k/328k triangles, a 2D canvas with 800 shapes, and presentations with 7/126/2002 styled lines. |
| `bench_python_editor.py` | In-process harness: builds the real Tk editor widgets and calls their real event handlers. After each event it runs `update()` (idle renders and redraws) plus an X round trip. |
| `../src/c/bench/editor_bench.cpp` | The same event sequences for the native editor views in a real X11 window. After each event it runs one event-loop iteration (repaint, MIT-SHM present with `XSync`, pending X events). Build target `editor_bench`; not built by default. |
| `run_editor_benchmarks.py` | Runs both harnesses. It also measures cold start-up (launch until a window of the process is visible) and resident memory after 2 s idle, five runs each, plus engine parity (the same ray trace called from both languages). Writes `results/latest.json` and `results/latest.md`. |

Method notes:
- **Same engine build:** the Python editor loads `libhabagfx.so` from the given build directory (`HABAGFX_LIB`).
- **Same viewport:** each harness resizes its window until the 3D/2D viewport is exactly 960×600.
- **Same input:**
  - Orbit: right-drag, 4 px per event.
  - Sculpt: 45 moves of 6 px across the sphere with the Draw brush. Both editors use the same dab-spacing rule and make the same 25 dabs.
  - 2D pan: Shift+drag. 2D zoom: alternating wheel in/out.
- **Keystrokes:**
  - The Python editor rebuilds the preview synchronously on every keystroke.
  - The C++ editor debounces the rebuild by 250 ms. The table therefore uses the C++ "keystroke + immediate preview rebuild" figure, and `latest.json` also holds the plain keystroke time.
- Medians are reported; `latest.json` also has means, 95th percentiles and sample counts.
