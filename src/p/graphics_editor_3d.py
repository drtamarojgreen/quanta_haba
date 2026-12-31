"""
graphics_editor_3d.py - 3D modeling, sculpting, rendering and animation workspace.

All heavy lifting (rasterizing the viewport, picking, sculpt brushes, ray
tracing, keyframe evaluation) happens in the multithreaded C++ engine via
habagfx; this module is the Tkinter interaction layer.

Viewport controls
  Left drag            Object mode: select / move the selected object
                       Sculpt mode: sculpt (Ctrl = invert brush)
  Middle/Right drag    orbit          Shift + Middle/Right drag   pan
  Alt + Left drag      orbit          Mouse wheel                 zoom
  F  frame selection   Tab  toggle Object/Sculpt   [ / ]  brush radius
  Delete  delete object   Ctrl+D  duplicate
"""

import math
import os
import time
import tkinter as tk
from tkinter import ttk, filedialog, messagebox, colorchooser, simpledialog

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

SHADING_NAMES = ["Solid", "Lit", "Normals"]
# Names stored in lists (here and in habagfx) that are translated for display.
_TRANSLATABLE = (N_("Solid"), N_("Lit"), N_("Normals"), N_("Object"), N_("Sculpt"),
                 N_("Cube"), N_("Plane"), N_("UV Sphere"), N_("Ico Sphere"), N_("Cylinder"), N_("Cone"), N_("Torus"),
                 N_("Draw"), N_("Inflate"), N_("Smooth"), N_("Flatten"), N_("Pinch"), N_("Grab"), N_("Crease"),
                 N_("Duplicate"), N_("Delete"), N_("Subdivide"), N_("Frame"), N_("Outliner"), N_("Transform"),
                 N_("Material"), N_("Sculpt Brush"), N_("Location"), N_("Rotation"), N_("Scale"),
                 N_("Roughness"), N_("Metallic"), N_("Emission"), N_("Radius px"), N_("Strength"))


# ---------------------------------------------------------------- camera math
def _sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def _mul(a, s):
    return (a[0] * s, a[1] * s, a[2] * s)


def _dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def _norm(a):
    l = math.sqrt(_dot(a, a))
    return _mul(a, 1.0 / l) if l > 1e-12 else (0.0, 0.0, 0.0)


def camera_ray(cam, x, y, width, height):
    """Ray through pixel (x, y); matches the engine's Camera::rayFromNdc."""
    pos, target, up, fov = tuple(cam[0:3]), tuple(cam[3:6]), tuple(cam[6:9]), cam[9]
    f = _norm(_sub(target, pos))
    s = _norm(_cross(f, up))
    u = _cross(s, f)
    th = math.tan(math.radians(fov) * 0.5)
    aspect = width / max(1, height)
    nx = (x / width) * 2 - 1
    ny = 1 - (y / height) * 2
    d = _norm(_add(_add(f, _mul(s, nx * th * aspect)), _mul(u, ny * th)))
    return pos, d, f


def ray_plane(origin, direction, point, normal):
    denom = _dot(direction, normal)
    if abs(denom) < 1e-9:
        return None
    t = _dot(_sub(point, origin), normal) / denom
    return _add(origin, _mul(direction, t)) if t > 0 else None


def world_per_pixel(cam, point, height):
    dist = math.sqrt(_dot(_sub(point, tuple(cam[0:3])), _sub(point, tuple(cam[0:3]))))
    return dist * 2.0 * math.tan(math.radians(cam[9]) * 0.5) / max(1, height)


