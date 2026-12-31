"""
new_file_dialog.py - File > New prompt for the Haba editor.

Lets the user choose the kind of document to create:
presentation (.haba), 2D, 3D, 2D animation or 3D animation (.habab).
"""

import tkinter as tk

try:
    from . import themes
    from .i18n import tr, N_
except ImportError:
    import themes
    from i18n import tr, N_

# (key, title, description)
# Titles/descriptions are English source text, translated when the dialog is shown.
DOCUMENT_KINDS = [
    ("presentation", N_("Presentation"), N_("Structured .haba document: content, presentation, script and to-do layers.")),
    ("2d", N_("2D Graphics"), N_("Vector drawing with layers, shapes, fills and strokes (.habab).")),
    ("3d", N_("3D Model"), N_("Modeling, sculpting and rendering of 3D scenes (.habab).")),
    ("anim2d", N_("2D Animation"), N_("Keyframed 2D vector animation with onion skinning (.habab).")),
    ("anim3d", N_("3D Animation"), N_("Keyframed 3D scene animation, ray-traced frame export (.habab).")),
]

KIND_KEYS = [k for k, _, _ in DOCUMENT_KINDS]


class NewFileDialog(tk.Toplevel):
    """Modal dialog; after wait_window(), `result` is a kind key or None."""

    def __init__(self, master, initial="presentation"):
        super().__init__(master)
        self.title(tr("New Document"))
        self.resizable(False, False)
        self.result = None
        self.choice = tk.StringVar(value=initial if initial in KIND_KEYS else "presentation")
        try:
            self.transient(master.winfo_toplevel())
        except tk.TclError:
            pass

        themes.set_role(tk.Label(self, text=tr("What would you like to create?"), font=("TkDefaultFont", 11, "bold")),
                        "heading").pack(anchor=tk.W, padx=14, pady=(12, 6))
        box = tk.Frame(self, padx=14)
        box.pack(fill=tk.BOTH)
        self.buttons = {}
        for key, title, desc in DOCUMENT_KINDS:
            row = tk.Frame(box, pady=2)
            row.pack(fill=tk.X)
            rb = tk.Radiobutton(row, text=tr(title), value=key, variable=self.choice, font=("TkDefaultFont", 10, "bold"),
                                anchor=tk.W)
            rb.pack(anchor=tk.W)
            rb.bind("<Double-Button-1>", lambda e: self.ok())
            themes.set_role(tk.Label(row, text=tr(desc), anchor=tk.W, justify=tk.LEFT), "secondary").pack(anchor=tk.W, padx=24)
            self.buttons[key] = rb

        bar = tk.Frame(self, pady=10, padx=14)
        bar.pack(fill=tk.X)
        tk.Button(bar, text=tr("Cancel"), width=10, command=self.cancel).pack(side=tk.RIGHT)
        themes.set_role(tk.Button(bar, text=tr("Create"), width=10, command=self.ok, default=tk.ACTIVE),
                        "accent").pack(side=tk.RIGHT, padx=6)

        self.bind("<Return>", lambda e: self.ok())
        self.bind("<Escape>", lambda e: self.cancel())
        for i, key in enumerate(KIND_KEYS, start=1):
            self.bind(str(i), lambda e, k=key: self.choice.set(k))
        self.protocol("WM_DELETE_WINDOW", self.cancel)
        themes.style_tree(self)

    def ok(self):
        self.result = self.choice.get()
        self.destroy()

    def cancel(self):
        self.result = None
        self.destroy()


def ask_new_document_kind(master, initial="presentation"):
    """Shows the dialog modally and returns the chosen kind key (or None)."""
    dialog = NewFileDialog(master, initial)
    dialog.wait_visibility()
    dialog.grab_set()
    dialog.focus_set()
    master.wait_window(dialog)
    return dialog.result
