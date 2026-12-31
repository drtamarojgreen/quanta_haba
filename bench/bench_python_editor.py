#!/usr/bin/env python3
"""In-process benchmark of the Python/Tk editor (src/p) on a real X display.

Builds the real editor widgets and feeds their real event handlers the same event sequences
as bench/editor_bench.cpp feeds the C++ editor. After every event the Tk loop runs
(`update()`: idle renders and redraws) and a server round trip makes sure X has drawn the
frame. Per-event wall times are reported as JSON on stdout.

Usage: bench_python_editor.py DOCS_DIR [--viewport 960x600] [--steps 60]
"""
import argparse
import json
import os
import statistics
import sys
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
sys.path.insert(0, os.path.join(ROOT, "src", "p"))

import tkinter as tk  # noqa: E402

import habagfx as hg  # noqa: E402
import i18n  # noqa: E402
import themes  # noqa: E402
from graphics_editor_2d import Editor2D  # noqa: E402
from graphics_editor_3d import Editor3D  # noqa: E402


class Ev:
    """Minimal stand-in for a Tk event (the handlers read x, y, state, delta)."""

    def __init__(self, x, y, state=0, delta=0):
        self.x, self.y, self.state, self.delta = int(x), int(y), state, delta
        self.widget = None


def stats(samples):
    s = sorted(samples)
    return {"median_ms": round(statistics.median(s), 3), "mean_ms": round(statistics.fmean(s), 3),
            "p95_ms": round(s[min(len(s) - 1, int(len(s) * 0.95))], 3), "n": len(s)}