class Editor3D(GraphicsEditorBase):
    kind_label = "3D"

    def __init__(self, master, doc, host=None, path=None):
        super().__init__(master, doc, host, path)
        self.selected = 0          # the active object (0 = none)
        self._selection = []       # multi-selection in selection order; see selection()
        self._right = None         # right button pressed, not dragged yet -> item menu on release
        self.mode = tk.StringVar(value="Object")
        self.shading = tk.StringVar(value="Solid")
        self.wireframe = tk.BooleanVar(value=False)
        self.grid = tk.BooleanVar(value=True)
        self.brush = tk.StringVar(value="Draw")
        self.brush_radius = tk.IntVar(value=50)      # pixels
        self.brush_strength = tk.DoubleVar(value=0.5)
        self.brush_invert = tk.BooleanVar(value=False)
        self.symmetry = tk.BooleanVar(value=True)
        self.status_var = tk.StringVar(value="")
        self._drag = None
        self._last_render_ms = 0.0
        self._xf_vars = [tk.StringVar() for _ in range(9)]
        self._mat_vars = {"roughness": tk.DoubleVar(), "metallic": tk.DoubleVar(), "emission": tk.DoubleVar()}
        self._suspend_material = False
        self.timeline = None
        self._build()
        if not doc.node_ids():
            doc.frame_camera()
        themes.style_tree(self)
        self.refresh_panels()
        self.later(50, self.request_render)

    # ================================================================ layout
    def _build(self):
        tools = tk.Frame(self, bg=PANEL_BG)
        tools.pack(side=tk.TOP, fill=tk.X, padx=4, pady=(4, 0))
        seg = tk.Frame(tools, bg=PANEL_BG)
        seg.pack(side=tk.LEFT)
        for m in ("Object", "Sculpt"):
            tk.Radiobutton(seg, text=tr(m), value=m, variable=self.mode, indicatoron=False, padx=6,
                           selectcolor=LUSH_GREEN, command=self._mode_changed).pack(side=tk.LEFT)
        add = tk.Menubutton(tools, text=tr("Add ▾"), relief=tk.RAISED, bg="#e8f5e8")
        menu = tk.Menu(add, tearoff=0)
        for i, name in enumerate(hg.PRIMITIVE_NAMES):
            menu.add_command(label=tr(name), command=lambda p=i: self.add_primitive(p))
        menu.add_separator()
        menu.add_command(label=tr("Import OBJ..."), command=self.import_obj)
        add["menu"] = menu
        add.pack(side=tk.LEFT, padx=(10, 2))
        for text, cmd in (("Duplicate", self.duplicate), ("Delete", self.delete_selected),
                          ("Subdivide", self.subdivide), ("Smooth", self.smooth_mesh), ("Frame", self.frame_selected)):
            tk.Button(tools, text=tr(text), command=cmd, relief=tk.FLAT, bg="#e8f5e8").pack(side=tk.LEFT, padx=1)
        tk.Label(tools, text=tr("Shading"), bg=PANEL_BG).pack(side=tk.LEFT, padx=(12, 2))
        self._shading_display = tk.StringVar(value=tr(self.shading.get()))
        sh = ttk.Combobox(tools, textvariable=self._shading_display, values=[tr(n) for n in SHADING_NAMES], width=9,
                          state="readonly")
        sh.pack(side=tk.LEFT)
        sh.bind("<<ComboboxSelected>>", lambda e: self._shading_selected())
        tk.Checkbutton(tools, text=tr("Wire"), variable=self.wireframe, command=self.request_render, bg=PANEL_BG).pack(side=tk.LEFT)
        tk.Checkbutton(tools, text=tr("Grid"), variable=self.grid, command=self.request_render, bg=PANEL_BG).pack(side=tk.LEFT)
        themes.set_role(tk.Button(tools, text=tr("Render…"), command=self.render_image_dialog, relief=tk.FLAT),
                        "accent").pack(side=tk.RIGHT, padx=2)

        themes.set_role(tk.Label(self, textvariable=self.status_var, anchor=tk.W), "status").pack(side=tk.BOTTOM, fill=tk.X)
        if self.doc.is_animated:
            self.timeline = Timeline(self, self.doc, on_frame=self.set_frame, on_key=self.key_selected,
                                     on_delete_key=self.delete_key, get_key_frames=self._key_frames,
                                     extra_buttons=((tr("◆ Camera"), self.key_camera),))
            self.timeline.pack(side=tk.BOTTOM, fill=tk.X, padx=4)

        body = tk.PanedWindow(self, orient=tk.HORIZONTAL, sashwidth=5, bg=PANEL_BG)
        body.pack(fill=tk.BOTH, expand=True, padx=4, pady=4)
        self.canvas = themes.set_role(tk.Canvas(body, bg="#1e2226", highlightthickness=0, cursor="crosshair",
                                                width=720, height=480), "skip")
        body.add(self.canvas, stretch="always", minsize=200)
        self.viewport = ViewportImage(self.canvas)
        side = ScrollableFrame(body, width=270)
        body.add(side, stretch="never", minsize=270)
        self._build_side(side.inner)

        c = self.canvas
        c.bind("<Configure>", lambda e: self.request_render())
        c.bind("<ButtonPress-1>", self._on_left_press)
        c.bind("<B1-Motion>", self._on_left_drag)
        c.bind("<ButtonRelease-1>", self._on_left_release)
        c.bind("<ButtonPress-2>", self._on_nav_press)
        c.bind("<B2-Motion>", self._on_nav_drag)
        # Right button: click -> item menu, drag -> orbit (Shift: pan).
        c.bind("<ButtonPress-3>", self._on_right_press)
        c.bind("<B3-Motion>", self._on_right_drag)
        c.bind("<ButtonRelease-3>", self._on_right_release)
        c.bind("<MouseWheel>", lambda e: self._zoom(1 if e.delta > 0 else -1))
        c.bind("<Button-4>", lambda e: self._zoom(1))
        c.bind("<Button-5>", lambda e: self._zoom(-1))
        c.bind("<Motion>", self._on_motion)
        c.bind("<Leave>", lambda e: c.delete("brush", "loc"))
        c.bind("<Enter>", lambda e: c.focus_set())
        c.bind("<Key-f>", lambda e: self.frame_selected())
        c.bind("<Tab>", self._toggle_mode)
        c.bind("<Delete>", lambda e: self.delete_selected())
        c.bind("<Control-d>", lambda e: self.duplicate())
        c.bind("<Control-a>", lambda e: (self.select_all(), "break")[1])
        c.bind("<bracketleft>", lambda e: self._resize_brush(0.85))
        c.bind("<bracketright>", lambda e: self._resize_brush(1.18))

    def _section(self, parent, title):
        f = tk.LabelFrame(parent, text=tr(title), bg=PANEL_BG, fg=FOREST_GREEN, padx=4, pady=2)
        f.pack(fill=tk.X, padx=4, pady=3)
        return f

    def _build_side(self, side):
        out = self._section(side, "Outliner")
        # Ctrl+click / Shift+click select several objects; right click opens the item menu.
        self.outliner = tk.Listbox(out, height=7, exportselection=False, activestyle="none", selectmode=tk.EXTENDED)
        self.outliner.pack(fill=tk.X)
        self.outliner.bind("<<ListboxSelect>>", self._outliner_select)
        self.outliner.bind("<Button-3>", self._outliner_menu)
        self.outliner.bind("<Double-Button-1>", lambda e: self.rename_selected())
        row = tk.Frame(out, bg=PANEL_BG)
        row.pack(fill=tk.X)
        tk.Button(row, text=tr("Show/Hide"), command=self.toggle_visible, relief=tk.FLAT, bg="#e8f5e8").pack(side=tk.LEFT)
        tk.Button(row, text=tr("Rename"), command=self.rename_selected, relief=tk.FLAT, bg="#e8f5e8").pack(side=tk.LEFT, padx=2)
        self.stats_label = themes.set_role(tk.Label(out, text="", bg=PANEL_BG, fg=PLUM, anchor=tk.W), "secondary")
        self.stats_label.pack(fill=tk.X)

        xf = self._section(side, "Transform")
        for r, label in enumerate(("Location", "Rotation", "Scale")):
            tk.Label(xf, text=tr(label), bg=PANEL_BG, width=9, anchor=tk.W).grid(row=r, column=0)
            for k in range(3):
                e = tk.Entry(xf, textvariable=self._xf_vars[r * 3 + k], width=6)
                e.grid(row=r, column=k + 1, padx=1, pady=1)
                e.bind("<Return>", lambda ev: self.apply_transform())
                e.bind("<FocusOut>", lambda ev: self.apply_transform())
        themes.set_role(tk.Label(xf, text=tr("X / Y / Z — Enter applies"), font=("TkDefaultFont", 7)), "muted").grid(
            row=3, column=1, columnspan=3)

        mat = self._section(side, "Material")
        row = tk.Frame(mat, bg=PANEL_BG)
        row.pack(fill=tk.X)
        tk.Label(row, text=tr("Base colour"), bg=PANEL_BG).pack(side=tk.LEFT)
        self.color_button = themes.set_role(tk.Button(row, width=6, command=self.pick_color, relief=tk.GROOVE), "skip")
        self.color_button.pack(side=tk.LEFT, padx=6)
        for key, hi in (("roughness", 1.0), ("metallic", 1.0), ("emission", 4.0)):
            r = tk.Frame(mat, bg=PANEL_BG)
            r.pack(fill=tk.X)
            tk.Label(r, text=tr(key.capitalize()), width=10, anchor=tk.W, bg=PANEL_BG).pack(side=tk.LEFT)
            s = tk.Scale(r, from_=0.0, to=hi, resolution=0.01, orient=tk.HORIZONTAL, variable=self._mat_vars[key],
                         showvalue=True, bg=PANEL_BG, highlightthickness=0, length=150)
            s.pack(side=tk.LEFT, fill=tk.X, expand=True)
            s.bind("<ButtonRelease-1>", lambda e: self.apply_material())

        sc = self._section(side, "Sculpt Brush")
        brushes = tk.Frame(sc, bg=PANEL_BG)
        brushes.pack(fill=tk.X)
        for i, name in enumerate(hg.BRUSH_NAMES):
            tk.Radiobutton(brushes, text=tr(name), value=name, variable=self.brush, indicatoron=False, padx=6,
                           selectcolor=LUSH_GREEN, command=lambda: self.mode.set("Sculpt")).grid(row=i // 3, column=i % 3, sticky="ew")
        for label, var, lo, hi, res in (("Radius px", self.brush_radius, 4, 300, 1), ("Strength", self.brush_strength, 0.01, 1.0, 0.01)):
            r = tk.Frame(sc, bg=PANEL_BG)
            r.pack(fill=tk.X)
            tk.Label(r, text=tr(label), width=10, anchor=tk.W, bg=PANEL_BG).pack(side=tk.LEFT)
            tk.Scale(r, from_=lo, to=hi, resolution=res, orient=tk.HORIZONTAL, variable=var, bg=PANEL_BG,
                     highlightthickness=0, length=150).pack(side=tk.LEFT, fill=tk.X, expand=True)
        r = tk.Frame(sc, bg=PANEL_BG)
        r.pack(fill=tk.X)
        tk.Checkbutton(r, text=tr("Invert (Ctrl)"), variable=self.brush_invert, bg=PANEL_BG).pack(side=tk.LEFT)
        tk.Checkbutton(r, text=tr("X Symmetry"), variable=self.symmetry, bg=PANEL_BG).pack(side=tk.LEFT)
        themes.set_role(tk.Label(side, text=tr("MMB/RMB orbit · Shift pan · wheel zoom\nF frame · Tab mode · [ ] brush size"),
                                 justify=tk.LEFT, wraplength=250), "muted").pack(anchor=tk.W, padx=6, pady=4)

    # ================================================================ shading helpers
    def _set_shading(self, name):
        self.shading.set(name)
        self._shading_display.set(tr(name))
        self.request_render()

    def _shading_selected(self):
        labels = [tr(n) for n in SHADING_NAMES]
        shown = self._shading_display.get()
        self.shading.set(SHADING_NAMES[labels.index(shown)] if shown in labels else "Solid")
        self.request_render()

    # ================================================================ panels
    def refresh_panels(self):
        ids = self.doc.node_ids()
        if self.selected not in ids:
            self.selected = 0
        selection = self.selection()
        self.outliner.delete(0, tk.END)
        self._outliner_ids = ids
        for nid in ids:
            label = self.doc.node_name(nid)
            if not self.doc.node_visible(nid):
                label += "  " + tr("(hidden)")
            self.outliner.insert(tk.END, label)
            if nid in selection:
                self.outliner.selection_set(tk.END)
        state = tk.NORMAL if self.selected else tk.DISABLED
        if self.selected:
            values = self.doc.node_transform(self.selected, self.frame if self.doc.is_animated else None)
            for var, v in zip(self._xf_vars, values):
                var.set(f"{v:.3f}".rstrip("0").rstrip(".") if abs(v) < 1e6 else str(v))
            m = self.doc.node_material(self.selected)
            self.color_button.config(bg=color_to_hex(m["color"]), state=state)
            self._suspend_material = True
            for key in ("roughness", "metallic", "emission"):
                self._mat_vars[key].set(round(m[key], 3))
            self._suspend_material = False
            v, t = self.doc.mesh_stats(self.selected)
            if len(selection) > 1:
                self.stats_label.config(text=tr("{count} objects selected").format(count=len(selection)))
            else:
                self.stats_label.config(text=tr("{vertices} vertices · {triangles} triangles").format(
                    vertices=f"{v:,}", triangles=f"{t:,}"))
        else:
            for var in self._xf_vars:
                var.set("")
            self.color_button.config(bg="#cccccc")
            self.stats_label.config(text=tr("{count} object(s)").format(count=len(ids)))
        if self.timeline is not None:
            self.timeline.redraw()

    def _outliner_select(self, event=None):
        ids = [self._outliner_ids[i] for i in self.outliner.curselection() if i < len(self._outliner_ids)]
        active = self.selected if self.selected in ids else (ids[-1] if ids else 0)
        try:  # the row that was clicked last becomes the active object
            anchor = self.outliner.index(tk.ACTIVE)
            if 0 <= anchor < len(self._outliner_ids) and self._outliner_ids[anchor] in ids:
                active = self._outliner_ids[anchor]
        except tk.TclError:
            pass
        self.set_selection(ids, active)

    def _outliner_menu(self, event):
        row = self.outliner.nearest(event.y)
        bbox = self.outliner.bbox(row) if row >= 0 else None
        if bbox and bbox[1] <= event.y <= bbox[1] + bbox[3]:
            nid = self._outliner_ids[row]
            if nid not in self.selection():
                self.select(nid)
        elif self.selection():
            self.select(0)
        self._show_context_menu(event.x_root, event.y_root)
        return "break"

    # ---- selection: the active object first; Shift/Ctrl+click toggles, a drag on empty space box-selects
    def selection(self):
        if not self.selected:
            return []
        ids = set(self.doc.node_ids())
        if self.selected not in self._selection:
            return [self.selected] if self.selected in ids else []
        return [self.selected] + [i for i in self._selection if i != self.selected and i in ids]

    def set_selection(self, ids, active=0):
        existing = set(self.doc.node_ids())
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
            self.set_status(tr("{count} objects selected").format(count=len(sel)))
        elif active:
            self.set_status(tr("Selected {name}").format(name=self.doc.node_name(active)))

    def select(self, node_id):
        self.set_selection([node_id] if node_id else [], node_id or 0)

    def toggle_select(self, node_id):
        cur = self.selection()
        if node_id in cur:
            cur.remove(node_id)
            self.set_selection(cur, cur[0] if cur else 0)
        else:
            self.set_selection(cur + [node_id], node_id)

    def select_all(self):
        self.set_selection(self.doc.node_ids(), self.selected)

    # ================================================================ rendering
    def render_viewport(self):
        w, h = max(16, self.canvas.winfo_width()), max(16, self.canvas.winfo_height())
        flags = (hg.FLAG_WIREFRAME if self.wireframe.get() else 0) | (hg.FLAG_GRID if self.grid.get() else 0)
        buf = self.viewport.buffer_for(w, h)
        t0 = time.perf_counter()
        self.doc.render3d(w, h, self.frame, SHADING_NAMES.index(self.shading.get()), flags,
                          self.selection() if self.mode.get() == "Object" else 0, buffer=buf)
        self._last_render_ms = (time.perf_counter() - t0) * 1000
        self.viewport.show(buf, w, h)
        self.canvas.delete("hud")
        hud = tr("{mode} mode · {shading} · {ms} ms · {threads} threads").format(
            mode=tr(self.mode.get()), shading=tr(self.shading.get()), ms=f"{self._last_render_ms:.1f}",
            threads=hg.thread_count())
        if self.doc.is_animated:
            hud += " · " + tr("frame {frame}").format(frame=int(self.frame))
        self.canvas.create_text(8, 8, text=hud, anchor=tk.NW, fill="#c8d4c8", font=("TkDefaultFont", 8), tags=("hud",))
        self.canvas.tag_raise("loc")
        self.canvas.tag_raise("box")

    # ================================================================ actions
    def _changed(self, status=None):
        self.mark_dirty()
        self.refresh_panels()
        self.request_render()
        if status:
            self.set_status(status)

    def add_primitive(self, prim):
        self.push_undo()
        nid = self.doc.add_primitive(prim)
        if prim in (hg.PRIM_PLANE,):
            self.doc.set_node_transform(nid, [0, 0, 0, 0, 0, 0, 2, 2, 2])
        self.selected = nid
        if len(self.doc.node_ids()) == 1:
            self.doc.frame_camera()
        self._changed(tr("Added {name}").format(name=self.doc.node_name(nid)))
        self.log(tr("3D: added {kind} ({name})").format(kind=tr(hg.PRIMITIVE_NAMES[prim]), name=self.doc.node_name(nid)))

    def _require_selection(self):
        if not self.selected:
            self.set_status(tr("Select an object first"))
            return False
        return True

    def duplicate(self):
        if self._require_selection():
            self.push_undo()
            copies, active = [], 0
            for nid in self.selection():
                c = self.doc.duplicate_node(nid)
                copies.append(c)
                if nid == self.selected:
                    active = c
            self._selection, self.selected = copies, active  # the copies become the selection
            self._changed(tr("Duplicated"))

    def delete_selected(self):
        if self._require_selection():
            self.push_undo()
            sel = self.selection()
            name = self.doc.node_name(self.selected)
            for nid in sel:
                self.doc.delete_node(nid)
            self._selection, self.selected = [], 0
            self._changed(tr("Deleted {count} objects").format(count=len(sel)) if len(sel) > 1
                          else tr("Deleted {name}").format(name=name))

    def subdivide(self):
        if not self._require_selection():
            return
        t = sum(self.doc.mesh_stats(nid)[1] for nid in self.selection())
        if t * 4 > 1_500_000 and not messagebox.askyesno(
                tr("Subdivide"), tr("This produces {count} triangles and may slow the viewport. Continue?").format(
                    count=f"{t * 4:,}"), parent=self):
            return
        self.push_undo()
        tris = 0
        try:
            for nid in self.selection():
                tris += self.doc.subdivide(nid)
        except hg.GfxError as exc:
            self.doc.undo()
            self.refresh_panels()
            self.request_render()
            messagebox.showerror(tr("Subdivide"), str(exc), parent=self)
            return
        self._changed(tr("Subdivided: {count} triangles").format(count=f"{tris:,}"))

    def smooth_mesh(self):
        if self._require_selection():
            self.push_undo()
            for nid in self.selection():
                self.doc.smooth_mesh(nid, 2, 0.5)
            self._changed(tr("Smoothed mesh"))

    def frame_selected(self):
        self.doc.frame_camera(self.selected)
        self.request_render()

    def frame_all(self):
        self.doc.frame_camera(0)
        self.request_render()

    def toggle_visible(self):
        if self._require_selection():
            self.push_undo()
            show = not self.doc.node_visible(self.selected)  # all follow the active object
            for nid in self.selection():
                self.doc.set_node_visible(nid, show)
            self._changed()

    def rename_selected(self):
        if not self._require_selection():
            return
        name = simpledialog.askstring(tr("Rename"), tr("Object name:"), initialvalue=self.doc.node_name(self.selected), parent=self)
        if name:
            self.push_undo()
            self.doc.set_node_name(self.selected, name.strip())
            self._changed()

    def apply_transform(self):
        if not self.selected:
            return
        cur = self.doc.node_transform(self.selected, self.frame if self.doc.is_animated else None)
        new = [parse_float(v.get(), c) for v, c in zip(self._xf_vars, cur)]
        if all(abs(a - b) < 1e-6 for a, b in zip(cur, new)):
            return
        self.push_undo()
        # The fields show the active object; other selected objects change by the same amount.
        frame = self.frame if self.doc.is_animated else None
        for nid in self.selection():
            if nid == self.selected:
                self._set_transform(nid, new, cur)
                continue
            other = self.doc.node_transform(nid, frame)
            moved = [o + (n - c) if abs(n - c) > 1e-6 else o for o, n, c in zip(other, new, cur)]
            self._set_transform(nid, moved, other)
        self._changed(tr("Transform updated"))

    def _set_transform(self, node_id, new, cur=None):
        """Writes a transform; animated channels get a key at the current frame (auto-key)."""
        if not self.doc.is_animated:
            self.doc.set_node_transform(node_id, new)
            return
        rest = self.doc.node_transform(node_id)
        cur = cur or self.doc.node_transform(node_id, self.frame)
        interp = self.timeline.interpolation if self.timeline else hg.INTERP_EASE
        for i, prop in enumerate(hg.NODE_TRANSFORM_PROPS):
            if abs(new[i] - cur[i]) < 1e-7:
                continue
            if self.doc.track_exists(hg.TARGET_NODE, node_id, prop):
                self.doc.set_key(hg.TARGET_NODE, node_id, prop, self.frame, new[i], interp)
            else:
                rest[i] = new[i]
        self.doc.set_node_transform(node_id, rest)

    def pick_color(self):
        if not self.selected:
            return
        m = self.doc.node_material(self.selected)
        result = colorchooser.askcolor(color=color_to_hex(m["color"]), title=tr("Base colour"), parent=self)
        if result and result[0]:
            r, g, b = (c / 255.0 for c in result[0])
            self.push_undo()
            for nid in self.selection():
                alpha = self.doc.node_material(nid)["color"][3]
                self.doc.set_node_material(nid, color=(r, g, b, alpha))
            self._changed(tr("Material updated"))

    def apply_material(self):
        if not self.selected or self._suspend_material:
            return
        self.push_undo()
        for nid in self.selection():
            self.doc.set_node_material(nid, roughness=self._mat_vars["roughness"].get(),
                                       metallic=self._mat_vars["metallic"].get(), emission=self._mat_vars["emission"].get())
        if self.shading.get() == "Solid":
            self._set_shading("Lit")
        self._changed(tr("Material updated"))

    # ---- animation
    def _key_frames(self):
        if self.selected:
            return self.doc.key_frames(hg.TARGET_NODE, self.selected)
        return self.doc.key_frames(hg.TARGET_NODE, -1)

    def key_selected(self, frame, interp):
        if not self._require_selection():
            return
        self.push_undo()
        # Key what the user sees (evaluated pose).
        for nid in self.selection():
            values = self.doc.node_transform(nid, frame)
            for prop, value in zip(hg.NODE_TRANSFORM_PROPS, values):
                self.doc.set_key(hg.TARGET_NODE, nid, prop, frame, value, interp)
        self._changed(tr("Keyed {name} at frame {frame}").format(name=self.doc.node_name(self.selected), frame=frame))

    def key_camera(self):
        self.push_undo()
        frame = self.timeline.frame if self.timeline else 0
        self.doc.key_transform(hg.TARGET_CAMERA, 0, frame, self.timeline.interpolation if self.timeline else hg.INTERP_EASE)
        self._changed(tr("Keyed render camera at frame {frame} (used by Render Animation)").format(frame=frame))

    def delete_key(self, frame):
        if not self._require_selection():
            return
        self.push_undo()
        n = sum(self.doc.delete_key(hg.TARGET_NODE, nid, frame) for nid in self.selection())
        self._changed(tr("Removed {count} key(s) at frame {frame}").format(count=n, frame=frame))

    # ---- files
    def import_obj(self):
        path = filedialog.askopenfilename(parent=self, filetypes=[(tr("Wavefront OBJ"), "*.obj"), (tr("All Files"), "*.*")])
        if not path:
            return
        self.push_undo()
        try:
            self.selected = self.doc.import_obj(path)
        except hg.GfxError as exc:
            messagebox.showerror(tr("Import OBJ"), str(exc), parent=self)
            return
        self.doc.frame_camera(self.selected)
        self._changed(tr("Imported {name}").format(name=os.path.basename(path)))
        self.log(tr("Imported {name}").format(name=path))

    def export_obj(self):
        path = filedialog.asksaveasfilename(parent=self, defaultextension=".obj",
                                            filetypes=[(tr("Wavefront OBJ"), "*.obj"), (tr("All Files"), "*.*")])
        if not path:
            return
        try:
            n = self.doc.export_obj(path, 0)
        except hg.GfxError as exc:
            messagebox.showerror(tr("Export OBJ"), str(exc), parent=self)
            return
        self.set_status(tr("Exported {count} object(s) to {name}").format(count=n, name=os.path.basename(path)))
        self.log(tr("Exported {count} object(s) to {name}").format(count=n, name=path))

    # ================================================================ interaction
    def _toggle_mode(self, event=None):
        self.mode.set("Sculpt" if self.mode.get() == "Object" else "Object")
        self._mode_changed()
        return "break"

    def _mode_changed(self):
        self.canvas.delete("brush")
        self.request_render()
        self.set_status(tr("Sculpt: drag on a mesh (Ctrl inverts). Subdivide for more detail.") if self.mode.get() == "Sculpt"
                        else tr("Object: click to select, drag the selection to move it."))

    def _resize_brush(self, factor):
        self.brush_radius.set(int(max(4, min(300, self.brush_radius.get() * factor))))

    def _size(self):
        return max(16, self.canvas.winfo_width()), max(16, self.canvas.winfo_height())

    def _update_location(self, x, y):
        """Grid position under the cursor (ground plane y = 0), shown in the viewport's top-right corner."""
        c = self.canvas
        c.delete("loc")
        w, h = self._size()
        origin, d, _ = camera_ray(self.doc.camera(), x, y, w, h)
        if abs(d[1]) > 1e-6 and -origin[1] / d[1] > 0:
            t = -origin[1] / d[1]
            gx, gz = origin[0] + d[0] * t + 0.0, origin[2] + d[2] * t + 0.0
            text = f"X {gx:.2f}  Z {gz:.2f}".replace("-0.00", "0.00")
        else:
            text = "X –  Z –"  # above the horizon
        item = c.create_text(w - 14, 10, text=text, anchor=tk.NE, fill="#e8f0e8", font=("TkDefaultFont", 9), tags=("loc",))
        x0, y0, x1, y1 = c.bbox(item)
        c.tag_lower(c.create_rectangle(x0 - 6, y0 - 3, x1 + 6, y1 + 3, fill="#222624", outline="", tags=("loc",)), item)

    def _on_motion(self, event):
        self._update_location(event.x, event.y)
        self.canvas.delete("brush")
        if self.mode.get() == "Sculpt":
            r = self.brush_radius.get()
            self.canvas.create_oval(event.x - r, event.y - r, event.x + r, event.y + r, outline="#ff8c1a",
                                    width=1, tags=("brush",))

    def _on_nav_press(self, event):
        self._drag = {"kind": "nav", "x": event.x, "y": event.y}

    # Right button: a click opens the item menu, a drag orbits (Shift: pans).
    def _on_right_press(self, event):
        self._right = (event.x, event.y)
        self._on_nav_press(event)

    def _on_right_drag(self, event):
        if self._right is not None:
            if abs(event.x - self._right[0]) + abs(event.y - self._right[1]) < 4:
                return  # still a click
            self._right = None
        self._on_nav_drag(event)

    def _on_right_release(self, event):
        click, self._right = self._right, None
        self._drag = None
        if click is None:
            return
        w, h = self._size()
        hit = self.doc.pick(event.x, event.y, w, h, self.frame)
        self._context_node = hit[0] if hit else 0
        if hit and self.mode.get() == "Object" and hit[0] not in self.selection():
            self.select(hit[0])
        self._show_context_menu(event.x_root, event.y_root)

    def _show_context_menu(self, x_root, y_root):
        m = tk.Menu(self, tearoff=0)
        sel = self.selection()
        if self.mode.get() == "Sculpt":
            for name in hg.BRUSH_NAMES:
                m.add_radiobutton(label=tr(name), variable=self.brush, value=name)
            m.add_separator()
            m.add_checkbutton(label=tr("Invert (Ctrl)"), variable=self.brush_invert)
            m.add_checkbutton(label=tr("X Symmetry"), variable=self.symmetry)
            m.add_separator()
            m.add_command(label=tr("Object Mode"), accelerator="Tab", command=self._toggle_mode)
        elif sel:
            m.add_command(label=tr("Duplicate"), accelerator="Ctrl+D", command=self.duplicate)
            m.add_command(label=tr("Delete"), accelerator="Del", command=self.delete_selected)
            m.add_separator()
            m.add_command(label=tr("Show/Hide"), command=self.toggle_visible)
            m.add_command(label=tr("Rename..."), command=self.rename_selected, state=tk.NORMAL if len(sel) == 1 else tk.DISABLED)
            m.add_command(label=tr("Frame Selected"), accelerator="F", command=self.frame_selected)
            m.add_separator()
            m.add_command(label=tr("Subdivide"), command=self.subdivide)
            m.add_command(label=tr("Smooth"), command=self.smooth_mesh)
            m.add_command(label=tr("Colour..."), command=self.pick_color)
            if self.doc.is_animated:
                m.add_separator()
                interp = lambda: self.timeline.interpolation if self.timeline else hg.INTERP_EASE
                m.add_command(label=tr("Key Selection"), command=lambda: self.key_selected(self.frame, interp()))
                m.add_command(label=tr("Delete Keys Here"), command=lambda: self.delete_key(self.frame))
            m.add_separator()
            m.add_command(label=tr("Select All"), accelerator="Ctrl+A", command=self.select_all)
            m.add_command(label=tr("Select None"), command=lambda: self.select(0))
        else:
            m.add_command(label=tr("Add Object"), state=tk.DISABLED)
            for i, name in enumerate(hg.PRIMITIVE_NAMES):
                m.add_command(label="    " + tr(name), command=lambda p=i: self.add_primitive(p))
            m.add_command(label=tr("Import OBJ..."), command=self.import_obj)
            m.add_separator()
            m.add_command(label=tr("Select All"), accelerator="Ctrl+A", command=self.select_all,
                          state=tk.NORMAL if self.doc.node_ids() else tk.DISABLED)
            m.add_command(label=tr("Frame All"), command=self.frame_all)
        themes.style_tree(m)
        try:
            m.tk_popup(x_root, y_root)
        finally:
            m.grab_release()

    def _on_nav_drag(self, event):
        if not self._drag or self._drag.get("kind") != "nav":
            return
        dx, dy = event.x - self._drag["x"], event.y - self._drag["y"]
        self._drag.update(x=event.x, y=event.y)
        if event.state & 0x0001:  # Shift -> pan
            h = self._size()[1]
            self.doc.pan_camera(dx / h, dy / h)
        else:
            self.doc.orbit_camera(dx * 0.4, dy * 0.4)
        self._update_location(event.x, event.y)
        self.request_render()

    def _zoom(self, direction):
        self.doc.dolly_camera(0.88 if direction > 0 else 1 / 0.88)
        self.request_render()

    def _on_left_press(self, event):
        self.canvas.focus_set()
        if event.state & 0x0008 or event.state & 0x0080:  # Alt -> orbit
            self._on_nav_press(event)
            return
        w, h = self._size()
        if self.mode.get() == "Sculpt":
            hit = self.doc.pick(event.x, event.y, w, h, self.frame, self.selected or 0)
            if hit is None and self.selected:
                hit = self.doc.pick(event.x, event.y, w, h, self.frame)
            if hit is None:
                self._drag = None
                return
            node, pos, normal = hit
            if node != self.selected:
                self.selected = node
                self.refresh_panels()
            self.push_undo()
            invert = self.brush_invert.get() != bool(event.state & 0x0004)
            self._drag = {"kind": "sculpt", "node": node, "last": pos, "normal": normal, "invert": invert,
                          "grab_point": pos, "x": event.x, "y": event.y, "dabs": 0}
            if self.brush.get() != "Grab":
                self._dab(pos, normal)
            return
        # Object mode: select, and start moving the selection in the view plane.
        hit = self.doc.pick(event.x, event.y, w, h, self.frame)
        additive = bool(event.state & 0x0001 or event.state & 0x0004)  # Shift / Ctrl
        if hit is None:  # empty space: box selection (a plain click clears the selection on release)
            self._drag = {"kind": "box", "x0": event.x, "y0": event.y, "additive": additive}
            return
        node, pos, _ = hit
        if additive:  # Shift/Ctrl+click adds or removes one object
            self.toggle_select(node)
            self._drag = None
            return
        if node not in self.selection():
            self.select(node)
        elif node != self.selected:  # keep the group, change the active object
            self.selected = node
            self.refresh_panels()
            self.request_render()
        self._drag = {"kind": "move", "node": node, "anchor": pos, "moved": False}

    def _view_plane_point(self, x, y, anchor):
        cam = self.doc.camera()
        w, h = self._size()
        origin, direction, forward = camera_ray(cam, x, y, w, h)
        return ray_plane(origin, direction, anchor, forward)

    def _on_left_drag(self, event):
        d = self._drag
        if not d:
            return
        if d["kind"] == "nav":
            self._on_nav_drag(event)
            return
        w, h = self._size()
        self._update_location(event.x, event.y)
        if d["kind"] == "box":
            self.canvas.delete("box")
            self.canvas.create_rectangle(d["x0"], d["y0"], event.x, event.y, outline="#ff8c1a", dash=(4, 2), tags=("box",))
            return
        if d["kind"] == "move":
            p = self._view_plane_point(event.x, event.y, d["anchor"])
            if p is None:
                return
            delta = _sub(p, d["anchor"])
            if not d["moved"]:
                self.push_undo()
                d["moved"] = True
            for nid in self.selection():  # the whole selection moves together
                xf = self.doc.node_transform(nid, self.frame if self.doc.is_animated else None)
                new = list(xf)
                for i in range(3):
                    new[i] += delta[i]
                self._set_transform(nid, new, xf)
            d["anchor"] = p
            self.mark_dirty()
            self.refresh_panels()
            self.request_render()
            return
        if d["kind"] == "sculpt":
            self._on_motion(event)
            if self.brush.get() == "Grab":
                p = self._view_plane_point(event.x, event.y, d["grab_point"])
                if p is None:
                    return
                delta = _sub(p, d["grab_point"])
                self.doc.sculpt(d["node"], hg.BRUSH_GRAB, d["grab_point"], d["normal"], self._world_radius(d["grab_point"]),
                                1.0, symmetry=self.symmetry.get(), grab=delta, frame=self.frame)
                d["grab_point"] = p
                self.mark_dirty()
                self.request_render()
                return
            hit = self.doc.pick(event.x, event.y, w, h, self.frame, d["node"])
            if hit is None:
                return
            _, pos, normal = hit
            # Space dabs along the stroke by a fraction of the brush radius.
            spacing = self._world_radius(pos) * 0.2
            if math.sqrt(_dot(_sub(pos, d["last"]), _sub(pos, d["last"]))) < spacing:
                return
            self._dab(pos, normal)
            d["last"] = pos

    def _world_radius(self, point):
        return self.brush_radius.get() * world_per_pixel(self.doc.camera(), point, self._size()[1])

    def _dab(self, pos, normal):
        d = self._drag
        brush = hg.BRUSH_NAMES.index(self.brush.get())
        self.doc.sculpt(d["node"], brush, pos, normal, self._world_radius(pos), self.brush_strength.get(),
                        invert=d["invert"], symmetry=self.symmetry.get(), frame=self.frame)
        d["dabs"] += 1
        self.mark_dirty()
        self.request_render()

    def _box_select(self, d, event):
        self.canvas.delete("box")
        x0, x1 = sorted((d["x0"], event.x))
        y0, y1 = sorted((d["y0"], event.y))
        if x1 - x0 < 4 and y1 - y0 < 4:  # a click on empty space
            if not d["additive"]:
                self.select(0)
            return
        w, h = self._size()
        picked = self.selection() if d["additive"] else []
        for nid in self.doc.node_ids():
            if not self.doc.node_visible(nid):
                continue
            xf = self.doc.node_transform(nid, self.frame if self.doc.is_animated else None)
            p = self.doc.project(xf[:3], w, h, self.frame)
            if p and x0 <= p[0] <= x1 and y0 <= p[1] <= y1 and nid not in picked:
                picked.append(nid)
        self.set_selection(picked, self.selected if d["additive"] else 0)

    def _on_left_release(self, event):
        d, self._drag = self._drag, None
        if d and d["kind"] == "box":
            self._box_select(d, event)
            return
        if d and d["kind"] == "sculpt":
            self.set_status(tr("Sculpted with {brush} ({count} dabs)").format(brush=tr(self.brush.get()), count=d['dabs']))
            self.refresh_panels()
        elif d and d["kind"] == "move" and d["moved"]:
            n = len(self.selection())
            self.set_status(tr("Moved {count} objects").format(count=n) if n > 1
                            else tr("Moved {name}").format(name=self.doc.node_name(d["node"])))
