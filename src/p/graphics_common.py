"""
graphics_common.py - shared pieces of the 2D/3D graphics editors:
document lifecycle (save/undo/dirty tracking), viewport image blitting,
and the background render dialogs (still image + animation sequence).
"""

import os
import threading
import tkinter as tk
from tkinter import ttk, filedialog, messagebox

try:
    from . import habagfx as hg
    from . import themes
    from .i18n import tr, N_
except ImportError:
    import habagfx as hg
    import themes
    from i18n import tr, N_


def habab_filetypes():
    return [(tr("Haba Graphics"), "*.habab"), (tr("All Files"), "*.*")]


def png_filetypes():
    return [(tr("PNG Image"), "*.png"), (tr("All Files"), "*.*")]

# Style guide palette (docs/style_guide.md)
FOREST_GREEN = "#357438"
LUSH_GREEN = "#4caf50"
MINT = "#e8f5e8"
PLUM = "#732751"
PANEL_BG = "#f0faf4"


def color_to_hex(rgb):
    r, g, b = [max(0, min(255, int(round(c * 255)))) for c in rgb[:3]]
    return "#%02x%02x%02x" % (r, g, b)


def hex_to_color(value, alpha=1.0):
    value = value.lstrip("#")
    if len(value) == 3:
        value = "".join(c * 2 for c in value)
    r, g, b = (int(value[i:i + 2], 16) / 255.0 for i in (0, 2, 4))
    return (r, g, b, alpha)


def parse_float(text, default=0.0):
    try:
        return float(str(text).strip())
    except (TypeError, ValueError):
        return default


class ScrollableFrame(tk.Frame):
    """A vertically scrollable container; put widgets into `.inner`."""

    def __init__(self, master, bg=PANEL_BG, width=270, **kw):
        super().__init__(master, bg=bg, **kw)
        self._canvas = tk.Canvas(self, bg=bg, highlightthickness=0, width=width)
        self._bar = tk.Scrollbar(self, orient=tk.VERTICAL, command=self._canvas.yview)
        self.inner = tk.Frame(self._canvas, bg=bg)
        self._window = self._canvas.create_window(0, 0, anchor=tk.NW, window=self.inner)
        self._canvas.configure(yscrollcommand=self._bar.set)
        self._canvas.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        self._bar.pack(side=tk.RIGHT, fill=tk.Y)
        self.inner.bind("<Configure>", lambda e: self._canvas.configure(scrollregion=self._canvas.bbox("all")))
        self._canvas.bind("<Configure>", lambda e: self._canvas.itemconfigure(self._window, width=e.width))
        for seq in ("<MouseWheel>", "<Button-4>", "<Button-5>"):
            self.inner.bind_all(seq, self._on_wheel, add="+")

    def _on_wheel(self, event):
        # Only scroll when the pointer is over this panel.
        try:
            widget = self.winfo_containing(event.x_root, event.y_root)
        except (tk.TclError, KeyError):
            return
        while widget is not None and widget is not self:
            widget = widget.master
        if widget is None:
            return
        if getattr(event, "num", None) == 4 or getattr(event, "delta", 0) > 0:
            self._canvas.yview_scroll(-2, "units")
        else:
            self._canvas.yview_scroll(2, "units")


class ViewportImage:
    """Blits RGBA frames from the engine onto a tk.Canvas as a PhotoImage."""

    def __init__(self, canvas):
        self.canvas = canvas
        self.photo = None
        self.item = None
        self._buffer = None
        self._size = (0, 0)

    def buffer_for(self, width, height):
        import ctypes
        if self._size != (width, height) or self._buffer is None:
            self._buffer = (ctypes.c_uint8 * (width * height * 4))()
            self._size = (width, height)
        return self._buffer

    def show(self, rgba, width, height):
        ppm = hg.rgba_to_ppm(rgba, width, height)
        photo = tk.PhotoImage(data=ppm, format="PPM")
        if self.item is None:
            self.item = self.canvas.create_image(0, 0, anchor=tk.NW, image=photo, tags=("viewport",))
            self.canvas.tag_lower(self.item)
        else:
            self.canvas.itemconfigure(self.item, image=photo)
        self.photo = photo  # keep a reference, Tk does not


