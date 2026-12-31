"""
settings_dialog.py - File > Settings...: colour theme and language.
"""

import tkinter as tk
from tkinter import ttk

try:
    from . import i18n, themes
    from .i18n import tr
except ImportError:
    import i18n
    import themes
    from i18n import tr


class SettingsDialog(tk.Toplevel):
    """Edits theme and language; calls on_apply(theme_key, language_code) for Apply / OK."""

    def __init__(self, master, theme, language, on_apply):
        super().__init__(master)
        self.title(tr("Settings"))
        self.resizable(False, False)
        self.on_apply = on_apply
        try:
            self.transient(master.winfo_toplevel())
        except tk.TclError:
            pass
        self._theme_keys = list(themes.THEMES)
        self._lang_codes = list(i18n.LANGUAGES)
        self.theme_var = tk.StringVar(self, value=self._theme_label(theme))
        self.lang_var = tk.StringVar(self, value=i18n.LANGUAGES.get(language, "English"))

        body = tk.Frame(self, padx=14, pady=10)
        body.pack(fill=tk.BOTH, expand=True)

        appearance = tk.LabelFrame(body, text=tr("Appearance"), padx=8, pady=6)
        appearance.pack(fill=tk.X)
        tk.Label(appearance, text=tr("Colour theme")).grid(row=0, column=0, sticky=tk.W, padx=(0, 8))
        self.theme_box = ttk.Combobox(appearance, textvariable=self.theme_var, state="readonly", width=24,
                                      values=[self._theme_label(k) for k in self._theme_keys])
        self.theme_box.grid(row=0, column=1, sticky=tk.W)
        self.theme_box.bind("<<ComboboxSelected>>", lambda e: self._draw_preview())
        self.preview = themes.set_role(tk.Canvas(appearance, width=300, height=64, highlightthickness=1), "skip")
        self.preview.grid(row=1, column=0, columnspan=2, pady=(8, 0))

        language = tk.LabelFrame(body, text=tr("Language"), padx=8, pady=6)
        language.pack(fill=tk.X, pady=(10, 0))
        tk.Label(language, text=tr("Interface language")).grid(row=0, column=0, sticky=tk.W, padx=(0, 8))
        self.lang_box = ttk.Combobox(language, textvariable=self.lang_var, state="readonly", width=24,
                                     values=[i18n.LANGUAGES[c] for c in self._lang_codes])
        self.lang_box.grid(row=0, column=1, sticky=tk.W)
        themes.set_role(tk.Label(language, text=tr("Changes apply immediately; open documents are kept."),
                                 justify=tk.LEFT, wraplength=330), "muted").grid(row=1, column=0, columnspan=2, sticky=tk.W, pady=(6, 0))

        bar = tk.Frame(self, padx=14, pady=10)
        bar.pack(fill=tk.X)
        tk.Button(bar, text=tr("Cancel"), width=10, command=self.destroy).pack(side=tk.RIGHT)
        tk.Button(bar, text=tr("Apply"), width=10, command=self.apply).pack(side=tk.RIGHT, padx=6)
        themes.set_role(tk.Button(bar, text=tr("OK"), width=10, command=self.ok), "accent").pack(side=tk.RIGHT)
        self.bind("<Escape>", lambda e: self.destroy())
        self.bind("<Return>", lambda e: self.ok())
        themes.style_tree(self)
        self._draw_preview()

    def _theme_label(self, key):
        return tr(themes.THEMES[key]["name"])

    @property
    def selected_theme(self):
        labels = [self._theme_label(k) for k in self._theme_keys]
        label = self.theme_var.get()
        return self._theme_keys[labels.index(label)] if label in labels else themes.DEFAULT_THEME

    @property
    def selected_language(self):
        names = [i18n.LANGUAGES[c] for c in self._lang_codes]
        name = self.lang_var.get()
        return self._lang_codes[names.index(name)] if name in names else i18n.DEFAULT_LANGUAGE

    def _draw_preview(self):
        """Mini mock-up of the editor in the selected theme."""
        p = themes.palette(self.selected_theme)
        c = self.preview
        c.delete("all")
        c.configure(background=p["bg"])
        c.create_rectangle(0, 0, 300, 14, fill=p["menu_bg"], outline="")
        c.create_text(6, 7, text=tr("File") + "   " + tr("Edit") + "   " + tr("View"), anchor=tk.W,
                      fill=p["menu_fg"], font=("TkDefaultFont", 7))
        c.create_rectangle(8, 20, 170, 56, fill=p["input_bg"], outline=p["border"])
        c.create_text(14, 28, text="<content_layer>", anchor=tk.W, fill=p["input_fg"], font=("TkFixedFont", 7))
        c.create_rectangle(14, 36, 80, 44, fill=p["select_bg"], outline="")
        c.create_text(180, 26, text=tr("Outliner"), anchor=tk.W, fill=p["heading"], font=("TkDefaultFont", 7, "bold"))
        c.create_rectangle(180, 34, 236, 48, fill=p["button_bg"], outline=p["border"])
        c.create_rectangle(242, 34, 292, 48, fill=p["accent_bg"], outline="")
        c.create_text(267, 41, text=tr("Render…"), fill=p["accent_fg"], font=("TkDefaultFont", 6))
        c.create_rectangle(0, 58, 300, 64, fill=p["status_bg"], outline="")

    def apply(self):
        self.on_apply(self.selected_theme, self.selected_language)

    def ok(self):
        self.apply()
        if self.winfo_exists():
            self.destroy()
