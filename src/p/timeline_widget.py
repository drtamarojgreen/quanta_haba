"""
timeline_widget.py - animation timeline shared by the 2D and 3D editors.

Provides playback (play/pause/loop at the document fps), scrubbing, key
markers, frame-range/fps settings and Key / Delete-Key actions. The owning
editor supplies callbacks; all animation data lives in the C++ document.
"""

import time
import tkinter as tk
from tkinter import ttk

try:
    from . import habagfx as hg
    from . import themes
    from .i18n import tr, N_
except ImportError:
    import habagfx as hg
    import themes
    from i18n import tr, N_

_TRANSLATABLE = (N_("Step"), N_("Linear"), N_("Ease"), N_("Smooth"), N_("Start"), N_("End"), N_("FPS"))

MARKER_COLOR = "#f2b01e"
PLAYHEAD_COLOR = "#c0392b"


class Timeline(tk.Frame):
    def __init__(self, master, doc, on_frame, on_key, on_delete_key, get_key_frames, extra_buttons=()):
        super().__init__(master, bd=1, relief=tk.GROOVE, bg="#f8fdf9")
        self.doc = doc
        self.on_frame = on_frame
        self.on_key = on_key
        self.on_delete_key = on_delete_key
        self.get_key_frames = get_key_frames
        self.playing = False
        self._last_tick = 0.0
        self._play_frame = 0.0

        tl = doc.timeline()
        self.fps = tk.DoubleVar(value=tl["fps"])
        self.start = tk.IntVar(value=tl["start"])
        self.end = tk.IntVar(value=tl["end"])
        self.frame_var = tk.IntVar(value=tl["start"])
        self.loop = tk.BooleanVar(value=True)
        self.interp = tk.StringVar(value=tr("Ease"))  # shows translated interpolation names

        bar = tk.Frame(self, bg="#f8fdf9")
        bar.pack(fill=tk.X, padx=4, pady=(3, 0))
        btn = dict(width=3, relief=tk.FLAT, bg="#e8f5e8")
        tk.Button(bar, text="|<", command=self.go_start, **btn).pack(side=tk.LEFT)
        tk.Button(bar, text="<◆", command=self.prev_key, **btn).pack(side=tk.LEFT)
        tk.Button(bar, text="<", command=lambda: self.step(-1), **btn).pack(side=tk.LEFT)
        self.play_button = themes.set_role(tk.Button(bar, text="▶", command=self.toggle_play, width=4, relief=tk.FLAT), "accent")
        self.play_button.pack(side=tk.LEFT, padx=2)
        tk.Button(bar, text=">", command=lambda: self.step(1), **btn).pack(side=tk.LEFT)
        tk.Button(bar, text="◆>", command=self.next_key, **btn).pack(side=tk.LEFT)
        tk.Button(bar, text=">|", command=self.go_end, **btn).pack(side=tk.LEFT)
        tk.Checkbutton(bar, text=tr("Loop"), variable=self.loop, bg="#f8fdf9").pack(side=tk.LEFT, padx=4)

        tk.Label(bar, text=tr("Frame"), bg="#f8fdf9").pack(side=tk.LEFT, padx=(8, 2))
        spin = tk.Spinbox(bar, from_=-100000, to=100000, textvariable=self.frame_var, width=6,
                          command=lambda: self.set_frame(self.frame_var.get()))
        spin.pack(side=tk.LEFT)
        spin.bind("<Return>", lambda e: self.set_frame(self._safe_int(self.frame_var, 0)))

        themes.set_role(tk.Button(bar, text=tr("◆ Key"), command=self._key, relief=tk.FLAT), "key").pack(side=tk.LEFT, padx=(10, 2))
        tk.Button(bar, text=tr("✕ Key"), command=self._delete_key, relief=tk.FLAT, bg="#e8f5e8").pack(side=tk.LEFT)
        ttk.Combobox(bar, textvariable=self.interp, values=[tr(n) for n in hg.INTERP_NAMES], width=9,
                     state="readonly").pack(side=tk.LEFT, padx=4)
        for label, cmd in extra_buttons:
            tk.Button(bar, text=label, command=cmd, relief=tk.FLAT, bg="#e8f5e8").pack(side=tk.LEFT, padx=2)

        right = tk.Frame(bar, bg="#f8fdf9")
        right.pack(side=tk.RIGHT)
        for label, var, width in (("Start", self.start, 5), ("End", self.end, 5), ("FPS", self.fps, 4)):
            tk.Label(right, text=tr(label), bg="#f8fdf9").pack(side=tk.LEFT, padx=(6, 1))
            e = tk.Entry(right, textvariable=var, width=width)
            e.pack(side=tk.LEFT)
            e.bind("<Return>", lambda ev: self.apply_range())
            e.bind("<FocusOut>", lambda ev: self.apply_range())

        self.canvas = themes.set_role(tk.Canvas(self, height=34, bg="#ffffff", highlightthickness=0,
                                                cursor="sb_h_double_arrow"), "canvas")
        self.canvas.pack(fill=tk.X, padx=4, pady=4)
        self.canvas.bind("<Configure>", lambda e: self.redraw())
        self.canvas.bind("<Button-1>", self._scrub)
        self.canvas.bind("<B1-Motion>", self._scrub)

    # ------------------------------------------------------------ helpers
    @staticmethod
    def _safe_int(var, default):
        try:
            return int(float(var.get()))
        except (tk.TclError, ValueError):
            return default

    @property
    def interpolation(self):
        labels = [tr(n) for n in hg.INTERP_NAMES]
        name = self.interp.get()
        return labels.index(name) if name in labels else hg.INTERP_EASE

    @property
    def frame(self):
        return self._safe_int(self.frame_var, 0)

    def apply_range(self):
        start = self._safe_int(self.start, 0)
        end = max(start, self._safe_int(self.end, start + 1))
        try:
            fps = max(1.0, min(240.0, float(self.fps.get())))
        except (tk.TclError, ValueError):
            fps = 24.0
        cur = self.doc.timeline()
        if (cur["start"], cur["end"], cur["fps"]) != (start, end, fps):
            self.doc.set_timeline(fps, start, end)
            if hasattr(self.master, "mark_dirty"):
                self.master.mark_dirty()
        self.start.set(start)
        self.end.set(end)
        self.fps.set(fps)
        self.redraw()

    def _x_for(self, frame):
        w = max(1, self.canvas.winfo_width() - 20)
        s, e = self._safe_int(self.start, 0), self._safe_int(self.end, 1)
        span = max(1, e - s)
        return 10 + (frame - s) / span * w

    def _frame_for(self, x):
        w = max(1, self.canvas.winfo_width() - 20)
        s, e = self._safe_int(self.start, 0), self._safe_int(self.end, 1)
        return int(round(s + (x - 10) / w * max(1, e - s)))

    # ------------------------------------------------------------ drawing
    def redraw(self):
        p = themes.palette()
        c = self.canvas
        c.delete("all")
        s, e = self._safe_int(self.start, 0), self._safe_int(self.end, 1)
        width = c.winfo_width()
        span = max(1, e - s)
        step = 1
        while span / step * 8 > width and step < 100000:
            step *= 5 if str(step)[0] == "1" else 2
        for f in range(s - (s % step), e + 1, step):
            if f < s:
                continue
            x = self._x_for(f)
            major = f % (step * 5) == 0
            c.create_line(x, 0, x, 10 if major else 6, fill=p["tick"])
            if major:
                c.create_text(x + 2, 12, text=str(f), anchor=tk.NW, font=("TkDefaultFont", 7), fill=p["tick_label"])
        for kf in self.get_key_frames():
            x = self._x_for(kf)
            c.create_polygon(x, 18, x + 5, 24, x, 30, x - 5, 24, fill=p["marker"], outline=p["marker_outline"])
        x = self._x_for(self.frame)
        c.create_line(x, 0, x, 34, fill=p["playhead"], width=2)

    # ------------------------------------------------------------ navigation
    def set_frame(self, frame, notify=True):
        self.frame_var.set(int(frame))
        self.redraw()
        if notify:
            self.on_frame(int(frame))

    def _scrub(self, event):
        s, e = self._safe_int(self.start, 0), self._safe_int(self.end, 1)
        self.set_frame(min(e, max(s, self._frame_for(event.x))))

    def step(self, delta):
        self.set_frame(self.frame + delta)

    def go_start(self):
        self.set_frame(self._safe_int(self.start, 0))

    def go_end(self):
        self.set_frame(self._safe_int(self.end, 0))

    def prev_key(self):
        keys = [k for k in self.get_key_frames() if k < self.frame - 1e-3]
        if keys:
            self.set_frame(int(round(max(keys))))

    def next_key(self):
        keys = [k for k in self.get_key_frames() if k > self.frame + 1e-3]
        if keys:
            self.set_frame(int(round(min(keys))))

    # ------------------------------------------------------------ keys
    def _key(self):
        self.on_key(self.frame, self.interpolation)
        self.redraw()

    def _delete_key(self):
        self.on_delete_key(self.frame)
        self.redraw()

    # ------------------------------------------------------------ playback
    def toggle_play(self):
        self.playing = not self.playing
        self.play_button.config(text="❚❚" if self.playing else "▶")
        if self.playing:
            self._last_tick = time.perf_counter()
            self._play_frame = float(self.frame)
            self._tick_id = self.after(1, self._tick)

    def stop(self):
        if self.playing:
            self.toggle_play()
        tick = getattr(self, "_tick_id", None)
        if tick is not None:
            try:
                self.after_cancel(tick)
            except tk.TclError:
                pass
            self._tick_id = None

    def _tick(self):
        if not self.playing or not self.winfo_exists():
            return
        now = time.perf_counter()
        fps = max(1.0, float(self.fps.get() or 24))
        # Advance by real elapsed time so playback speed is correct even when
        # rendering is slower than the frame rate (frames are skipped).
        self._play_frame += (now - self._last_tick) * fps
        self._last_tick = now
        s, e = self._safe_int(self.start, 0), self._safe_int(self.end, 1)
        if self._play_frame > e:
            if self.loop.get():
                self._play_frame = s + (self._play_frame - e - 1) % max(1, e - s + 1)
            else:
                self._play_frame = e
                self.set_frame(e)
                self.stop()
                return
        if int(self._play_frame) != self.frame:
            self.set_frame(int(self._play_frame))
        self._tick_id = self.after(max(1, int(1000 / fps / 2)), self._tick)