class GraphicsEditorBase(tk.Frame):
    """Base class for Editor2D / Editor3D."""

    kind_label = "Graphics"

    def __init__(self, master, doc, host=None, path=None):
        super().__init__(master, bg=PANEL_BG)
        self.doc = doc
        self.host = host
        self.path = path
        self.dirty = False
        self.frame = 0.0
        self._render_pending = False
        self._after_ids = set()
        if doc.is_animated:
            self.frame = float(doc.timeline()["start"])

    # ---------------------------------------------------------- scheduling
    def later(self, ms, fn):
        """after()/after_idle() that is cancelled automatically when the editor is destroyed."""
        def run():
            self._after_ids.discard(ident[0])
            fn()
        ident = [self.after_idle(run) if ms is None else self.after(ms, run)]
        self._after_ids.add(ident[0])
        return ident[0]

    def destroy(self):
        for ident in list(self._after_ids):
            try:
                self.after_cancel(ident)
            except tk.TclError:
                pass
        self._after_ids.clear()
        if getattr(self, "timeline", None) is not None:
            self.timeline.stop()
        super().destroy()

    # ---------------------------------------------------------- logging/status
    def log(self, message):
        if self.host is not None and hasattr(self.host, "log_to_console"):
            self.host.log_to_console(message)

    def set_status(self, text):
        if hasattr(self, "status_var"):
            self.status_var.set(text)

    def update_title(self):
        if self.host is not None and hasattr(self.host, "update_window_title"):
            self.host.update_window_title()

    def display_name(self):
        name = os.path.basename(self.path) if self.path else tr("Untitled.habab")
        return ("*" if self.dirty else "") + name

    # ---------------------------------------------------------- document state
    def mark_dirty(self):
        if not self.dirty:
            self.dirty = True
            self.update_title()

    def push_undo(self):
        self.doc.push_undo()
        self.mark_dirty()

    def undo(self):
        if self.doc.undo():
            self.mark_dirty()
            self.on_document_replaced()
            self.set_status(tr("Undo"))
        else:
            self.set_status(tr("Nothing to undo"))

    def redo(self):
        if self.doc.redo():
            self.mark_dirty()
            self.on_document_replaced()
            self.set_status(tr("Redo"))
        else:
            self.set_status(tr("Nothing to redo"))

    def on_document_replaced(self):
        """Called after undo/redo: ids may have changed, rebuild UI state."""
        self.refresh_panels()
        self.request_render()

    def save(self):
        if not self.path:
            return self.save_as()
        try:
            self.doc.save(self.path)
        except hg.GfxError as exc:
            messagebox.showerror(tr("Save Failed"), str(exc), parent=self)
            return False
        self.dirty = False
        self.update_title()
        self.log(tr("Saved {name}").format(name=self.path))
        self.set_status(tr("Saved {name}").format(name=os.path.basename(self.path)))
        return True

    def save_as(self):
        path = filedialog.asksaveasfilename(parent=self, defaultextension=".habab", filetypes=habab_filetypes(),
                                            title=tr("Save {kind} Document").format(kind=tr(self.kind_label)))
        if not path:
            return False
        self.path = path
        return self.save()

    def confirm_close(self):
        """Returns True when it is OK to discard this editor."""
        if not self.dirty:
            return True
        answer = messagebox.askyesnocancel(tr("Unsaved Changes"),
                                           tr("Save changes to {name}?").format(name=self.display_name().lstrip('*')),
                                           parent=self)
        if answer is None:
            return False
        if answer:
            return self.save()
        return True

    # ---------------------------------------------------------- rendering
    def request_render(self):
        """Coalesces render requests into one per idle cycle."""
        if not self._render_pending:
            self._render_pending = True
            self.later(None, self._do_render)

    def _do_render(self):
        self._render_pending = False
        if self.winfo_exists():
            self.render_viewport()

    # ---------------------------------------------------------- subclass API
    def render_viewport(self):
        raise NotImplementedError

    def refresh_panels(self):
        pass

    def set_frame(self, frame):
        self.frame = float(frame)
        self.refresh_panels()
        self.request_render()

    def on_theme_changed(self):
        """Called after the colour theme changed (widgets are already recoloured)."""
        if getattr(self, "timeline", None) is not None:
            self.timeline.redraw()
        self.request_render()

    def render_image_dialog(self):
        RenderImageDialog(self, self.doc, self.frame)

    def render_animation_dialog(self):
        RenderAnimationDialog(self, self.doc)

    def import_obj(self):
        messagebox.showinfo(tr("Import OBJ"), tr("OBJ import is available in 3D documents."), parent=self)

    def export_obj(self):
        messagebox.showinfo(tr("Export OBJ"), tr("OBJ export is available in 3D documents."), parent=self)