class Bench:
    def __init__(self, viewport, steps):
        self.root = tk.Tk()
        self.root.title("python-bench")
        i18n.set_language("en")
        themes.apply_theme(self.root, "greenhouse")
        self.vw, self.vh = viewport
        self.steps = steps

    def sync(self):
        self.root.update()
        self.root.winfo_pointerxy()  # X round trip: the server has processed the drawing

    def fit_viewport(self, canvas):
        """Resizes the window until the editor's viewport canvas is exactly vw x vh."""
        w, h = 1320, 840
        for _ in range(6):
            self.root.geometry(f"{w}x{h}")
            self.sync()
            cw, ch = canvas.winfo_width(), canvas.winfo_height()
            if (cw, ch) == (self.vw, self.vh):
                return
            w += self.vw - cw
            h += self.vh - ch
        raise RuntimeError(f"viewport {canvas.winfo_width()}x{canvas.winfo_height()} != {self.vw}x{self.vh}")

    def run_steps(self, fn, steps=None, warmup=5):
        times = []
        for i in range(warmup + (steps or self.steps)):
            t0 = time.perf_counter()
            fn(i)
            self.sync()
            if i >= warmup:
                times.append((time.perf_counter() - t0) * 1000.0)
        return stats(times)

    # ---------------------------------------------------------------- 3D
    def bench_3d(self, path):
        doc = hg.Document.load(path)
        ed = Editor3D(self.root, doc, None, path)
        ed.pack(fill=tk.BOTH, expand=True)
        self.fit_viewport(ed.canvas)
        self.sync()
        cx, cy = self.vw // 2, self.vh // 2
        out = {"triangles": doc.mesh_stats(doc.node_ids()[0])[1]}
        # Orbit: right-button drag, 4 px per event.
        ed._on_nav_press(Ev(cx, cy))
        out["orbit"] = self.run_steps(lambda i: ed._on_nav_drag(Ev(cx + 4 * (i + 1), cy)))
        ed._drag = None
        # Sculpt: Draw brush stroke across the sphere, 6 px per event (dab spacing as in the editor).
        ed.mode.set("Sculpt")
        ed._mode_changed()
        self.sync()
        x0 = cx - 150
        ed._on_left_press(Ev(x0, cy))
        out["sculpt"] = self.run_steps(lambda i: ed._on_left_drag(Ev(x0 + 6 * (i + 1), cy + (i % 7) - 3)), steps=40)
        dabs = ed._drag["dabs"] if ed._drag else 0
        ed._on_left_release(Ev(x0 + 246, cy))
        out["sculpt"]["dabs"] = dabs
        # Frame change (timeline scrub equivalent): re-render the viewport at a new frame.
        out["redraw"] = self.run_steps(lambda i: ed.request_render(), steps=30)
        ed.destroy()
        doc.close()
        return out

    # ---------------------------------------------------------------- 2D
    def bench_2d(self, path):
        doc = hg.Document.load(path)
        ed = Editor2D(self.root, doc, None, path)
        ed.pack(fill=tk.BOTH, expand=True)
        self.fit_viewport(ed.canvas)
        ed.fit_view()
        self.sync()
        cx, cy = self.vw // 2, self.vh // 2
        out = {"shapes": len(doc.shape_ids())}
        ed._on_press(Ev(cx, cy, state=0x0001))  # Shift + drag pans
        out["pan"] = self.run_steps(lambda i: ed._on_drag(Ev(cx + 4 * (i + 1), cy, state=0x0001)))
        ed._on_release(Ev(cx, cy, state=0x0001))
        # Wheel zoom in/out at the centre.
        out["zoom"] = self.run_steps(lambda i: ed._zoom_at(cx, cy, 1.15 if i % 2 == 0 else 1 / 1.15), steps=30)
        ed.destroy()
        doc.close()
        return out

    # ---------------------------------------------------------------- presentation
    def open_presentation_editor(self):
        import editor as editor_mod  # the full HabaEditor window
        self.pres = editor_mod.HabaEditor(master=self.root)
        self.root.geometry("1320x840")
        self.sync()

    def bench_presentation(self, path):
        ed = self.pres
        with open(path, encoding="utf-8") as f:
            text = f.read()
        raw = ed.raw_text
        raw.delete("1.0", tk.END)
        raw.insert("1.0", text)
        self.sync()
        lines = text.split("</content_layer>")[0].count("\n") - 1
        slow = lines > 50  # ~17 ms per styled line in this editor: keep the run short
        out = {"content_lines": lines}
        out["preview_rebuild"] = self.run_steps(lambda i: ed.render_preview(), steps=3 if slow else 10, warmup=1)
        # Keystroke: insert one character in the raw text (the Python editor re-renders the
        # preview synchronously on every modification).
        raw.mark_set(tk.INSERT, "3.0")
        out["keystroke"] = self.run_steps(lambda i: raw.insert(tk.INSERT, "x"), steps=3 if slow else 20, warmup=1)
        return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("docs")
    ap.add_argument("--viewport", default="960x600")
    ap.add_argument("--steps", type=int, default=60)
    ap.add_argument("--max-presentation-lines", type=int, default=200,
                    help="skip larger presentations (a rebuild costs ~17 ms per line in this editor)")
    args = ap.parse_args()
    vw, vh = (int(v) for v in args.viewport.split("x"))
    b = Bench((vw, vh), args.steps)
    result = {"editor": "python", "engine": hg.version(), "threads": hg.thread_count(), "viewport": [vw, vh],
              "python": sys.version.split()[0], "tk": b.root.tk.call("info", "patchlevel"), "mesh": {}}
    for name in sorted(os.listdir(args.docs)):
        if name.startswith("mesh_"):
            result["mesh"][name] = b.bench_3d(os.path.join(args.docs, name))
    result["canvas"] = b.bench_2d(os.path.join(args.docs, "canvas_800.habab"))
    b.open_presentation_editor()
    result["presentation"] = {}
    for name in sorted(os.listdir(args.docs), key=lambda n: (len(n), n)):
        if not name.startswith("pres_"):
            continue
        lines = int(name[5:-5])
        if lines > args.max_presentation_lines:
            result["presentation"][name] = {"content_lines": lines, "skipped": f"> {args.max_presentation_lines} lines"}
            continue
        result["presentation"][name] = b.bench_presentation(os.path.join(args.docs, name))
    b.root.destroy()
    json.dump(result, sys.stdout, indent=1)
    print()


if __name__ == "__main__":
    main()
