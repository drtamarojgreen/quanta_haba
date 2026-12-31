# QuantaHaba Graphics: 2D / 3D Modeling, Sculpting, Rendering & Animation

**Design Plan — v1.0**

This document describes the design for adding 2D drawing, 3D modeling, sculpting,
rendering and keyframe animation to the Haba editor, together with the new binary
`.habab` document format.

---

## 1. Goals and Requirements

| # | Requirement | Design response |
|---|-------------|-----------------|
| R1 | 3D modeling | Primitive library (cube, UV sphere, icosphere, plane, cylinder, cone, torus), node transforms, materials, duplication, subdivision, smoothing, OBJ import/export. |
| R2 | Sculpting | Brush engine (Draw, Inflate, Smooth, Flatten, Pinch, Grab) with falloff, strength, radius, invert and X-mirror symmetry, running on parallel vertex loops. |
| R3 | Rendering | (a) Interactive tile-based multithreaded rasterizer for the viewport; (b) multithreaded BVH ray tracer for final renders (shadows, reflections, AA). PNG output. |
| R4 | Animation | Keyframe tracks per property with Step / Linear / Ease / Smooth (Catmull-Rom) interpolation, a timeline with playback, onion skinning (2D) and frame-sequence export. |
| R5 | 2D graphics | Vector document: layers; rectangle, ellipse, line, polyline/freehand, polygon shapes; fill/stroke/opacity; anti-aliased, multithreaded rasterizer. |
| R6 | Binary `.habab` format | Versioned, chunked, little-endian, CRC-32 protected container (Section 5). |
| R7 | Integration tools remain | LLM Assistant, External Models (OAuth), Run Script, HTML export and Git stay in the menu bar in every mode. The new `habab-tool` CLI and the ctypes Python API add 3D development tooling. |
| R8 | Presentation editor becomes a menu option | The existing text/WYSIWYG `.haba` editor is one of several workspaces, reached via **View ▸ Presentation Editor** or by creating or opening a presentation. |
| R9 | File ▸ New prompts for a type | Modal dialog: Presentation, 2D, 3D, 2D Animation, 3D Animation. |
| R10 | C++ with multithreading | All geometry, sculpting, rasterization, ray tracing, animation evaluation and I/O run in a C++17 library (`libhabagfx`) using a shared work-stealing-style thread pool. |

### Non-goals (v1)
* GPU (OpenGL/Vulkan) rendering — the software engine keeps the build dependency-free
  and portable; the renderer interface can gain a GPU backend later.
* Dynamic topology sculpting, UV unwrapping, textures, skeletal rigs.
* Text shapes in 2D documents.

---

## 2. Architecture Overview

```
┌──────────────────────────── Python / Tkinter (src/p) ─────────────────────────────┐
│ editor.py  HabaEditor (application shell)                                          │
│   ├── MenuBar (menu.py)  File ▸ New… / Open… / Save / Save As…  View ▸ …          │
│   ├── Presentation workspace (existing raw text + WYSIWYG + script panels)        │
│   └── Graphics workspace                                                           │
│         ├── graphics_editor_3d.py  Editor3D  (model / sculpt / render / animate)  │
│         ├── graphics_editor_2d.py  Editor2D  (draw / animate)                     │
│         ├── timeline_widget.py     Timeline  (shared by 2D & 3D animation)        │
│         └── new_file_dialog.py     NewFileDialog                                   │
│ habagfx.py  ── ctypes binding ──────────────────────────────────┐                  │
└──────────────────────────────────────────────────────────────────┼─────────────────┘
                                                                   │ C ABI (habagfx_c.h)
┌──────────────────────────── C++17 (src/c/graphics) ─────────────▼─────────────────┐
│ Document ── Scene3D (meshes, nodes, materials, camera, lights)                    │
│          ── Canvas2D (layers, shapes)                                              │
│          ── Timeline (fps, range, tracks → keyframes)                             │
│          ── UndoStack (serialized snapshots)                                       │
│ Mesh / Primitives / MeshOps (normals, subdivide, smooth, OBJ)                      │
│ Sculpt  (brush engine)                                                             │
│ Rasterizer3D (tile binning) · RayTracer (BVH) · Rasterizer2D (scanline AA)         │
│ HababIO (binary format) · ImageIO (PNG/PPM)                                        │
│ ThreadPool (parallelFor)                                                           │
└────────────────────────────────────────────────────────────────────────────────────┘
   habab-tool (CLI)  — info / new / validate / render / render-seq / export-obj / import-obj
```

**Why a C ABI + ctypes?** It needs no extra build dependencies (such as pybind11), ctypes
releases the GIL during foreign calls so C++ worker threads and long renders do not
freeze the Tk event loop, and the same shared library serves the CLI, the tests and
user scripts.

---

## 3. C++ Engine Design (`src/c/graphics`)

### 3.1 Threading (`ThreadPool.h/.cpp`)
* One process-wide pool sized to `std::thread::hardware_concurrency()` (overridable by
  `HABAGFX_THREADS` or `hg_set_thread_count`).
* `parallelFor(begin, end, grain, fn(lo, hi))`: the range is split into chunks claimed by
  an atomic counter; the calling thread participates, so nested or small calls never
  deadlock and small ranges run inline.
* Used by: normal recomputation, sculpt brushes, vertex transform, triangle binning,
  3D tile rasterization, ray-traced tiles, 2D row bands, subdivision edge splitting.
* Determinism: every parallel loop writes disjoint outputs (tiles, rows, vertices). Ray
  tracer RNG is seeded per pixel, so renders are reproducible regardless of thread count.

### 3.2 Math (`GfxMath.h`)
`Vec2`, `Vec3`, `Vec4`, `Mat4` (column-major, right-handed, Y-up), Euler (XYZ, degrees) to
matrix, `lookAt`, `perspective`, `inverse`, ray/triangle (Möller–Trumbore) and ray/AABB
slab tests.

### 3.3 Mesh (`Mesh.h/.cpp`)
* Indexed triangle mesh: `positions`, `normals`, `indices` (uint32).
* Primitives with a detail parameter: cube, plane, UV sphere, icosphere (recommended
  for sculpting), cylinder, cone, torus.
* Operations: `recomputeNormals` (parallel, area-weighted); `subdivide` (1→4 midpoint
  split with shared edge midpoints); `laplacianSmooth`; `bounds`; `buildAdjacency`
  (CSR vertex-neighbour lists, cached and invalidated by topology changes);
  OBJ read/write.
* Meshes are held by `std::shared_ptr`, so evaluated animation frames copy scenes cheaply.

### 3.4 Scene (`Scene3D.h/.cpp`)
* `Node { id, name, meshId, material, translate, rotateEuler, scale, visible }`
* `Material { baseColor RGBA, roughness, metallic, emission }`
* `Camera { position, target, up, fovY, near, far }` with orbit, pan, dolly and
  frame-all helpers.
