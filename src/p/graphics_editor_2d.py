"""
graphics_editor_2d.py - 2D vector drawing and 2D animation workspace.

The page is rendered by the multithreaded C++ rasterizer (anti-aliased,
identical to exported frames); Tk canvas items are used only for transient
overlays (tool previews and the selection box).

Tools: Select (click / drag to move), Rectangle, Ellipse, Line, Pen (freehand),
Polygon (click points, double-click or Enter to finish, Esc to cancel).
Navigation: mouse wheel zooms around the cursor, Middle/Right or Shift+drag pans.
"""

import tkinter as tk
from tkinter import ttk, messagebox, colorchooser, simpledialog

try:
    from . import habagfx as hg
    from .graphics_common import (GraphicsEditorBase, ViewportImage, ScrollableFrame, color_to_hex, parse_float,
                                  FOREST_GREEN, LUSH_GREEN, PANEL_BG, PLUM)
    from .timeline_widget import Timeline
    from . import themes
    from .i18n import tr, N_
except ImportError:
    import habagfx as hg
    from graphics_common import (GraphicsEditorBase, ViewportImage, ScrollableFrame, color_to_hex, parse_float,
                                 FOREST_GREEN, LUSH_GREEN, PANEL_BG, PLUM)
    from timeline_widget import Timeline
    import themes
    from i18n import tr, N_

TOOLS = ["Select", "Rectangle", "Ellipse", "Line", "Pen", "Polygon"]
# Names stored in lists (here and in habagfx) that are translated for display.
_TRANSLATABLE = (N_("Select"), N_("Rectangle"), N_("Ellipse"), N_("Line"), N_("Pen"), N_("Polygon"), N_("Polyline"),
                 N_("Show/Hide"), N_("Lock"), N_("Raise"), N_("Lower"), N_("Duplicate"), N_("Delete"),
                 N_("Offset X"), N_("Offset Y"), N_("Rotation°"), N_("Scale X"), N_("Scale Y"),
                 N_("Layers (top first)"), N_("Shape"), N_("Canvas"), N_("before"), N_("after"),
                 N_("Fill colour"), N_("Stroke colour"))


