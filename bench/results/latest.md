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