* `Light { type (directional|point), color, intensity, vector }`; a default three-point rig.

### 3.5 Sculpt Engine (`Sculpt.h/.cpp`)
A stroke sample = (node, world hit point, world normal, radius, strength, flags).
1. Transform the hit point and normal into mesh-local space (radius divided by mean scale).
2. Parallel pass over vertices: `d = |v - c|`; skip if `d > r`; falloff
   `f = (1 - (d/r)²)²`.
3. Brush kernels:
   * **Draw** – displace along the stroke normal: `v += n · s · f · r · k`.
   * **Inflate** – displace along each vertex normal.
   * **Smooth** – move toward the neighbour average (reads a snapshot, so it is order-independent).
   * **Flatten** – move toward the plane through `c` with normal `n`.
   * **Pinch** – pull tangentially toward `c`.
   * **Grab** – translate by the drag delta, weighted by falloff.
   * **Crease** – pinch plus push along the normal, for sharp valleys (ridges when inverted).
4. `invert` negates the displacement; `symmetryX` reruns with a mirrored centre and normal.
5. Normals are recomputed in parallel after each dab.

The UI calls `hg_undo_push` at stroke start, so a whole stroke is one undo step.

### 3.6 Rasterizer (`Rasterizer3D.h/.cpp`) — interactive viewport
1. **Vertex stage** (parallel per mesh): world position, world normal, clip position.
2. **Clip & setup**: near-plane clipping (Sutherland–Hodgman on one plane), perspective
   divide and viewport transform. Triangles are rasterized two-sided, so open meshes
   (planes, sculpted shells) stay visible from behind; deferred shading keeps the extra
   cost low. An "auto-smooth" rule swaps vertex normals deviating more than 45° from the
   face normal for the face normal, so welded hard-edged meshes (cubes, cylinder caps)
   shade crisply.
3. **Binning** (parallel, per-thread bins merged): 64×64 pixel tiles.
4. **Tile raster** (parallel over tiles): edge functions, a 32-bit float depth buffer and a
   visibility buffer (triangle id + perspective-correct barycentrics). Each pixel is then
   shaded once (deferred).
5. **Shading modes**: `Solid` (studio clay), `Lit` (Blinn-Phong materials and lights),
   `Normals`, plus overlays `Wireframe`, `Grid` and `Selection outline`.

Output is RGBA8, written straight into a caller-supplied buffer (no copies across the ABI).

### 3.7 Ray Tracer (`RayTracer.h/.cpp`) — final render
* Flattens the evaluated scene to world-space triangles and builds a binned-SAH BVH.
* Tiles of 32×32 are distributed by the thread pool; each pixel takes `samples`
  stratified jittered primary rays.
* Shading: Blinn-Phong direct lighting with shadow rays, metallic reflections
  (roughness-blurred) to `maxDepth`, emission, sky-gradient environment, optional
  ambient occlusion and ground plane.
* A cancellation flag and a progress counter (atomic) are exposed to the UI.

### 3.8 2D Canvas & Rasterizer (`Canvas2D.h/.cpp`, `Rasterizer2D.h/.cpp`)
* `Layer { id, name, visible, locked, opacity }`
* `Shape { id, layerId, type, points, closed, fill, stroke, strokeWidth, opacity,
  transform (tx, ty, rotation°, sx, sy) }`
* Rectangle and ellipse store `(x, y, w, h)`; line/polyline/polygon store point lists.
* Geometry: shapes are flattened to polygons (ellipse to 64 segments). Strokes become
  consistently-oriented quads plus round-join discs, unioned by the non-zero winding rule.
* Scan conversion: exact horizontal span coverage × 4 vertical sub-scanlines (16 levels
  of anti-aliasing), with premultiplied "source-over" compositing.
* Parallelism: edges are prepared once per shape; the image is split into row bands
  rendered concurrently (every band composites all shapes in order, so it stays correct).
* View transform (zoom and pan) and onion skinning (previous/next frames tinted and
  faded) are handled in C++.

### 3.9 Animation (`Animation.h/.cpp`)
* `Timeline { fps, startFrame, endFrame, tracks }`
* `Track { targetKind (Node|Material|Camera|Shape), targetId, property, keys }`
* `Key { frame (float), value, interp (Step|Linear|Ease|Smooth) }`
* Properties: `TX TY TZ RX RY RZ SX SY SZ` (nodes and shapes), `R G B A` (material and
  shape fill), `OPACITY`, camera `POS XYZ / TARGET XYZ`.
* Evaluation: binary search for the surrounding keys; the interpolant is chosen by the
  left key. Smooth uses Catmull-Rom with clamped end tangents.
* `Document::evaluate(frame)` returns an evaluated copy (Scene3D with shared meshes, or
  Canvas2D) that the renderers consume, so scrubbing never mutates authoring data.
* Editing rule: changing an animated channel in the UI updates or inserts a key at the
  current frame ("auto-key on animated channels"). **Key** buttons key all transform
  channels.

### 3.10 Undo (`Document`)
Snapshots are in-memory `.habab` serializations (reusing the format code path); the
stacks are capped at 40 entries. This is robust for every operation type with no
per-command undo code.

---

## 4. C ABI (`habagfx_c.h`)

All functions are `extern "C"`, take an opaque `HgDoc*`, return `int` status or ids
(`< 0` = error), and set a thread-local message readable through `hg_last_error()`.
Groups:

* **Library**: `hg_version`, `hg_thread_count`, `hg_set_thread_count`, `hg_last_error`
* **Document**: `hg_doc_new`, `hg_doc_free`, `hg_doc_load`, `hg_doc_save`, `hg_doc_type`,
  `hg_doc_info_json`, `hg_undo_push`, `hg_undo`, `hg_redo`
* **3D**: nodes (add primitive, list, name, transform, material, visibility, duplicate,
  delete), mesh ops (stats, subdivide, smooth), camera (get/set/orbit/pan/zoom/frame),
  `hg3_pick`, `hg3_project`, `hg3_sculpt`, `hg3_render`, `hg3_raytrace`,
  `hg3_export_obj`, `hg3_import_obj`
* **2D**: canvas size/background, layers, shapes (add, get/set style, transform, points,
  reorder, delete), `hg2_hit_test`, `hg2_shape_bounds`, `hg2_render`
* **Animation**: `hg_time_get/set`, `hg_key_set`, `hg_key_delete`, `hg_key_frames`,
  `hg_track_exists`, `hg_eval_property`
* **Output**: `hg_write_png`, `hg_render_sequence`, `hg_rgba_to_ppm` (parallel RGBA→PPM
  packing for the Tk viewport)
* **Threads**: `hg_doc_clone` gives a worker thread its own document (meshes are shared
  copy-on-write), and `hg_job_progress` / `hg_job_cancel` report on and stop long renders.