class ImageViewer(tk.Toplevel):
    """Shows a rendered image with a Save PNG button."""

    def __init__(self, master, rgba, width, height, title=None):
        super().__init__(master)
        self.title(title or tr("Render"))
        self.rgba, self.w, self.h = rgba, width, height
        photo = tk.PhotoImage(data=hg.rgba_to_ppm(rgba, width, height), format="PPM")
        # Fit large renders on screen with integer subsampling.
        factor = 1
        max_w, max_h = self.winfo_screenwidth() - 120, self.winfo_screenheight() - 200
        while width / factor > max_w or height / factor > max_h:
            factor += 1
        self.photo = photo.subsample(factor) if factor > 1 else photo
        tk.Label(self, image=self.photo, bd=0).pack(padx=6, pady=6)
        bar = tk.Frame(self)
        bar.pack(fill=tk.X, padx=6, pady=(0, 6))
        note = f"{width}x{height}" + (" " + tr("(shown at 1/{factor})").format(factor=factor) if factor > 1 else "")
        tk.Label(bar, text=note).pack(side=tk.LEFT)
        tk.Button(bar, text=tr("Close"), command=self.destroy).pack(side=tk.RIGHT)
        tk.Button(bar, text=tr("Save PNG..."), command=self.save_png).pack(side=tk.RIGHT, padx=6)
        themes.style_tree(self)

    def save_png(self):
        path = filedialog.asksaveasfilename(parent=self, defaultextension=".png", filetypes=png_filetypes())
        if path:
            try:
                hg.write_png(path, self.rgba, self.w, self.h)
                messagebox.showinfo(tr("Saved"), tr("Image saved to") + f"\n{path}", parent=self)
            except hg.GfxError as exc:
                messagebox.showerror(tr("Save Failed"), str(exc), parent=self)


class _BackgroundJobDialog(tk.Toplevel):
    """Runs an engine call on a cloned document in a worker thread with progress + cancel."""

    def __init__(self, master, title):
        super().__init__(master)
        self.title(title)
        self.resizable(False, False)
        self.transient(master.winfo_toplevel())
        self.job_doc = None
        self.worker = None
        self.result = None
        self.error = None
        self.body = tk.Frame(self, padx=12, pady=10)
        self.body.pack(fill=tk.BOTH, expand=True)
        self.progress = ttk.Progressbar(self, length=320, mode="determinate")
        self.progress.pack(fill=tk.X, padx=12)
        self.status = tk.StringVar(value=tr("Ready"))
        tk.Label(self, textvariable=self.status, anchor=tk.W).pack(fill=tk.X, padx=12, pady=(2, 0))
        buttons = tk.Frame(self, pady=8)
        buttons.pack(fill=tk.X, padx=12)
        self.cancel_button = tk.Button(buttons, text=tr("Close"), width=10, command=self.cancel)
        self.cancel_button.pack(side=tk.RIGHT)
        self.start_button = themes.set_role(tk.Button(buttons, text=tr("Render"), width=10, command=self.start), "accent")
        self.start_button.pack(side=tk.RIGHT, padx=6)
        self.protocol("WM_DELETE_WINDOW", self.cancel)
        # Subclasses add their fields after this constructor: colour the finished dialog.
        self.after_idle(lambda: self.winfo_exists() and themes.style_tree(self))

    def run_job(self, doc, fn):
        self.job_doc = doc.clone()
        self.job_doc.reset_job()
        self.start_button.config(state=tk.DISABLED)
        self.cancel_button.config(text=tr("Cancel"))
        self.status.set(tr("Rendering..."))

        def work():
            try:
                self.result = fn(self.job_doc)
            except Exception as exc:  # reported on the UI thread
                self.error = exc

        self.worker = threading.Thread(target=work, daemon=True)
        self.worker.start()
        self.after(100, self._poll)

    def _poll(self):
        if not self.winfo_exists():
            return
        done, total = self.job_doc.job_progress()
        if total > 0:
            self.progress.config(maximum=total, value=done)
            self.status.set(tr("Rendering... {done}/{total}").format(done=done, total=total))
        if self.worker.is_alive():
            self.after(100, self._poll)
            return
        self.cancel_button.config(text=tr("Close"))
        self.start_button.config(state=tk.NORMAL)
        job, self.job_doc = self.job_doc, None
        if self.error is not None:
            self.status.set(tr("Failed"))
            messagebox.showerror(tr("Render Failed"), str(self.error), parent=self)
        else:
            self.finished(self.result)
        job.close()
        self.error = None

    def cancel(self):
        if self.worker is not None and self.worker.is_alive() and self.job_doc is not None:
            self.job_doc.cancel_job()
            self.status.set(tr("Cancelling..."))
            return
        self.destroy()

    def finished(self, result):
        raise NotImplementedError