class Editor2D(GraphicsEditorBase):
    kind_label = "2D"

    def __init__(self, master, doc, host=None, path=None):
        super().__init__(master, doc, host, path)
        self.tool = tk.StringVar(value="Rectangle")
        self.fill = (0.30, 0.69, 0.31, 1.0)
        self.stroke = (0.21, 0.45, 0.22, 1.0)
        self.no_fill = tk.BooleanVar(value=False)
        self.no_stroke = tk.BooleanVar(value=False)
        self.stroke_width = tk.DoubleVar(value=3.0)
        self.opacity = tk.DoubleVar(value=1.0)
        self.onion_before = tk.IntVar(value=1)
        self.onion_after = tk.IntVar(value=1)
        self.onion = tk.BooleanVar(value=True)
        self.status_var = tk.StringVar(value="")
        self.zoom = 0.5
        self.pan = [20.0, 20.0]
        self.selected = 0        # the active shape (0 = none)
        self._selection = []     # multi-selection in selection order; see selection()
        self._right = None       # right button pressed, not dragged yet -> item menu on release
        self.active_layer = 0
        self._drag = None
        self._poly_points = []
        self._xf_vars = [tk.StringVar() for _ in range(5)]
        self.timeline = None
        self._fitted = False
        self._build()
        themes.style_tree(self)
        self.refresh_panels()
        self.later(60, self.fit_view)

    # ================================================================ layout
    def _build(self):
        bar = tk.Frame(self, bg=PANEL_BG)
        bar.pack(side=tk.TOP, fill=tk.X, padx=4, pady=(4, 0))
        for name in TOOLS:
            tk.Radiobutton(bar, text=tr(name), value=name, variable=self.tool, indicatoron=False, padx=6,
                           selectcolor=LUSH_GREEN, command=self._tool_changed).pack(side=tk.LEFT)
        tk.Label(bar, text=tr("Fill"), bg=PANEL_BG).pack(side=tk.LEFT, padx=(12, 2))
        self.fill_button = themes.set_role(tk.Button(bar, width=3, bg=color_to_hex(self.fill), command=lambda: self._pick("fill")), "skip")
        self.fill_button.pack(side=tk.LEFT)
        tk.Checkbutton(bar, text=tr("none"), variable=self.no_fill, command=self._style_changed, bg=PANEL_BG).pack(side=tk.LEFT)
        tk.Label(bar, text=tr("Stroke"), bg=PANEL_BG).pack(side=tk.LEFT, padx=(8, 2))
        self.stroke_button = themes.set_role(tk.Button(bar, width=3, bg=color_to_hex(self.stroke), command=lambda: self._pick("stroke")), "skip")
        self.stroke_button.pack(side=tk.LEFT)
        tk.Checkbutton(bar, text=tr("none"), variable=self.no_stroke, command=self._style_changed, bg=PANEL_BG).pack(side=tk.LEFT)
        sw = tk.Spinbox(bar, from_=0, to=200, increment=0.5, textvariable=self.stroke_width, width=4, command=self._style_changed)
        sw.pack(side=tk.LEFT, padx=2)
        sw.bind("<Return>", lambda e: self._style_changed())
        tk.Label(bar, text=tr("Opacity"), bg=PANEL_BG).pack(side=tk.LEFT, padx=(8, 0))
        op = tk.Scale(bar, from_=0, to=1, resolution=0.05, orient=tk.HORIZONTAL, variable=self.opacity, length=80,
                      showvalue=False, bg=PANEL_BG, highlightthickness=0)
        op.pack(side=tk.LEFT)
        op.bind("<ButtonRelease-1>", lambda e: self._style_changed())
        themes.set_role(tk.Button(bar, text=tr("Render…"), command=self.render_image_dialog, relief=tk.FLAT),
                        "accent").pack(side=tk.RIGHT, padx=2)
        tk.Button(bar, text=tr("Fit"), command=self.fit_view, relief=tk.FLAT, bg="#e8f5e8").pack(side=tk.RIGHT, padx=2)
        tk.Button(bar, text="100%", command=lambda: self.set_zoom(1.0), relief=tk.FLAT, bg="#e8f5e8").pack(side=tk.RIGHT)

        themes.set_role(tk.Label(self, textvariable=self.status_var, anchor=tk.W), "status").pack(side=tk.BOTTOM, fill=tk.X)
        if self.doc.is_animated:
            self.timeline = Timeline(self, self.doc, on_frame=self.set_frame, on_key=self.key_selected,
                                     on_delete_key=self.delete_key, get_key_frames=self._key_frames)
            self.timeline.pack(side=tk.BOTTOM, fill=tk.X, padx=4)
            onion = tk.Frame(self.timeline, bg="#f8fdf9")
            onion.pack(fill=tk.X, padx=4, pady=(0, 3))
            tk.Checkbutton(onion, text=tr("Onion skin"), variable=self.onion, command=self.request_render, bg="#f8fdf9").pack(side=tk.LEFT)
            for label, var in (("before", self.onion_before), ("after", self.onion_after)):
                tk.Spinbox(onion, from_=0, to=8, textvariable=var, width=2, command=self.request_render).pack(side=tk.LEFT, padx=(6, 1))
                tk.Label(onion, text=tr(label), bg="#f8fdf9").pack(side=tk.LEFT)

        body = tk.PanedWindow(self, orient=tk.HORIZONTAL, sashwidth=5, bg=PANEL_BG)
        body.pack(fill=tk.BOTH, expand=True, padx=4, pady=4)
        self.canvas = themes.set_role(tk.Canvas(body, bg="#b3b3b3", highlightthickness=0, cursor="crosshair",
                                                width=720, height=480), "skip")
        body.add(self.canvas, stretch="always", minsize=200)
        self.viewport = ViewportImage(self.canvas)
        side = ScrollableFrame(body, width=250)
        body.add(side, stretch="never", minsize=250)
        self._build_side(side.inner)

        c = self.canvas
        c.bind("<Configure>", self._on_configure)
        c.bind("<ButtonPress-1>", self._on_press)
        c.bind("<B1-Motion>", self._on_drag)
        c.bind("<ButtonRelease-1>", self._on_release)
        c.bind("<Double-Button-1>", lambda e: self._finish_polygon())
        c.bind("<ButtonPress-2>", self._pan_start)
        c.bind("<B2-Motion>", self._pan_drag)
        # Right button: click -> item menu, drag -> pan.
        c.bind("<ButtonPress-3>", self._on_right_press)
        c.bind("<B3-Motion>", self._on_right_drag)
        c.bind("<ButtonRelease-3>", self._on_right_release)
        c.bind("<Leave>", lambda e: c.delete("loc"))
        c.bind("<Control-a>", lambda e: (self.select_all(), "break")[1])
        c.bind("<MouseWheel>", lambda e: self._zoom_at(e.x, e.y, 1.15 if e.delta > 0 else 1 / 1.15))
        c.bind("<Button-4>", lambda e: self._zoom_at(e.x, e.y, 1.15))
        c.bind("<Button-5>", lambda e: self._zoom_at(e.x, e.y, 1 / 1.15))
        c.bind("<Motion>", self._on_motion)
        c.bind("<Enter>", lambda e: c.focus_set())
        c.bind("<Return>", lambda e: self._finish_polygon())
        c.bind("<Escape>", lambda e: self._cancel_polygon())
        c.bind("<Delete>", lambda e: self.delete_selected())
        c.bind("<Control-d>", lambda e: self.duplicate())
        for key, dx, dy in (("Left", -1, 0), ("Right", 1, 0), ("Up", 0, -1), ("Down", 0, 1)):
            c.bind(f"<{key}>", lambda e, dx=dx, dy=dy: self.nudge(dx, dy, 10 if e.state & 1 else 1))

    def _section(self, parent, title):
        f = tk.LabelFrame(parent, text=tr(title), bg=PANEL_BG, fg=FOREST_GREEN, padx=4, pady=2)
        f.pack(fill=tk.X, padx=4, pady=3)
        return f

    def _build_side(self, side):
        lay = self._section(side, "Layers (top first)")
        self.layer_list = tk.Listbox(lay, height=5, exportselection=False, activestyle="none")
        self.layer_list.pack(fill=tk.X)
        self.layer_list.bind("<<ListboxSelect>>", self._layer_select)
        self.layer_list.bind("<Double-Button-1>", lambda e: self.rename_layer())
        self.layer_list.bind("<Button-3>", self._layer_menu)
        row = tk.Frame(lay, bg=PANEL_BG)
        row.pack(fill=tk.X)
        for text, cmd in (("+", self.add_layer), ("−", self.delete_layer), ("Show/Hide", self.toggle_layer_visible),
                          ("Lock", self.toggle_layer_lock)):
            tk.Button(row, text=tr(text), command=cmd, relief=tk.FLAT, bg="#e8f5e8").pack(side=tk.LEFT, padx=1)

        shp = self._section(side, "Shape")
        self.shape_label = themes.set_role(tk.Label(shp, text=tr("No selection"), anchor=tk.W), "secondary")
        self.shape_label.pack(fill=tk.X)
        grid = tk.Frame(shp, bg=PANEL_BG)
        grid.pack(fill=tk.X)
        for i, label in enumerate(("Offset X", "Offset Y", "Rotation°", "Scale X", "Scale Y")):
            tk.Label(grid, text=tr(label), bg=PANEL_BG, anchor=tk.W, width=10).grid(row=i, column=0, sticky=tk.W)
            e = tk.Entry(grid, textvariable=self._xf_vars[i], width=9)
            e.grid(row=i, column=1, sticky=tk.W, pady=1)
            e.bind("<Return>", lambda ev: self.apply_transform())
            e.bind("<FocusOut>", lambda ev: self.apply_transform())
        row = tk.Frame(shp, bg=PANEL_BG)
        row.pack(fill=tk.X, pady=(3, 0))
        row.columnconfigure((0, 1), weight=1)
        # 2x2 grid so long translations still fit the side panel.
        for i, (text, cmd) in enumerate((("Raise", lambda: self.reorder(1)), ("Lower", lambda: self.reorder(-1)),
                                         ("Duplicate", self.duplicate), ("Delete", self.delete_selected))):
            tk.Button(row, text=tr(text), command=cmd, relief=tk.FLAT, bg="#e8f5e8").grid(
                row=i // 2, column=i % 2, sticky="ew", padx=1, pady=1)

        page = self._section(side, "Canvas")
        c = self.doc.canvas()
        self.page_w = tk.StringVar(value=str(c["width"]))
        self.page_h = tk.StringVar(value=str(c["height"]))
        row = tk.Frame(page, bg=PANEL_BG)
        row.pack(fill=tk.X)
        tk.Entry(row, textvariable=self.page_w, width=6).pack(side=tk.LEFT)
        tk.Label(row, text="×", bg=PANEL_BG).pack(side=tk.LEFT)
        tk.Entry(row, textvariable=self.page_h, width=6).pack(side=tk.LEFT)
        tk.Button(row, text=tr("Apply"), command=self.apply_canvas, relief=tk.FLAT, bg="#e8f5e8").pack(side=tk.LEFT, padx=3)
        self.bg_button = themes.set_role(tk.Button(row, text=tr("BG"), width=3, bg=color_to_hex(c["background"]),
                                                   command=self.pick_background), "skip")
        self.bg_button.pack(side=tk.LEFT)
        themes.set_role(tk.Label(side, text=tr("Wheel zoom · MMB/RMB/Shift drag pan\nArrows nudge · Del delete · Ctrl+D duplicate"),
                                 justify=tk.LEFT, wraplength=230), "muted").pack(anchor=tk.W, padx=6, pady=4)

    # ================================================================ coordinates/view
    def to_canvas(self, x, y):
        return ((x - self.pan[0]) / self.zoom, (y - self.pan[1]) / self.zoom)

    def to_screen(self, x, y):
        return (x * self.zoom + self.pan[0], y * self.zoom + self.pan[1])

    def set_zoom(self, z, cx=None, cy=None):
        w, h = max(1, self.canvas.winfo_width()), max(1, self.canvas.winfo_height())
        cx = w / 2 if cx is None else cx
        cy = h / 2 if cy is None else cy
        px, py = self.to_canvas(cx, cy)
        self.zoom = max(0.02, min(32.0, z))
        self.pan = [cx - px * self.zoom, cy - py * self.zoom]
        self.request_render()

    def _zoom_at(self, x, y, factor):
        self.set_zoom(self.zoom * factor, x, y)

    def fit_view(self):
        c = self.doc.canvas()
        w, h = max(50, self.canvas.winfo_width()), max(50, self.canvas.winfo_height())
        self.zoom = max(0.02, min((w - 40) / c["width"], (h - 40) / c["height"]))
        self.pan = [(w - c["width"] * self.zoom) / 2, (h - c["height"] * self.zoom) / 2]
        self._fitted = True
        self.request_render()

    def _on_configure(self, event):
        if not self._fitted:
            self.fit_view()
        else:
            self.request_render()

    def _pan_start(self, event):
        self._drag = {"kind": "pan", "x": event.x, "y": event.y}

    def _pan_drag(self, event):
        d = self._drag
        if d and d["kind"] == "pan":
            self.pan[0] += event.x - d["x"]
            self.pan[1] += event.y - d["y"]
            d.update(x=event.x, y=event.y)
            self.request_render()

    # ================================================================ rendering
    def render_viewport(self):
        w, h = max(16, self.canvas.winfo_width()), max(16, self.canvas.winfo_height())
        buf = self.viewport.buffer_for(w, h)
        onion = (0, 0)
        if self.doc.is_animated and self.onion.get() and not (self.timeline and self.timeline.playing):
            onion = (self._int(self.onion_before), self._int(self.onion_after))
        self.doc.render2d(w, h, self.frame, self.zoom, self.pan, onion, 1, buffer=buf)
        self.viewport.show(buf, w, h)
        self._draw_overlays()

    @staticmethod
    def _int(var, default=0):
        try:
            return int(var.get())
        except (tk.TclError, ValueError):
            return default

    def _draw_overlays(self):
        c = self.canvas
        c.delete("selection")
        boxes = []
        for sid in self.selection():
            try:
                boxes.append(self.doc.shape_bounds(sid, self.frame))
            except hg.GfxError:
                pass
        if boxes:  # one frame around the whole selection
            x0, y0 = min(b[0] for b in boxes), min(b[1] for b in boxes)
            x1, y1 = max(b[2] for b in boxes), max(b[3] for b in boxes)
            sx0, sy0 = self.to_screen(x0, y0)
            sx1, sy1 = self.to_screen(x1, y1)
            c.create_rectangle(sx0 - 3, sy0 - 3, sx1 + 3, sy1 + 3, outline="#ff8c1a", dash=(4, 3), tags=("selection",))
            for hx, hy in ((sx0, sy0), (sx1, sy0), (sx0, sy1), (sx1, sy1)):
                c.create_rectangle(hx - 6, hy - 6, hx, hy, fill="#ff8c1a", outline="", tags=("selection",))
        c.tag_raise("preview")
        c.tag_raise("box")
        c.tag_raise("loc")

    # ================================================================ panels
    def refresh_panels(self):
        layers = self.doc.layer_ids()
        if self.active_layer not in layers:
            self.active_layer = layers[-1] if layers else 0
        self._layer_ids = list(reversed(layers))  # top first
        self.layer_list.delete(0, tk.END)
        for lid in self._layer_ids:
            p = self.doc.layer_props(lid)
            flags = ("" if p["visible"] else "  " + tr("(hidden)")) + (" 🔒" if p["locked"] else "")
            self.layer_list.insert(tk.END, self.doc.layer_name(lid) + flags)
            if lid == self.active_layer:
                self.layer_list.selection_set(tk.END)
        if self.selected not in self.doc.shape_ids():
            self.selected = 0
        if self.selected:
            info = self.doc.shape_info(self.selected)
            style = self.doc.shape_style(self.selected)
            count = len(self.selection())
            self.shape_label.config(text=tr("{count} shapes selected").format(count=count) if count > 1 else
                                    tr("{shape} #{id} on {layer}").format(shape=tr(hg.SHAPE_NAMES[info['type']]), id=self.selected,
                                                                           layer=self.doc.layer_name(info['layer'])))
            values = self.doc.shape_transform(self.selected, self.frame if self.doc.is_animated else None)
            for var, v in zip(self._xf_vars, values):
                var.set(f"{v:.2f}".rstrip("0").rstrip("."))
            # Reflect the selection's style in the toolbar. Open strokes (lines,
            # freehand) never have a fill, so they leave the fill settings alone.
            is_open = info["type"] == hg.SHAPE_LINE or (info["type"] == hg.SHAPE_POLYLINE and not info["closed"])
            if style["fill"][3] > 0:
                self.fill = style["fill"]
            if style["stroke"][3] > 0:
                self.stroke = style["stroke"]
            if not is_open:
                self.no_fill.set(style["fill"][3] <= 0)
            self.no_stroke.set(style["stroke"][3] <= 0)
            self.stroke_width.set(round(style["stroke_width"], 2))
            self.opacity.set(round(style["opacity"], 2))
            self.fill_button.config(bg=color_to_hex(self.fill))
            self.stroke_button.config(bg=color_to_hex(self.stroke))
        else:
            self.shape_label.config(text=tr("No selection · {count} shape(s)").format(count=len(self.doc.shape_ids())))
            for var in self._xf_vars:
                var.set("")
        if self.timeline is not None:
            self.timeline.redraw()

    def _layer_select(self, event=None):
        sel = self.layer_list.curselection()
        if sel:
            self.active_layer = self._layer_ids[sel[0]]

    def _changed(self, status=None):
        self.mark_dirty()
        self.refresh_panels()
        self.request_render()
        if status:
            self.set_status(status)

    # ================================================================ styling
    def _current_style(self):
        fill = (0, 0, 0, 0) if self.no_fill.get() else self.fill
        stroke = (0, 0, 0, 0) if self.no_stroke.get() else self.stroke
        try:
            width = max(0.0, float(self.stroke_width.get()))
        except (tk.TclError, ValueError):
            width = 2.0
        return fill, stroke, width, float(self.opacity.get())

    def _pick(self, which):
        current = self.fill if which == "fill" else self.stroke
        result = colorchooser.askcolor(color=color_to_hex(current), title=tr("Fill colour") if which == "fill" else tr("Stroke colour"), parent=self)
        if not result or not result[0]:
            return
        rgb = tuple(c / 255.0 for c in result[0])
        if which == "fill":
            self.fill = rgb + (1.0,)
            self.no_fill.set(False)
            self.fill_button.config(bg=color_to_hex(rgb))
        else:
            self.stroke = rgb + (1.0,)
            self.no_stroke.set(False)
            self.stroke_button.config(bg=color_to_hex(rgb))
        self._style_changed()

    def _style_changed(self):
        """Applies toolbar style to the selected shapes (if any)."""
        if not self.selected:
            return
        self.push_undo()
        for sid in self.selection():
            fill, stroke, width, opacity = self._current_style()
            info = self.doc.shape_info(sid)
            if info["type"] in (hg.SHAPE_LINE,) or (info["type"] == hg.SHAPE_POLYLINE and not info["closed"]):
                fill = (0, 0, 0, 0)
            self.doc.set_shape_style(sid, fill=fill, stroke=stroke, stroke_width=width, opacity=opacity)
        self._changed(tr("Style updated"))

    def pick_background(self):
        c = self.doc.canvas()
        result = colorchooser.askcolor(color=color_to_hex(c["background"]), title=tr("Canvas background"), parent=self)
        if result and result[0]:
            self.push_undo()
            self.doc.set_canvas(c["width"], c["height"], tuple(v / 255.0 for v in result[0]) + (1.0,))
            self.bg_button.config(bg=result[1])
            self._changed(tr("Background updated"))

    def apply_canvas(self):
        c = self.doc.canvas()
        w, h = int(parse_float(self.page_w.get(), c["width"])), int(parse_float(self.page_h.get(), c["height"]))
        if (w, h) == (c["width"], c["height"]):
            return
        try:
            self.push_undo()
            self.doc.set_canvas(w, h, c["background"])
        except hg.GfxError as exc:
            messagebox.showerror(tr("Canvas"), str(exc), parent=self)
            return
        self.fit_view()
        self._changed(tr("Canvas resized to {width}×{height}").format(width=w, height=h))

    # ================================================================ layers
    def add_layer(self):
        self.push_undo()
        self.active_layer = self.doc.add_layer("")
        self._changed(tr("Layer added"))

    def delete_layer(self):
        if not self.active_layer:
            return
        if not messagebox.askyesno(tr("Delete Layer"), tr("Delete the layer and all of its shapes?"), parent=self):
            return
        self.push_undo()
        try:
            self.doc.delete_layer(self.active_layer)
        except hg.GfxError as exc:
            self.doc.undo()
            messagebox.showinfo(tr("Delete Layer"), str(exc), parent=self)
            return
        self.active_layer = 0
        self._changed(tr("Layer deleted"))

    def toggle_layer_visible(self):
        if self.active_layer:
            self.push_undo()
            p = self.doc.layer_props(self.active_layer)
            self.doc.set_layer_props(self.active_layer, visible=not p["visible"])
            self._changed()

    def toggle_layer_lock(self):
        if self.active_layer:
            self.push_undo()
            p = self.doc.layer_props(self.active_layer)
            self.doc.set_layer_props(self.active_layer, locked=not p["locked"])
            self._changed()

    def rename_layer(self):
        if not self.active_layer:
            return
        name = simpledialog.askstring(tr("Rename Layer"), tr("Layer name:"), initialvalue=self.doc.layer_name(self.active_layer), parent=self)
        if name:
            self.push_undo()
            self.doc.set_layer_name(self.active_layer, name.strip())
            self._changed()

    def _layer_writable(self):
        p = self.doc.layer_props(self.active_layer)
        if p["locked"] or not p["visible"]:
            self.set_status(tr("Active layer is locked or hidden"))
            return False
        return True

    # ================================================================ shape actions
    # ---- selection: the active shape first; Select tool: Shift/Ctrl+click toggles, drag on empty canvas box-selects
    def selection(self):
        ids = set(self.doc.shape_ids())
        if not self.selected or self.selected not in ids:
            return []
        if self.selected not in self._selection:
            return [self.selected]
        return [self.selected] + [i for i in self._selection if i != self.selected and i in ids]

    def set_selection(self, ids, active=0):
        existing = set(self.doc.shape_ids())
        sel = []
        for i in ids:
            if i in existing and i not in sel:
                sel.append(i)
        if active not in sel:
            active = sel[-1] if sel else 0
        self._selection, self.selected = sel, active
        self.refresh_panels()
        self.request_render()
        if len(sel) > 1:
            self.set_status(tr("{count} shapes selected").format(count=len(sel)))

    def select(self, shape_id):
        self.set_selection([shape_id] if shape_id else [], shape_id or 0)

    def toggle_select(self, shape_id):
        cur = self.selection()
        if shape_id in cur:
            cur.remove(shape_id)
            self.set_selection(cur, cur[0] if cur else 0)
        else:
            self.set_selection(cur + [shape_id], shape_id)

    def select_all(self):
        self.set_selection(self.doc.shape_ids(), self.selected)

    def delete_selected(self):
        sel = self.selection()
        if sel:
            self.push_undo()
            for sid in sel:
                self.doc.delete_shape(sid)
            self._selection, self.selected = [], 0
            self._changed(tr("Deleted {count} shapes").format(count=len(sel)) if len(sel) > 1 else tr("Shape deleted"))

    def duplicate(self):
        sel = self.selection()
        if sel:
            self.push_undo()
            copies, active = [], 0
            for sid in sel:
                c = self.doc.duplicate_shape(sid)
                copies.append(c)
                if sid == self.selected:
                    active = c
            self._selection, self.selected = copies, active
            self._changed(tr("Shape duplicated"))

    def reorder(self, delta):
        sel = self.selection()
        if sel:
            self.push_undo()
            # Topmost first when raising (lowest first when lowering): the selection keeps its order.
            moving = [sid for sid in self.doc.shape_ids() if sid in sel]
            for sid in (reversed(moving) if delta > 0 else moving):
                self.doc.move_shape(sid, delta)
            self._changed(tr("Raised") if delta > 0 else tr("Lowered"))

    def nudge(self, dx, dy, amount):
        if not self.selected:
            return
        self.push_undo()
        for sid in self.selection():
            xf = self.doc.shape_transform(sid, self.frame if self.doc.is_animated else None)
            new = list(xf)
            new[0] += dx * amount
            new[1] += dy * amount
            self._set_transform(sid, new, xf)
        self._changed()

    def apply_transform(self):
        if not self.selected:
            return
        cur = self.doc.shape_transform(self.selected, self.frame if self.doc.is_animated else None)
        new = [parse_float(v.get(), c) for v, c in zip(self._xf_vars, cur)]
        if all(abs(a - b) < 1e-6 for a, b in zip(cur, new)):
            return
        self.push_undo()
        # The fields show the active shape; other selected shapes change by the same amount.
        frame = self.frame if self.doc.is_animated else None
        for sid in self.selection():
            if sid == self.selected:
                self._set_transform(sid, new, cur)
                continue
            other = self.doc.shape_transform(sid, frame)
            moved = [o + (n - c) if abs(n - c) > 1e-6 else o for o, n, c in zip(other, new, cur)]
            self._set_transform(sid, moved, other)
        self._changed(tr("Transform updated"))

    def _set_transform(self, shape_id, new, cur=None):
        """Writes a shape transform; animated channels get a key at the current frame."""
        if not self.doc.is_animated:
            self.doc.set_shape_transform(shape_id, new)
            return
        rest = self.doc.shape_transform(shape_id)
        cur = cur or self.doc.shape_transform(shape_id, self.frame)
        interp = self.timeline.interpolation if self.timeline else hg.INTERP_EASE
        for i, prop in enumerate(hg.SHAPE_TRANSFORM_PROPS):
            if abs(new[i] - cur[i]) < 1e-7:
                continue
            if self.doc.track_exists(hg.TARGET_SHAPE, shape_id, prop):
                self.doc.set_key(hg.TARGET_SHAPE, shape_id, prop, self.frame, new[i], interp)
            else:
                rest[i] = new[i]
        self.doc.set_shape_transform(shape_id, rest)

    # ---- animation
    def _key_frames(self):
        if self.selected:
            return self.doc.key_frames(hg.TARGET_SHAPE, self.selected)
        return self.doc.key_frames(hg.TARGET_SHAPE, -1)

    def key_selected(self, frame, interp):
        if not self.selected:
            self.set_status(tr("Select a shape to key"))
            return
        self.push_undo()
        for sid in self.selection():
            values = self.doc.shape_transform(sid, frame)
            for prop, value in zip(hg.SHAPE_TRANSFORM_PROPS, values):
                self.doc.set_key(hg.TARGET_SHAPE, sid, prop, frame, value, interp)
            opacity = self.doc.eval_property(hg.TARGET_SHAPE, sid, hg.PROP_OPACITY, frame)
            self.doc.set_key(hg.TARGET_SHAPE, sid, hg.PROP_OPACITY, frame, opacity, interp)
        self._changed(tr("Keyed shape #{id} at frame {frame}").format(id=self.selected, frame=frame))

    def delete_key(self, frame):
        if self.selected:
            self.push_undo()
            n = sum(self.doc.delete_key(hg.TARGET_SHAPE, sid, frame) for sid in self.selection())
            self._changed(tr("Removed {count} key(s) at frame {frame}").format(count=n, frame=frame))

    # ================================================================ tools / mouse
    def _tool_changed(self):
        self._cancel_polygon()
        hints = {
            "Select": N_("Click a shape to select it; drag to move. Arrow keys nudge."),
            "Rectangle": N_("Drag to draw a rectangle."),
            "Ellipse": N_("Drag to draw an ellipse."),
            "Line": N_("Drag to draw a straight line."),
            "Pen": N_("Drag to draw a freehand stroke."),
            "Polygon": N_("Click to add points; double-click or Enter to close; Esc cancels."),
        }
        self.set_status(tr(hints.get(self.tool.get(), "")) if self.tool.get() in hints else "")

    def _update_location(self, sx, sy):
        """Canvas position under the cursor, shown in the viewport's top-right corner."""
        c = self.canvas
        c.delete("loc")
        x, y = self.to_canvas(sx, sy)
        w = max(16, c.winfo_width())
        item = c.create_text(w - 14, 10, text=f"X {round(x) + 0:.0f}  Y {round(y) + 0:.0f}", anchor=tk.NE, fill="#e8f0e8",
                             font=("TkDefaultFont", 9), tags=("loc",))
        x0, y0, x1, y1 = c.bbox(item)
        c.tag_lower(c.create_rectangle(x0 - 6, y0 - 3, x1 + 6, y1 + 3, fill="#222624", outline="", tags=("loc",)), item)

    def _on_motion(self, event):
        self._update_location(event.x, event.y)
        x, y = self.to_canvas(event.x, event.y)
        if self._poly_points:
            self.canvas.delete("rubber")
            sx, sy = self.to_screen(*self._poly_points[-1])
            self.canvas.create_line(sx, sy, event.x, event.y, fill="#ff8c1a", dash=(3, 2), tags=("preview", "rubber"))
        self.set_status(tr("{tool} · x {x}  y {y} · zoom {zoom}%").format(
            tool=tr(self.tool.get()), x=f"{x:.0f}", y=f"{y:.0f}", zoom=f"{self.zoom * 100:.0f}"))

    def _on_press(self, event):
        self.canvas.focus_set()
        x, y = self.to_canvas(event.x, event.y)
        tool = self.tool.get()
        shift, ctrl = bool(event.state & 0x0001), bool(event.state & 0x0004)
        hit = self.doc.hit_test(x, y, self.frame, tolerance=4.0 / self.zoom) if tool == "Select" else 0
        if tool == "Select" and hit and (shift or ctrl):  # Shift/Ctrl+click adds or removes one shape
            self.toggle_select(hit)
            self._drag = None
            return
        if shift:  # Shift + drag pans
            self._pan_start(event)
            return
        if tool == "Select":
            if not hit:  # empty canvas: box selection (Ctrl adds); a plain click clears the selection
                self._drag = {"kind": "box", "sx": event.x, "sy": event.y, "additive": ctrl}
                return
            if hit not in self.selection():
                self.select(hit)
            elif hit != self.selected:
                self.selected = hit
                self.refresh_panels()
                self.request_render()
            self._drag = {"kind": "move", "x": x, "y": y, "moved": False}
            return
        if not self._layer_writable():
            return
        if tool == "Polygon":
            self._poly_points.append((x, y))
            self._draw_polygon_preview()
            return
        self._drag = {"kind": tool, "x0": x, "y0": y, "points": [(x, y)]}

    def _on_drag(self, event):
        d = self._drag
        if not d:
            return
        if d["kind"] == "pan":
            self._pan_drag(event)
            return
        self._update_location(event.x, event.y)
        if d["kind"] == "box":
            self.canvas.delete("box")
            self.canvas.create_rectangle(d["sx"], d["sy"], event.x, event.y, outline="#ff8c1a", dash=(4, 2), tags=("box",))
            return
        x, y = self.to_canvas(event.x, event.y)
        if d["kind"] == "move":
            if not d["moved"]:
                self.push_undo()
                d["moved"] = True
            for sid in self.selection():  # the whole selection moves together
                xf = self.doc.shape_transform(sid, self.frame if self.doc.is_animated else None)
                new = list(xf)
                new[0] += x - d["x"]
                new[1] += y - d["y"]
                self._set_transform(sid, new, xf)
            d.update(x=x, y=y)
            self.mark_dirty()
            self.request_render()
            return
        c = self.canvas
        c.delete("preview")
        sx0, sy0 = self.to_screen(d["x0"], d["y0"])
        if d["kind"] == "Rectangle":
            c.create_rectangle(sx0, sy0, event.x, event.y, outline="#ff8c1a", dash=(4, 2), tags=("preview",))
        elif d["kind"] == "Ellipse":
            c.create_oval(sx0, sy0, event.x, event.y, outline="#ff8c1a", dash=(4, 2), tags=("preview",))
        elif d["kind"] == "Line":
            c.create_line(sx0, sy0, event.x, event.y, fill="#ff8c1a", width=2, tags=("preview",))
        elif d["kind"] == "Pen":
            lx, ly = d["points"][-1]
            if (x - lx) ** 2 + (y - ly) ** 2 >= (1.5 / self.zoom) ** 2:
                d["points"].append((x, y))
            if len(d["points"]) > 1:
                flat = [v for p in d["points"] for v in self.to_screen(*p)]
                c.create_line(*flat, fill=color_to_hex(self.stroke), width=max(1, self.stroke_width.get() * self.zoom),
                              capstyle=tk.ROUND, joinstyle=tk.ROUND, tags=("preview",))
        d["x1"], d["y1"] = x, y

    def _on_release(self, event):
        d, self._drag = self._drag, None
        self.canvas.delete("preview")
        if not d or d["kind"] in ("pan",):
            return
        if d["kind"] == "box":
            self._box_select(d, event)
            return
        if d["kind"] == "move":
            if d["moved"]:
                n = len(self.selection())
                self._changed(tr("Moved {count} shapes").format(count=n) if n > 1 else tr("Moved shape"))
            return
        fill, stroke, width, opacity = self._current_style()
        x0, y0 = d["x0"], d["y0"]
        x1, y1 = d.get("x1", x0), d.get("y1", y0)
        kind = d["kind"]
        if kind in ("Rectangle", "Ellipse"):
            if abs(x1 - x0) < 2 and abs(y1 - y0) < 2:
                return
            pts = [(min(x0, x1), min(y0, y1)), (abs(x1 - x0), abs(y1 - y0))]
            shape = hg.SHAPE_RECT if kind == "Rectangle" else hg.SHAPE_ELLIPSE
        elif kind == "Line":
            if abs(x1 - x0) < 1 and abs(y1 - y0) < 1:
                return
            pts, shape, fill = [(x0, y0), (x1, y1)], hg.SHAPE_LINE, (0, 0, 0, 0)
        elif kind == "Pen":
            pts = d["points"]
            if len(pts) < 2:
                return
            shape, fill = hg.SHAPE_POLYLINE, (0, 0, 0, 0)
            if stroke[3] <= 0:
                stroke = self.stroke
        else:
            return
        self.push_undo()
        self.selected = self.doc.add_shape(shape, pts, fill=fill, stroke=stroke, stroke_width=width,
                                           opacity=opacity, layer=self.active_layer)
        self._changed(tr("Added {shape}").format(shape=tr(hg.SHAPE_NAMES[shape])))

    def _box_select(self, d, event):
        self.canvas.delete("box")
        sx0, sx1 = sorted((d["sx"], event.x))
        sy0, sy1 = sorted((d["sy"], event.y))
        if sx1 - sx0 < 4 and sy1 - sy0 < 4:  # a click on empty canvas
            if not d["additive"]:
                self.select(0)
            return
        (x0, y0), (x1, y1) = self.to_canvas(sx0, sy0), self.to_canvas(sx1, sy1)
        picked = self.selection() if d["additive"] else []
        for sid in self.doc.shape_ids():  # shapes the box touches, on visible layers
            if not self.doc.layer_props(self.doc.shape_info(sid)["layer"])["visible"]:
                continue
            try:
                bx0, by0, bx1, by1 = self.doc.shape_bounds(sid, self.frame)
            except hg.GfxError:
                continue
            if bx1 >= x0 and bx0 <= x1 and by1 >= y0 and by0 <= y1 and sid not in picked:
                picked.append(sid)
        self.set_selection(picked, self.selected if d["additive"] else 0)

    # ---- right button: a click opens the item menu, a drag pans
    def _on_right_press(self, event):
        self._right = (event.x, event.y)
        self._pan_start(event)

    def _on_right_drag(self, event):
        if self._right is not None:
            if abs(event.x - self._right[0]) + abs(event.y - self._right[1]) < 4:
                return  # still a click
            self._right = None
        self._pan_drag(event)

    def _on_right_release(self, event):
        click, self._right = self._right, None
        self._drag = None
        if click is None:
            return
        x, y = self.to_canvas(event.x, event.y)
        sid = self.doc.hit_test(x, y, self.frame, tolerance=4.0 / self.zoom)
        if sid and sid not in self.selection():
            self.select(sid)
        self._show_context_menu(event.x_root, event.y_root)

    def _popup(self, menu, x_root, y_root):
        themes.style_tree(menu)
        try:
            menu.tk_popup(x_root, y_root)
        finally:
            menu.grab_release()

    def _show_context_menu(self, x_root, y_root):
        m = tk.Menu(self, tearoff=0)
        if self.selection():
            m.add_command(label=tr("Duplicate"), accelerator="Ctrl+D", command=self.duplicate)
            m.add_command(label=tr("Delete"), accelerator="Del", command=self.delete_selected)
            m.add_separator()
            m.add_command(label=tr("Raise"), command=lambda: self.reorder(1))
            m.add_command(label=tr("Lower"), command=lambda: self.reorder(-1))
            m.add_separator()
            m.add_command(label=tr("Fill Colour..."), command=lambda: self._pick("fill"))
            m.add_command(label=tr("Stroke Colour..."), command=lambda: self._pick("stroke"))
            if self.doc.is_animated:
                m.add_separator()
                interp = lambda: self.timeline.interpolation if self.timeline else hg.INTERP_EASE
                m.add_command(label=tr("Key Selection"), command=lambda: self.key_selected(self.frame, interp()))
                m.add_command(label=tr("Delete Keys Here"), command=lambda: self.delete_key(self.frame))
            m.add_separator()
            m.add_command(label=tr("Select All"), accelerator="Ctrl+A", command=self.select_all)
            m.add_command(label=tr("Select None"), command=lambda: self.select(0))
        else:
            m.add_command(label=tr("Select All"), accelerator="Ctrl+A", command=self.select_all)
            m.add_separator()
            m.add_command(label=tr("Fit"), command=self.fit_view)
            m.add_command(label=tr("Actual Size (100%)"),
                          command=lambda: self.set_zoom(1.0, self.canvas.winfo_width() / 2, self.canvas.winfo_height() / 2))
            m.add_command(label=tr("Background colour..."), command=self.pick_background)
        self._popup(m, x_root, y_root)

    def _layer_menu(self, event):
        row = self.layer_list.nearest(event.y)
        if 0 <= row < len(self._layer_ids):  # right click picks the layer
            self.layer_list.selection_clear(0, tk.END)
            self.layer_list.selection_set(row)
            self.active_layer = self._layer_ids[row]
        state = tk.NORMAL if self.active_layer else tk.DISABLED
        m = tk.Menu(self, tearoff=0)
        m.add_command(label=tr("Rename Layer"), command=self.rename_layer, state=state)
        m.add_command(label=tr("Show/Hide"), command=self.toggle_layer_visible, state=state)
        m.add_command(label=tr("Lock"), command=self.toggle_layer_lock, state=state)
        m.add_separator()
        m.add_command(label=tr("Add Layer"), command=self.add_layer)
        m.add_command(label=tr("Delete Layer"), command=self.delete_layer, state=state)
        self._popup(m, event.x_root, event.y_root)
        return "break"

    def _draw_polygon_preview(self):
        c = self.canvas
        c.delete("preview")
        pts = [v for p in self._poly_points for v in self.to_screen(*p)]
        if len(self._poly_points) > 1:
            c.create_line(*pts, fill="#ff8c1a", width=2, tags=("preview",))
        for i in range(0, len(pts), 2):
            c.create_oval(pts[i] - 3, pts[i + 1] - 3, pts[i] + 3, pts[i + 1] + 3, fill="#ff8c1a", outline="", tags=("preview",))

    def _finish_polygon(self):
        pts = self._poly_points
        # A double-click also registers two presses; drop duplicates.
        dedup = [p for i, p in enumerate(pts) if i == 0 or (p[0] - pts[i - 1][0]) ** 2 + (p[1] - pts[i - 1][1]) ** 2 > 1e-6]
        self._cancel_polygon()
        if len(dedup) < 3:
            return
        fill, stroke, width, opacity = self._current_style()
        self.push_undo()
        self.selected = self.doc.add_shape(hg.SHAPE_POLYGON, dedup, fill=fill, stroke=stroke, stroke_width=width,
                                           opacity=opacity, layer=self.active_layer)
        self._changed(tr("Added polygon"))

    def _cancel_polygon(self):
        self._poly_points = []
        self.canvas.delete("preview")