---

## 5. `.habab` Binary Format (v1.0)

All integers are little-endian; floats are IEEE-754 binary32; strings are `u32 byteLength`
followed by UTF-8 bytes (not NUL-terminated).

### 5.1 File header (32 bytes)
| Offset | Type | Field |
|-------:|------|-------|
| 0 | u8[8] | Magic `89 48 41 42 41 42 0D 0A` (`\x89HABAB\r\n`) — detects text-mode mangling |
| 8 | u16 | Major version (1) — readers reject an unknown major |
| 10 | u16 | Minor version (0) — additive changes only |
| 12 | u8 | Document type: 1 = 2D, 2 = 3D, 3 = 2D Animation, 4 = 3D Animation |
| 13 | u8 | Flags (reserved, 0) |
| 14 | u16 | Reserved (0) |
| 16 | u32 | Chunk count (excluding `HEND`) |
| 20 | u32 | CRC-32 of bytes 0–19 |
| 24 | u8[8] | Reserved (0) |

### 5.2 Chunks
`u8[4] tag · u32 payloadLength · payload · u32 CRC-32(tag ‖ payload)`

Readers skip unknown tags (forward compatibility) and fail on a CRC mismatch (integrity).

| Tag | Payload |
|-----|---------|
| `META` | u32 n, n × (string key, string value) |
| `MESH` | u32 id, string name, u32 vCount, f32[3v] positions, f32[3v] normals, u32 tCount, u32[3t] indices |
| `NODE` | u32 id, string name, i32 meshId, f32[3] translate, f32[3] rotateEuler°, f32[3] scale, u8 visible, f32[4] baseColor, f32 roughness, f32 metallic, f32 emission |
| `CAMR` | f32[3] position, f32[3] target, f32[3] up, f32 fovY, f32 near, f32 far |
| `LITE` | u32 n, n × (u8 type, f32[3] color, f32 intensity, f32[3] vector) |
| `CNV2` | u32 width, u32 height, f32[4] background |
| `LAYR` | u32 id, string name, u8 visible, u8 locked, f32 opacity |
| `SHP2` | u32 id, u32 layerId, u8 type, u8 closed, f32[4] fill, f32[4] stroke, f32 strokeWidth, f32 opacity, f32[5] transform, u32 n, f32[2n] points |
| `TIME` | f32 fps, i32 startFrame, i32 endFrame |
| `TRAK` | u8 targetKind, u32 targetId, u16 property, u32 n, n × (f32 frame, f32 value, u8 interp) |
| `HEND` | empty; terminates the file |

Ordering: `META`, then 3D chunks (`MESH` before `NODE`) or 2D chunks (`CNV2`, `LAYR` before
`SHP2`), then `TIME`/`TRAK`, then `HEND`. Writers use a temp file plus rename for atomic saves.

---

## 6. Editor / UX Design (Python)

### 6.1 Application shell and menus
```
File        New…  (Ctrl+N) → dialog: Presentation | 2D | 3D | 2D Animation | 3D Animation
            Open… (Ctrl+O)  .haba → Presentation; .habab → 2D/3D editor by header type
            Save (Ctrl+S) · Save As… · Import OBJ… · Export OBJ… · Render Image… ·
            Render Animation… · Exit
Edit        Undo (Ctrl+Z) · Redo (Ctrl+Y)             (routed to the active workspace)
View        Presentation Editor · Graphics Editor
LLM Assistant / External Models / Export  (unchanged integration tools)
Tools       Run Script · Document Info · Git Status/Stage/Commit/Log
Help        Graphics Guide · About
```

### 6.2 3D workspace
* **Left toolbar**: Mode (Object / Sculpt); Add primitive; Duplicate, Delete, Subdivide,
  Smooth; Shading mode; Wireframe and Grid toggles; Render button.
* **Centre**: viewport (PhotoImage fed by `hg3_render`). LMB: select (Object mode) or sculpt
  (Sculpt mode). MMB or RMB drag: orbit. Shift+drag: pan. Wheel: zoom. `F`: frame all.
  A brush ring overlay follows the cursor.
* **Right panel**: outliner (node list); transform fields (T/R/S); material (colour picker,
  roughness, metallic); sculpt brush (type, radius, strength, invert, X-symmetry); mesh stats.
* **Bottom**: timeline (animation documents only) with play/pause, frame slider, range,
  fps, Key buttons and key markers.
* The ray-traced render runs on a Python worker thread (the GIL is released inside C++),
  polls progress, supports Cancel, and shows the result in a window with Save PNG.

### 6.3 2D workspace
* **Tools**: Select/Move, Rectangle, Ellipse, Line, Pen (freehand), Polygon (click points,
  double-click to close).
* Fill/stroke colour pickers, stroke width, opacity, "no fill" toggle; layer list
  (add/delete/show/hide); shape ordering (raise/lower).
* Zoom/pan (wheel, Shift+drag). The selection box comes from `hg2_shape_bounds`.
* Animation documents add the timeline plus onion-skin toggles.

### 6.4 Presentation workspace
The existing widgets are unchanged and re-parented into a frame that the shell shows or
hides, so all existing behaviour (live preview, lint, symbol outline, TODO explorer,
script runner, HTML export) is preserved.

---

## 7. Integration Tools for 3D Development
* `habab-tool` CLI (C++): `info`, `new`, `validate`, `render` (raster or `--raytrace`),
  `render-seq` (animation to PNG sequence), `export-obj`, `import-obj`. Suitable for CI
  and asset pipelines.
* The `habagfx.py` Python API is importable by user scripts for procedural generation.
* OBJ import/export for interchange with external DCC tools.
* LLM Assistant, External Models, Run Script, HTML export and Git remain in every workspace.

---

## 8. Performance Targets
| Scenario | Target (8+ cores) |
|----------|-------------------|
| Viewport 960×640, 100k triangles | < 30 ms |
| Sculpt dab on 40k-vertex mesh incl. normals | < 5 ms |
| Ray trace 640×480, 4 spp, 20k triangles | < 2 s |
| 2D render 1280×720, 200 shapes | < 20 ms |
| Save/load 40k-vertex mesh | < 20 ms |

The build defaults to `Release` (`-O3`) when no build type is given.

---

## 9. Testing Strategy
* **C++ unit tests** (`tests/c/test_graphics.cpp`, CTest target `GraphicsTests`): thread
  pool coverage, primitives and normals, subdivision counts, sculpt displacement and
  symmetry, keyframe interpolation, `.habab` round-trip, CRC corruption detection,
  unknown-chunk skipping, raster coverage, ray tracer hit, 2D AA coverage, PNG signature.
* **Python tests** (`tests/p/test_habagfx.py`, `tests/p/test_graphics_editors.py`): binding
  round-trips, render buffers, New-file dialog choices, and menu wiring. They are skipped
  when the library has not been built.