class RenderImageDialog(_BackgroundJobDialog):
    """Final-quality still render (ray traced for 3D, full-resolution raster for 2D)."""

    def __init__(self, master, doc, frame):
        super().__init__(master, tr("Render Image"))
        self.doc, self.frame = doc, frame
        self.is_3d = doc.is_3d
        if self.is_3d:
            self.width = tk.IntVar(value=960)
            self.height = tk.IntVar(value=540)
            self.samples = tk.IntVar(value=16)
            self.bounces = tk.IntVar(value=3)
            self.ao = tk.IntVar(value=4)
            self.ground = tk.BooleanVar(value=True)
            rows = [(N_("Width"), self.width), (N_("Height"), self.height), (N_("Samples / pixel"), self.samples),
                    (N_("Reflection bounces"), self.bounces), (N_("AO samples"), self.ao)]
            for r, (label, var) in enumerate(rows):
                tk.Label(self.body, text=tr(label)).grid(row=r, column=0, sticky=tk.W, pady=1)
                tk.Spinbox(self.body, from_=0, to=8192, textvariable=var, width=8).grid(row=r, column=1, sticky=tk.W)
            tk.Checkbutton(self.body, text=tr("Ground plane with shadows"), variable=self.ground).grid(
                row=len(rows), column=0, columnspan=2, sticky=tk.W)
            themes.set_role(tk.Label(self.body, text=tr("Frame {frame} - multithreaded BVH ray tracer ({threads} threads)").format(
                frame=f"{frame:g}", threads=hg.thread_count())), "heading").grid(row=len(rows) + 1, column=0, columnspan=2, sticky=tk.W, pady=(6, 0))
        else:
            c = doc.canvas()
            self.scale = tk.DoubleVar(value=1.0)
            tk.Label(self.body, text=tr("Canvas {width}x{height}, frame {frame}").format(width=c['width'], height=c['height'], frame=f"{frame:g}")).grid(row=0, column=0, columnspan=2, sticky=tk.W)
            tk.Label(self.body, text=tr("Scale")).grid(row=1, column=0, sticky=tk.W)
            tk.Spinbox(self.body, from_=0.1, to=8, increment=0.5, textvariable=self.scale, width=6).grid(row=1, column=1, sticky=tk.W)

    def start(self):
        frame = self.frame
        try:
            if self.is_3d:
                w, h = max(16, self.width.get()), max(16, self.height.get())
                samples, bounces, ao, ground = max(1, self.samples.get()), max(0, self.bounces.get()), max(0, self.ao.get()), self.ground.get()
                self._size = (w, h)
                self.run_job(self.doc, lambda d: d.raytrace(w, h, frame, samples, bounces, ao, ground))
            else:
                c = self.doc.canvas()
                s = max(0.1, float(self.scale.get()))
                w, h = max(1, int(c["width"] * s)), max(1, int(c["height"] * s))
                self._size = (w, h)
                self.run_job(self.doc, lambda d: d.render2d(w, h, frame, zoom=s))
        except (tk.TclError, ValueError) as exc:
            messagebox.showerror(tr("Invalid Settings"), str(exc), parent=self)

    def finished(self, result):
        if result is None:
            self.status.set(tr("Cancelled"))
            return
        self.status.set(tr("Done"))
        w, h = self._size
        ImageViewer(self.master, result, w, h, title=tr("Render - frame {frame}").format(frame=f"{self.frame:g}"))