* **CLI smoke tests** via CTest (`habab-tool new/info/render`).

---

## 10. Implementation Phases
1. Thread pool, math, mesh, primitives, `.habab` I/O, unit tests.
2. Rasterizer3D, camera, picking, sculpt engine.
3. Ray tracer, PNG writer, `habab-tool`.
4. Canvas2D + Rasterizer2D.
5. Animation timeline and evaluation; sequence rendering.
6. C ABI and ctypes binding.
7. Python shell refactor: File ▸ New dialog, View menu, Open/Save routing.
8. Editor3D, Editor2D, Timeline widgets.
9. Tests, docs and packaging (`package_haba.sh` ships `libhabagfx` and `habab-tool`).

## 11. Risks & Mitigations
| Risk | Mitigation |
|------|------------|
| Software rendering too slow on huge meshes | Tile binning + threads; the viewport renders at reduced resolution while dragging. |
| Library not built when the editor launches | The binding raises a clear error; the graphics workspace shows build instructions, while the presentation editor keeps working. |
| File format evolution | Major/minor versioning, skippable chunks, CRCs. |
| Thread-safety across the ABI | The document is not internally locked; the UI serializes calls to a document. Final renders operate on an evaluated snapshot copy. |

---

## 12. Implementation Status (v1.0)

All phases in Section 10 are implemented.

| Area | Location |
|------|----------|
| Engine (C++17) | `src/c/graphics/` — `ThreadPool`, `GfxMath`, `Mesh`, `Scene3D`, `Canvas2D`, `Animation`, `Document`, `HababIO`, `ImageIO` (PNG with LZ77 + fixed-Huffman deflate), `Render3D`, `RayTracer`, `Render2D`, `Sculpt`, `habagfx_c` |
| CLI | `src/c/graphics/habab_tool.cpp` → `habab-tool` |
| Python binding | `src/p/habagfx.py` |
| UI | `src/p/new_file_dialog.py`, `graphics_common.py`, `graphics_editor_3d.py`, `graphics_editor_2d.py`, `timeline_widget.py`; shell integration in `editor.py` / `menu.py` |
| Tests | `tests/c/test_graphics.cpp` (25 cases, CTest `GraphicsTests`), CTest CLI smoke tests, `tests/p/test_habagfx.py`, `tests/p/test_graphics_editors.py` |

### Measured performance (16 hardware threads, Release build)
| Scenario | Target | Measured |
|----------|--------|----------|
| Viewport 960×640, ~98k triangles, Lit + selection outline | < 30 ms | 26 ms |
| Sculpt dab on 41k-vertex mesh with X symmetry, incl. normals | < 5 ms | 2.3 ms |
| Ray trace 640×480, 4 spp, 7.4k triangles | < 2 s | 0.15 s |
| 2D render 1280×720 (demo scene) | < 20 ms | 11 ms |
| Save 41k-vertex + 8k-vertex scene | < 20 ms | 10 ms |
| Undo snapshot of the same scene | — | 9 ms |
| RGBA → PPM for the Tk viewport (960×640) | — | 0.9 ms |

### Design decisions made during implementation
* **Viewport vs. animated camera:** the viewport always uses the free navigation camera.
  Camera keys (the **◆ Camera** button) drive final renders and `Render Animation` only,
  so scrubbing never fights the user's navigation.
* **Auto-key rule:** editing a channel that already has a track writes a key at the current
  frame; editing an un-animated channel changes the rest value. **◆ Key** keys all transform
  channels of the selection.
* **Undo keeps the view:** undo/redo restores document snapshots but preserves the current
  viewport camera.
* **Default sculpt base:** new 3D documents start with an icosphere (level 4, 2,562
  vertices). **Subdivide** adds resolution for finer sculpting (4× triangles per step,
  with a confirmation above 1.5M triangles).

---

## 13. Settings: Colour Themes & Internationalization (v1.1)

| Module | Responsibility |
|--------|----------------|
| `src/p/settings.py` | `Settings` persists `theme` and `language` in `~/.quanta_haba/settings.json` (`QUANTA_HABA_CONFIG_DIR` overrides it). Invalid or corrupt values fall back to defaults, and unknown keys are preserved. |
| `src/p/themes.py` | Four palettes of named colour roles; `apply_theme(root, key)` recolours the live widget tree and installs option-database defaults plus `clam` ttk styles for widgets created later. |
| `src/p/i18n.py` | `tr()` gettext-style lookup with English fallback, `N_()` marker, system-locale detection, and JSON catalogs in `src/p/locales/`. |
| `src/p/settings_dialog.py` | **File ▸ Settings…** dialog with a live theme preview. |
| `scripts/i18n_extract.py` | AST-based string extraction; `--check` reports missing entries and `{placeholder}` mismatches, and `--update` syncs catalogs. |

**Theme roles.** Widgets are coloured by Tk class unless they declare a role with `themes.set_role()`:
`accent`, `key`, `heading`, `secondary`, `muted`, `status`, `canvas`, `paper` (the WYSIWYG page preview stays
black-on-white), and `skip` (colour swatches and rendered viewports). Push-button toggles use a per-theme
`toggle_on` colour chosen to contrast with the button text, because Tk cannot recolour the text of selected toggles.

**Live language switching.** `HabaEditor.retranslate()` rebuilds the menu bar, relabels the presentation
workspace, and recreates the graphics editor around the same `habagfx.Document`, keeping its dirty flag, selection and
frame. Internal values (tool, brush and shading names) remain English; only their display text is translated.

**Coverage.** All menus, the presentation workspace labels, File ▸ New, Settings, the 2D/3D editors, the timeline,
render dialogs and their messages (315 strings) are translated into es/fr/de/ja. Not yet translated: the pre-existing
LLM demo window's body and the OAuth profile dialogs (their menus are translated), plus document content such
as the default layer name, which is stored in the file.

## 14. Hardening after review (v1.1)

An independent code review plus ASan/UBSan/TSan builds and a mutation fuzzer (which fixes up CRCs, then
loads and renders through all three renderers) led to the following changes:
* The loader rejects NaN/inf and validates `TIME` (fps, frame range), `CNV2` (≤ 16384 px) and `CAMR` (fov, clip planes).
  The writer refuses to save non-finite data, so every saved file can be reopened.
* All C ABI setters reject non-finite input. Allocation-heavy entry points are wrapped, so no C++ exception
  crosses into Python. Undo skips unreadable snapshots instead of stalling.
* Float→int conversions in the renderers go through NaN- and range-safe `toIntClamped`, and keyframe evaluation is NaN-safe.
* `ThreadPool` supports concurrent submitters (a background render no longer blocks viewport redraws), propagates
  chunk exceptions to the caller after cleanup, and reads its worker count under the resize lock.

---

## 15. C++ (Win32) Editor Parity (v1.2)

The Win32 GUI editor provides the same features as the Python editor: graphics workspaces, File ▸ New prompt,
presentation editor as a menu option, settings, themes and i18n.

**Layering**
| Layer | Location | Notes |
|-------|----------|-------|
| Engine | `src/c/graphics` (`habagfx_core`) | Linked statically. Engine file I/O now uses UTF-8 paths (`std::filesystem::u8path`), so non-ASCII file names work on Windows. |
| Editor core (portable) | `src/c/app` (`haba_app`) | `Json`, `I18n` (same `src/p/locales/*.json`), `Themes` (generated from `src/p/themes.py` by `scripts/gen_theme_table.py`), `Settings` (same `settings.json`), `Session`, `Viewport3D`, `Canvas2DEditor` and `TimelineModel`, all C++ ports of the Python interaction logic. Unit-tested in `tests/c/test_app.cpp` on Linux and, under Wine, on Windows. |
| Win32 UI | `src/c/editor/win32`, `src/c/editor/gui_editor.cpp` | Unicode (W) APIs throughout. Owner-drawn, themed buttons/toggles/swatches and menus; `WM_CTLCOLOR*` theming; RichEdit text areas with multi-level undo; per-run font fallback for glyphs missing from the UI font (e.g. CJK names, ▶ ◆ ▾). |

**Behaviour shared with the Python editor**
* Menus: File (New/Open/Save/Save As/Import-Export OBJ/Render Image/Render Animation/Settings/Exit), Edit (Undo/Redo, Find,
  macros), View (Presentation Editor / Graphics Editor), LLM Assistant, External Models, Export, Tools (Document Info,
  Settings, Git), Help.
* The same auto-key rule, undo-per-stroke sculpting, dab spacing, view-plane moves, onion skins, background ray tracing
  (cloned document and worker thread, with progress and cancel) and unsaved-changes prompts.
* Live language switching rebuilds menus and workspaces around the same `Session`, keeping unsaved state.

**Pre-existing issues fixed so the editor builds and runs**
* The old `gui_editor.cpp` did not compile: functions were defined inside the window procedure.
* `OAuthClient` needed OpenSSL on Windows (unavailable to the toolchain), while on Linux SHA-256 and base64url were stubs
  that returned their input, which broke PKCE. Both now use `core/Crypto.cpp`, verified against NIST and RFC 7636 vectors.
* The Windows credential code stored a pointer to a destroyed temporary string.

**Not covered:** the Python-only *Run Script* (JavaScript runner; Node.js since v1.8) and the Quanta Tissu demo window have no C++
counterpart, as before. *Configure Profiles…* still explains how to edit `oauth_profiles.json`, as the original did.

## 16. Native C++ Editor on Linux and macOS (v1.3)

The C++ editor is the default editor on every platform, and the installers install it by default. The Python/Tk
editor is an opt-in extra (`install.sh --with-python`, `install.ps1 -WithPython`). Linux and macOS run the editor
natively: no Wine and no third-party GUI library (Qt was ruled out for licensing reasons).

**Approach: own toolkit with thin OS backends.** Every widget is drawn in portable C++ into a 32-bit software
framebuffer. A backend only opens windows, shows the framebuffer, delivers input, and provides the clipboard,
timers and glyph bitmaps. This keeps the per-OS code small (one file each) and makes every editor view
testable without a display.

| Layer | Location | Notes |
|-------|----------|-------|
| Platform interface | `src/c/ui/Platform.h` | `Platform` (windows, `pump(timeout)`, clipboard, text), `PlatformWindow` (`present`, title, cursor, min size), `WindowEvents`, `TextRasterizer`. The shortcut modifier is reported as `ctrl` (⌘ on macOS). |
| Painter | `src/c/ui/Painter.*` | Clipping and translation stack; fills, alpha blends, lines (width, dotted), polylines, ellipses, scan-line polygons, scaled RGBA images; UTF-8 text with a process-wide glyph cache, measuring, eliding and word wrap. |
| Toolkit | `src/c/ui/Toolkit.*`, `Widgets.*` | Widget tree (owning), `Window` (focus, capture, hover, popups, shortcuts, Tab traversal, modal `exec()` that blocks and dims owners), `Application` (timers, posted calls). Widgets: Label, Button (push/toggle/swatch/check/radio), LineEdit, TextEdit (multi-line, per-line styles, undo/redo, find), ListBox, ComboBox, Slider, ProgressBar, GroupBox, TabWidget, ScrollArea, MenuBar + popup menus, Canvas. Theme colours come from the shared palettes (`haba::color`). |
| X11 backend | `src/c/ui/platform/X11Platform.cpp` | Xlib with MIT-SHM `XShmPutImage`, falling back to `XPutImage` and to per-pixel conversion for unusual visuals. XIM/XIC text input (dead keys, IMEs). `CLIPBOARD` ownership plus `UTF8_STRING`/`STRING`/`TARGETS` and `INCR` reads. `WM_DELETE_WINDOW`, `_NET_WM_NAME`, transient dialogs, and focus taken on map (works without a window manager). Non-fatal X error handler. Text uses FreeType glyphs, with fonts chosen by fontconfig (`FcFontSort`) and per-character fallback, e.g. Noto Sans, then Noto CJK / WenQuanYi for 日本語. |
| Cocoa backend | `src/c/ui/platform/CocoaPlatform.mm` | NSWindow plus a flipped NSView drawing the framebuffer as a `CGImage`. NSEvent input, text through `NSTextInputClient`, ⌘ mapped to `ctrl`. `NSPasteboard`. CoreText glyphs with `CTFontCreateForString` fallback. ⌘Q is routed through the editor's unsaved-changes prompt. **Written but not yet compiled or run on macOS.** |
| Headless backend | `src/c/ui/platform/NullPlatform.*` | In-memory windows, fixed-size box glyphs and a scripted event queue for modal dialogs. Used by `tests/c/test_ui.cpp` and selected at run time with `HABA_UI_HEADLESS=1`; the installer uses it for a display-less start-up check. |
| Editor views | `src/c/editor/native/` | `MainWindow.cpp` (menus, shortcuts, workspaces, settings, Git via `fork`/`execvp` without a shell, LLM demo), `PresentationView`, `Editor3DView`, `Editor2DView`, `GraphicsCommon` (timeline, graphics base), `Dialogs` (New, Settings with live theme preview, Render Image/Animation on a worker thread, image viewer, text viewer), and `NativeUi` (message box, prompt, colour picker, file/folder browser). They are line-for-line ports of the Win32 views onto `haba_app`, so behaviour matches. |

**Details worth knowing**
* The 3D/2D viewports are re-rendered only when the controller asks (`requestRender`) or the size changes. Ordinary
  repaints, such as hovering a button, reuse the cached pixels.