class RenderAnimationDialog(_BackgroundJobDialog):
    """Renders every frame of the timeline to a PNG sequence."""

    def __init__(self, master, doc):
        super().__init__(master, tr("Render Animation"))
        self.doc = doc
        tl = doc.timeline()
        self.directory = tk.StringVar(value=os.path.join(os.path.expanduser("~"), "haba_render"))
        self.prefix = tk.StringVar(value="frame")
        self.width = tk.IntVar(value=960)
        self.height = tk.IntVar(value=540)
        self.raytrace = tk.BooleanVar(value=False)
        self.samples = tk.IntVar(value=4)
        tk.Label(self.body, text=tr("Frames {start}-{end} at {fps} fps").format(start=tl['start'], end=tl['end'], fps=f"{tl['fps']:g}")).grid(row=0, column=0, columnspan=3, sticky=tk.W)
        tk.Label(self.body, text=tr("Output folder")).grid(row=1, column=0, sticky=tk.W)
        tk.Entry(self.body, textvariable=self.directory, width=34).grid(row=1, column=1, sticky=tk.W)
        tk.Button(self.body, text="...", command=self._browse).grid(row=1, column=2)
        tk.Label(self.body, text=tr("File prefix")).grid(row=2, column=0, sticky=tk.W)
        tk.Entry(self.body, textvariable=self.prefix, width=16).grid(row=2, column=1, sticky=tk.W)
        if doc.is_3d:
            tk.Label(self.body, text=tr("Width")).grid(row=3, column=0, sticky=tk.W)
            tk.Spinbox(self.body, from_=16, to=8192, textvariable=self.width, width=8).grid(row=3, column=1, sticky=tk.W)
            tk.Label(self.body, text=tr("Height")).grid(row=4, column=0, sticky=tk.W)
            tk.Spinbox(self.body, from_=16, to=8192, textvariable=self.height, width=8).grid(row=4, column=1, sticky=tk.W)
            tk.Checkbutton(self.body, text=tr("Ray traced (slower, shadows & reflections)"), variable=self.raytrace).grid(
                row=5, column=0, columnspan=3, sticky=tk.W)
            tk.Label(self.body, text=tr("Samples")).grid(row=6, column=0, sticky=tk.W)
            tk.Spinbox(self.body, from_=1, to=1024, textvariable=self.samples, width=8).grid(row=6, column=1, sticky=tk.W)

    def _browse(self):
        d = filedialog.askdirectory(parent=self, initialdir=self.directory.get())
        if d:
            self.directory.set(d)

    def start(self):
        directory = self.directory.get().strip()
        if not directory:
            return
        try:
            os.makedirs(directory, exist_ok=True)
        except OSError as exc:
            messagebox.showerror(tr("Render Animation"), str(exc), parent=self)
            return
        prefix = self.prefix.get().strip() or "frame"
        w, h, ray, spp = self.width.get(), self.height.get(), self.raytrace.get(), self.samples.get()
        self._dir = directory
        self.run_job(self.doc, lambda d: d.render_sequence(directory, prefix, w, h, ray, spp))

    def finished(self, result):
        if result is None:
            self.status.set(tr("Cancelled"))
            return
        self.status.set(tr("Wrote {count} frame(s) to {path}").format(count=result, path=self._dir))
        if hasattr(self.master, "log"):
            self.master.log(tr("Wrote {count} frame(s) to {path}").format(count=result, path=self._dir))