* Text widgets claim printable keys, so plain-key shortcuts (F = frame, Tab = mode) never fire while typing. Check boxes
  and radio buttons take Space only, so Enter always reaches a dialog's default button.
* Button labels shrink by up to two pixels before eliding, and wrapped hints size themselves from the translated text,
  so long French/German labels stay readable.
* Settings changes are applied from a posted call, never from inside the dialog's own callbacks, because applying them
  rebuilds the views.
* CMake builds `haba_ui` on non-Windows only. It selects the backend automatically (Cocoa on Apple; X11 when X11,
  Xext, FreeType and fontconfig are found). Otherwise it warns and builds a stub `gui_editor` that lists the packages
  to install. The locale catalogs are copied next to the build-tree binary. Installed layouts find them through
  `../locales`, `../share/quanta-haba/locales` or the bundle's `Resources/locales`.

**Installers**
* `install.sh` checks for (and with `--install-deps` offers to install) the GUI development packages for
  apt/dnf/pacman/zypper/FreeBSD pkg. It builds `gui_editor habab-tool haba-converter` (plus `habagfx` with
  `--with-python`). It rejects a stub build, installs the editor to `share/quanta-haba/bin` with the catalogs, writes
  the `haba-editor` launcher (absolute file arguments, working directory `~/.quanta_haba`, shared with the Python
  editor) and verifies the install with a headless start-up. Re-running without `--with-python` removes a previously
  installed Python editor.
* `install.ps1`: `-NoPython` was replaced by the opt-in `-WithPython`. Upgrading without it removes an earlier Python
  editor install.

**Testing:** `ctest` now also runs `UiTests`: painter/UTF-8 basics, button and text-field input routing, clipboard,
multi-line editing with undo and find, menu bar popups, modal dialogs with scripted input, the 3D workflow (duplicate,
sculpt-mode toggle, undo), drawing a rectangle in the 2D editor, the presentation preview, and the Settings dialog.
The X11 editor was also exercised interactively on a real X server: presentation preview; 3D select/orbit/sculpt/play;
2D drawing, save and open through the file browser; render dialog and image viewer; and a live switch to the Dark
theme and Japanese.

## 17. Keyboard Menu Navigation and Performance Work (v1.4)

**Menus from the keyboard.**

*Native toolkit (`ui/Widgets.*`).* The `MenuBar` is focusable but not click-focusable, so using the menus with the
mouse never moves the keyboard focus away from the document.
* Tab reaches the bar; ←/→/Home/End pick a title; Enter, Space or ↓ open it.
* Window-level access: F10 opens the first menu and Alt+*first letter* opens a menu directly (`Window::menuAccess`).
* Inside an open menu: ↑/↓/Home/End skip separators and disabled items; Enter or Space run the item; ←/→ and
  Tab/Shift+Tab switch to the neighbouring menu with wrap-around (`PopupOptions::onSideways`).
* Esc returns to the bar, and a second Esc restores the previously focused widget. Running an item also restores the
  focus before the action runs, so Undo and Find act on the field you were editing.

*Other editors.*
* **Win32:** native menus ignore Tab, so a thread `WH_MSGFILTER` hook turns Tab/Shift+Tab in `MSGF_MENU` into
  injected →/← key presses (`SendInput`). This was verified under Wine. Posting `WM_KEYDOWN` to the menu window was
  not processed there.
* **Python (Tk on X11):** `menu.enable_menu_tab_navigation()` binds `<Tab>` and `<<PrevWindow>>` on the Menu class to
  `tk::MenuNextMenu`. Menus posted from a menu bar are Tk-internal clones, so the binding calls Tcl with the widget
  path. Native Windows/macOS Tk menus cannot be scripted.

*Tests:* `Ui_MenuBarKeyboardAndTabNavigation` (C++) and `tests/p/test_menu_tab_navigation.py`.

**Issues found by the C++ vs Python benchmark** (`bench/`, results in `docs/performance_comparison.md`):
* **Parser crash:** `HabaParser` (used by both C++ editors, `cli_editor` and `haba-converter`) matched each layer with
  `std::regex` `<tag>([\s\S]*?)</tag>`. libstdc++ evaluates this recursively, roughly one stack frame per character,
  so a presentation of about 2,000 lines crashed with a stack overflow. Layers are now cut out with plain substring
  search, with the same first-match semantics (`HabaParserTest_LargeDocument`, 600 KB).
* **Brush ring re-render:** in sculpt mode every mouse move re-rendered the whole 3D scene just to move the brush ring.
  `Feedback::overlay` now asks for a repaint over the cached frame. The native editor honours it; the Win32 editor
  treats it like `render`, as before.
* **Python preview cost (reported, not changed):** the Python preview rebuild costs about 17 ms per styled line. The
  cause is that `_apply_styles` creates a new Tk named font for every line on every rebuild, and `render_preview` runs
  on every keystroke.

## 18. Multi-Selection, Item Menus and Location Readout (v1.5)

**Engine.**
* `hg3_render_sel(doc, frame, rgba, w, h, mode, flags, const int* selected, int count)` outlines and wire-highlights
  a set of nodes; `selected[0]` is the active one. `hg3_render` is now a one-element wrapper around it.
* The rasterizer keeps one selection flag per node reference, so multi-selection costs one lookup per node rather
  than one per pixel.
* The Python binding's `render3d(selected=...)` accepts an id or a list of ids.

**Controllers (`Viewport3D`, `Canvas2DEditor`, shared by the Win32 and native editors; mirrored in `src/p`).**
* *Selection model:* `selected` stays the active item, so existing callers are unaffected. `selection()` returns the
  active item first and then the others, skipping items that no longer exist, for example after undo.
* *Compatibility:* code that assigns `selected` directly gets a single selection.
* *Selection API:* `setSelection`, `toggleSelect` and `selectAll`.
* *Mouse input:*
  - Shift/Ctrl+click toggles an item.
  - A left drag that starts on empty space is a rubber band (`boxRect()`). In 3D it picks the nodes whose projected
    origin is inside the box; in 2D it picks shapes whose bounds intersect it on visible layers. Modifiers add to the
    selection, and a click without a drag clears it.
  - Dragging a selected item moves the whole selection.
* *Actions that apply to the whole selection:* delete, duplicate (the copies become the selection), visibility,
  material, style, subdivide/smooth, keys, nudge, and raise/lower (which keeps the selected shapes' relative order).
* *Transform fields:* they show the active item. Changing a field applies the same difference to every selected item.
* *Right button:*
  - A press that moves less than 4 px before release returns `Feedback::contextMenu` with the position, and records
    `contextNode()`/`contextShape()`.
  - An unselected item under the cursor becomes the selection; empty space keeps the selection.
  - Past the threshold, the press orbits (3D) or pans (2D) as before. The first few pixels of jitter no longer move
    the camera.
* *Location readout:* the 3D readout intersects the cursor ray with the ground plane (`hoverGrid`). The 2D readout
  converts the cursor to canvas pixels. Hover updates are `Feedback::overlay`, so they never re-render the scene.

**Front ends.**
* *Item menus:*
  - **3D:** object menu (Duplicate, Delete, Show/Hide, Rename… for a single object, Frame Selected, Subdivide, Smooth,
    Colour…, Key Selection / Delete Keys Here when animated, Select All/None); scene menu (Add Object ▸ primitives,
    Import OBJ…, Select All, Frame All); sculpt menu (brushes, Invert, X Symmetry, Object Mode).
  - **2D:** shape menu (Duplicate, Delete, Raise, Lower, Fill/Stroke Colour…, keys, Select All/None); canvas menu
    (Select All, Fit, Actual Size, Background colour…); layer-list menu (Rename, Show/Hide, Lock, Add, Delete).
* *Native toolkit:* `ListBox` gained `multiSelect` (Ctrl toggles, Shift selects a range), `selectedRows()` and
  `onContextMenu`. The readout and rubber band are drawn by `drawLocationReadout`/`drawSelectionBox`.
* *Win32:*
  - `runContextMenu` builds themed owner-drawn popups from `ContextItem` lists.
  - The outliner uses `LBS_EXTENDEDSEL`, and the list boxes handle `WM_CONTEXTMENU`, including Shift+F10 and the menu
    key.
  - The viewport now caches its last frame (`renderPending_`), so overlay-only repaints skip the engine.
  - Side panels no longer use `WS_CLIPCHILDREN`, which left group-box interiors unpainted (black under Wine).
* *Python/Tk:*
  - Button-3 handlers separate a click from a drag, and menus use `tk_popup`.
  - The outliner uses `selectmode=EXTENDED`.
  - The readout is a canvas item in the top-right corner.

**Tests:**
* *C++ controllers:* `App_Viewport3DMultiSelectContextMenuAndGrid` and `App_Canvas2DMultiSelectAndContextMenu`. The
  grid readout is checked against a projected ground point.
* *Native UI:* `Ui_ListBoxMultiSelectAndContextMenu` and `Ui_Editor3DRightClickMenuAndSelectAll`.
* *Python:* `TestEditor3DSelectionAndMenus` and `TestEditor2D.test_multi_select_box_and_right_click`.

## 19. Native BDD Scenarios and SDD Card Expansion (v1.6)

**BDD (`tests/bdd`).**
* *Runner (`bdd.h`):* standard library only. It parses Gherkin (Feature, Background, Scenario, Scenario Outline with
  Examples, tags, data tables, doc strings) and matches steps against `BDD_STEP` definitions written as Cucumber
  expressions or regexes. It reports undefined steps (with a snippet), ambiguous steps and failures with their
  location, and exits non-zero on any problem.
* *Coverage:* 9 features with 70 scenarios (v1.6; 10 features and 78 scenarios with the help feature of §20) drive the parser, script analyzer, `.habab` I/O, animation and timeline,
  the 3D/2D controllers (selection, item menus, location readout, sculpt undo), settings and languages, the toolkit
  menu bar (headless), and the OAuth profile store.
* *Builds:* CMake target `bdd_tests` (CTest `BddTests`, non-Windows), plus a standalone `tests/bdd/Makefile`.

**SDD (`tests/sdd`).**
* *Harness:* `fact_utils.h` gained a `Card` ledger. An observation passes when it equals the fact with the same key,
  and gaps are recorded as `false` facts. The ledger also provides repository-root discovery and a checkout
  directory; cards exit non-zero on a mismatch.
* *Runner:* `run_cards.sh` runs the cards from a scratch directory.
* *Build:* the Makefile links a support library built from the project sources, excluding the `habab-tool` `main`.
* *Repairs:* 15 of the 18 existing cards did not compile and have been repaired.
* *New cards:* eight cover the `.habab` format, the engine, selection, i18n catalogs, theme parity, the installer
  contract, parser robustness and the toolkit.

**Defects found by the new tests and fixed.**
* `ConfigManager` wrote JSON without escaping. A `"` in a client id or secret produced an invalid file, and reading
  it back truncated the value. The brace matcher also counted braces inside strings. Values are now escaped and
  unescaped, and the matcher skips strings.
* The C++ script analyzer did not list JavaScript classes, which the Python outline does.

**Documented, not changed.**
* The C++ CLI has no `--to-json`.
* The C++ editors explain the profile file instead of offering a dialog.
* `HabaEditor` lacks the `toggle_comment` that the unused `src/p/display.py` binds.
* Both HTML exporters pass content through as HTML, so exported pages must not be built from untrusted `.haba`
  content.

## 20. Built-in Help (v1.7)

**Menu.** Every editor's Help menu now has **Help Contents… (F1)**, **Keyboard Shortcuts**, **Graphics Guide** and
**About**. The first three open one modeless help window, at the current topic, `shortcuts` or `modeling`. Opening it
again reuses the window and reloads the topics, so a language change takes effect.

**Content.** The text lives in `src/p/help/<code>.json` (en, es, fr, de, ja) as `{"topics": [{"id", "title",
"body"}]}`. Body lines starting with `## ` are subheadings and `• ` lines are bullets. The translations use the same
menu labels as the catalogs, and the tests check this for "Help Contents…" and "Keyboard Shortcuts". The old
message-box guide text is removed from the catalogs.

**Loading.** `src/c/app/Help.{h,cpp}` (C++) and `src/p/help_window.py` (Python) behave the same way:
* The help directory is `<parent of the locale directory>/help`. That holds for the source tree, the build tree
  (CMake copies `help/` next to `gui_editor`), `share/quanta-haba/` (`install.sh`) and `bin\` (`install.ps1`).
* Topics missing from a translation, and unreadable files, fall back to English.
* Search keeps the topics whose title or body contains every word of the query (case-insensitive for ASCII).

**Windows.**
* *Native toolkit:* a `ListBox` of topics, a search `LineEdit` and a read-only proportional `TextEdit`. The topic is
  wrapped to the view width, and the title and subheadings use `LineStyle` (bold, larger, heading colour).
  `Painter::wrap` now also breaks between characters. This covers text without spaces (Japanese, long paths) and
  also fixes message boxes.
* *Win32:* a listbox, an edit field and a RichEdit control in rich-text mode that wraps to its width, with bold headings
  and hanging indents for bullets. The main loop passes its keys through `IsDialogMessage`, and `VK_F1` is an
  accelerator.
* *Python/Tk:* a `Toplevel` with an `Entry`, a `Listbox` and a `Text` using tags for the title, headings and bullets.
  `<F1>` is bound globally.

**Tests.**
* *App tests:* all languages have the same ids; fallback; search.
* *UI test (headless):* topic selection, search, "No matching topics", reuse, language reload, Escape, and that the
  window is freed. A separate test covers CJK wrapping.
* *BDD:* `help.feature` (8 scenarios).
* *SDD:* three facts on the i18n card: help translated, in every editor's menu, and shipped by both installers.
* *Python:* `tests/p/test_help_window.py`.

## 21. Run Script without Selenium, Test Hygiene and Coverage (v1.8)

**Run Script.**
* *Runtime:* `src/p/script_runner.py` runs the script layer with a JavaScript runtime from the PATH: Node.js, then
  Bun, then Deno (`QUANTA_HABA_JS` overrides). It no longer drives Firefox through Selenium, so `selenium` is gone from
  `pyproject.toml`, both installers and the installer's import check.
* *Page environment:* a prelude provides `window`, a minimal `document` (the body is the content layer) and `alert`.
* *Results:* the prelude collects `console.*` output, including output from timers and promises. It reports the first
  uncaught error, synchronous or asynchronous, with stack frames limited to the script (`script_layer:line:col`).
  Placeholders are filled in a single pass, so document text can never be rewritten as code.
* *Failures:* a timeout (10 s), a missing runtime or a runtime that cannot start each return a clear, translated
  message and an error task instead of raising.

**Test hygiene.**
* *Stray module:* `src/p/test_editor.py`, an old test module inside the source package, is removed. It shadowed
  `tests/p/test_editor.py` during discovery, which either hid those tests or aborted discovery.
* *Leaked mocks:* `tests/p/test_local_model.py` replaced `tkinter`, `menu`, `script_runner` and others in
  `sys.modules` for the rest of the run, and wrote `.quanta` into the working directory. It now does neither; the
  leaked mocks made `test_quanta_demo` hang.
* *CLI import:* `cli_runner.py` also imports as a top-level module, so `tests/p/test_cli_runner.py` loads.
* *Effect:* `make test-p` runs more tests and the failures that predate this work fell from 31 to 9. Those that remain
  are in `components.py` extraction, linter columns and a Tk root; see `docs/test_coverage.md`.

**Coverage.**
* *CMake:* `HABA_COVERAGE` instruments every target (gcov).
* *SDD:* `BIN_DIR` / `SDD_BIN_DIR` build and run instrumented SDD cards elsewhere.
* *Script:* `scripts/coverage.sh` (`make coverage`) measures each suite with its counters reset: unit, BDD, SDD, and
  Python through the engine library. gcovr merges the suites; coverage.py measures `src/p`.
  `scripts/coverage_summary.py` writes the per-suite, per-area and least-covered tables.
* *Results:* the snapshot and its interpretation are in `docs/test_coverage.md`.

## 22. Failing Tests Fixed, C++ Test Coverage and the Defects It Found (v1.9)

**Python tests (all passing: 152 in `tests/p`, 5 in `tests/`, now part of `make test-p`).**
* *Java outline:* `components.py` did not list interface methods (`void start();`) or constructors. The pattern now
  recognises declarations and bodies, skips statements (`return foo(x);`, `if (…) {`, `new X(…);`), and handles enums
  and generic return types.
* *Wrong expectations:* two TODO line numbers and four linter columns. I checked the columns against a real Tk text
  widget: each tag covers exactly the offending text.
* *`test_gui_editor`:* it built the editor on a mocked `tkinter.Tk`. It now uses a hidden real root (skipped without a
  display) and loads a real file.
* *Optional packages:* `editor.py` no longer fails to import without `requests-oauthlib` or `keyring`. Both are
  imported when first needed and report a clear error if missing.
* *Linter:* the built-in linter moved to `linter.py`, replacing an unused ESLint wrapper that wrote `temp_script.js`
  into the working directory. `editor.py` re-exports it.

**C++ test additions.**
* *`network_tests`:* URL helpers, the HTTP client and the full OAuth flow against a fake identity provider and browser
  (`tests/c/fake_http.h`): PKCE, state, token exchange, refresh, model calls, denial, forged state, timeouts.
* *`ui_tests`, the editor:* `MainWindow` is now reachable through `EditorApp` (`editor/native/EditorApp.h`), with
  `main()` in `main.cpp`. Tests drive the real menus headlessly:
  * new, open and save (including overwrite prompts);
  * export to HTML and OBJ, OBJ import;
  * find, macros, undo and redo;
  * live language and theme changes that keep documents;
  * Git status, stage, commit and log in a temporary repository;
  * the LLM Assistant against the fake provider;
  * the render dialogs, the image viewer and the timeline;
  * unsaved-changes prompts and the program's arguments.
* *`ui_tests`, dialogs and widgets:*
  * the colour picker, the folder browser and file-dialog navigation;
  * message boxes and prompts;
  * widget mouse and keyboard handling;
  * event-loop timers.
* *`x11_tests`:* real windows with synthetic X events (keys, double click, wheel, motion, leave, close), resizing,
  cursors, dialogs, the clipboard in both directions, and font fallback. Passes without running anything when DISPLAY
  is unset.
* *Engine C API:* undo/redo, jobs, metadata, camera, lights, visibility, smoothing, 2D points/style/layers/duplicates,
  key deletion, properties, PPM output and frame sequences.
* *Editor controllers:* style, paint order, layers, background and keys (2D); materials, smoothing, visibility,
  framing, the wheel, brush size and keys (3D).
* *CLI editor:* all commands, file I/O and the model demo. Plus `StringUtils` JSON escaping.
* *`CliTools` (CTest script):* every `habab-tool` command with its error paths, `haba-converter` and `sorrel`.

**Defects found by the new tests and fixed.**
* *OAuth (native C++ editor on Linux/macOS):*
  * The HTTP client was a stub returning `""`, so the LLM Assistant could never sign in. It now speaks plain HTTP/1.1
    (local model servers); `https://` is reported as unsupported there (no TLS library). Windows keeps WinHTTP.
  * After a successful sign-in the callback thread was never joined: `std::terminate` when the client was destroyed
    or signed in again.
  * The callback server stopped after any first request (e.g. `/favicon.ico`), listened on all interfaces and
    ignored the port in `redirect_uri`.
  * The browser was opened through a shell with the URL in quotes. It is now exec'd directly, through a replaceable
    `urlOpener`.
  * Tokens were only found in JSON with exactly one space after each colon, so compact replies (`{"access_token":"…"}`)
    failed.
* *`habab-tool import-obj`* overwrote an existing file it could not read (e.g. `notes.txt`).
* *`cli_editor`:* the model demo built a shell command from the document's TODO text (command injection). On POSIX,
  llama-cli is now run without a shell; Windows still uses `_popen` with the argument quoted. The demo also waited for
  Enter in `--ci` mode, an empty command read past the end of the string, and the screen was cleared with
  `system("clear")`.
* *Build:* the standalone BDD/SDD Makefiles had no header dependencies, so a changed header left stale objects
  (a crash in the BDD run). They now use `-MMD -MP`.
