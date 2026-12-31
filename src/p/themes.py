"""
themes.py - colour themes for the Haba editor.

A theme is a palette of named colour roles. ``apply_theme(root, key)`` recolours
every existing widget (walking the widget tree) and installs option-database
defaults plus ttk styles so widgets created later match as well.

Widgets pick colours by Tk class (Button, Entry, Listbox, ...). Widgets with a
special meaning declare a role with ``set_role(widget, "accent")``:

    accent     primary action buttons (Render, Play, Create)
    key        keyframe button
    heading    section titles
    secondary  informational text (selection details, descriptions)
    muted      hints
    status     status bars
    paper      page-like previews that stay black-on-white in every theme
    canvas     drawing surfaces owned by the theme (timeline)
    skip       left untouched (colour swatches, rendered viewports)
"""

import tkinter as tk
from tkinter import ttk

try:
    from .i18n import N_
except ImportError:
    from i18n import N_

DEFAULT_THEME = "greenhouse"

THEMES = {
    "greenhouse": {
        "name": N_("Greenhouse (Light)"),
        "bg": "#f0faf4", "fg": "#1f2d22", "heading": "#357438", "muted": "#6a7a6a", "secondary": "#732751",
        "input_bg": "#ffffff", "input_fg": "#1f2d22", "select_bg": "#4caf50", "select_fg": "#ffffff",
        "button_bg": "#e8f5e8", "button_fg": "#1f2d22", "button_active": "#d3ecd3",
        "accent_bg": "#4caf50", "accent_fg": "#ffffff", "toggle_on": "#8fd18f", "key_bg": "#f2b01e", "key_fg": "#1f2d22",
        "status_bg": "#e8f5e8", "status_fg": "#357438", "trough": "#d3ecd3", "border": "#cfe3d2",
        "canvas_bg": "#ffffff", "tick": "#9aa59a", "tick_label": "#357438", "playhead": "#c0392b",
        "marker": "#f2b01e", "marker_outline": "#8a6100",
        "menu_bg": "#f8fdf9", "menu_fg": "#1f2d22", "menu_active_bg": "#4caf50", "menu_active_fg": "#ffffff",
        "paper_bg": "#ffffff", "paper_fg": "#000000",
    },
    "classic": {
        "name": N_("Classic"),
        "bg": "#d9d9d9", "fg": "#000000", "heading": "#000000", "muted": "#555555", "secondary": "#3a3a3a",
        "input_bg": "#ffffff", "input_fg": "#000000", "select_bg": "#4a6984", "select_fg": "#ffffff",
        "button_bg": "#d9d9d9", "button_fg": "#000000", "button_active": "#ececec",
        "accent_bg": "#4a6984", "accent_fg": "#ffffff", "toggle_on": "#a8c0d8", "key_bg": "#e8b339", "key_fg": "#000000",
        "status_bg": "#d9d9d9", "status_fg": "#000000", "trough": "#c3c3c3", "border": "#a3a3a3",
        "canvas_bg": "#ffffff", "tick": "#8c8c8c", "tick_label": "#333333", "playhead": "#c0392b",
        "marker": "#e8b339", "marker_outline": "#7a5a00",
        "menu_bg": "#d9d9d9", "menu_fg": "#000000", "menu_active_bg": "#4a6984", "menu_active_fg": "#ffffff",
        "paper_bg": "#ffffff", "paper_fg": "#000000",
    },
    "dark": {
        "name": N_("Dark"),
        "bg": "#23282d", "fg": "#dde3dd", "heading": "#7fcf83", "muted": "#8b978b", "secondary": "#e59ac4",
        "input_bg": "#2b3137", "input_fg": "#e8ece8", "select_bg": "#3f8f43", "select_fg": "#ffffff",
        "button_bg": "#2f363c", "button_fg": "#dde3dd", "button_active": "#3a434a",
        "accent_bg": "#3f9b44", "accent_fg": "#ffffff", "toggle_on": "#3f8f43", "key_bg": "#d89b16", "key_fg": "#111111",
        "status_bg": "#181c1f", "status_fg": "#7fcf83", "trough": "#3a434a", "border": "#3a434a",
        "canvas_bg": "#1a1d21", "tick": "#5b665b", "tick_label": "#7fcf83", "playhead": "#ff5c4d",
        "marker": "#f2b01e", "marker_outline": "#8a6100",
        "menu_bg": "#23282d", "menu_fg": "#dde3dd", "menu_active_bg": "#3f8f43", "menu_active_fg": "#ffffff",
        "paper_bg": "#ffffff", "paper_fg": "#000000",
    },
    "high_contrast": {
        "name": N_("High Contrast"),
        "bg": "#000000", "fg": "#ffffff", "heading": "#ffff00", "muted": "#ffffff", "secondary": "#00ffff",
        "input_bg": "#000000", "input_fg": "#ffffff", "select_bg": "#ffff00", "select_fg": "#000000",
        "button_bg": "#000000", "button_fg": "#ffffff", "button_active": "#333333",
        "accent_bg": "#ffff00", "accent_fg": "#000000", "toggle_on": "#0033cc", "key_bg": "#00ffff", "key_fg": "#000000",
        "status_bg": "#000000", "status_fg": "#ffff00", "trough": "#333333", "border": "#ffffff",
        "canvas_bg": "#000000", "tick": "#ffffff", "tick_label": "#ffff00", "playhead": "#ff3030",
        "marker": "#ffff00", "marker_outline": "#ffffff",
        "menu_bg": "#000000", "menu_fg": "#ffffff", "menu_active_bg": "#ffff00", "menu_active_fg": "#000000",
        "paper_bg": "#ffffff", "paper_fg": "#000000",
    },
}

_current = DEFAULT_THEME


def current_theme():
    return _current


def palette(key=None):
    """The palette of `key` (default: the active theme)."""
    return THEMES.get(key or _current, THEMES[DEFAULT_THEME])


def color(role):
    """A single colour from the active palette."""
    return palette()[role]


def set_role(widget, role):
    """Declares the theme role of a widget; returns the widget for chaining."""
    widget._haba_role = role
    return widget


# ------------------------------------------------------------------ widget styling
def _configure(widget, **options):
    for name, value in options.items():
        try:
            widget.configure(**{name: value})
        except tk.TclError:
            pass  # option not supported by this widget class


def _button(widget, p, bg, fg, active_bg):
    _configure(widget, background=bg, foreground=fg, activebackground=active_bg, activeforeground=fg,
               highlightbackground=p["bg"], disabledforeground=p["muted"])


def style_widget(widget, p):
    """Applies palette `p` to one widget according to its role or class."""
    role = getattr(widget, "_haba_role", None)
    if role == "skip":
        return
    cls = widget.winfo_class()
    if cls.startswith("T") and cls not in ("Text", "Toplevel"):  # ttk widgets use styles
        return
    if role == "accent":
        _button(widget, p, p["accent_bg"], p["accent_fg"], p["accent_bg"])
        _configure(widget, selectcolor=p["accent_bg"])
        return
    if role == "key":
        _button(widget, p, p["key_bg"], p["key_fg"], p["key_bg"])
        return
    if role == "status":
        _configure(widget, background=p["status_bg"], foreground=p["status_fg"])
        return
    if role == "paper":
        _configure(widget, background=p["paper_bg"], foreground=p["paper_fg"], insertbackground=p["paper_fg"],
                   selectbackground=p["select_bg"], selectforeground=p["select_fg"], highlightbackground=p["bg"])
        return
    if role == "canvas":
        _configure(widget, background=p["canvas_bg"], highlightbackground=p["bg"])
        return
    text_role = {"heading": p["heading"], "secondary": p["secondary"], "muted": p["muted"]}.get(role)

    if cls in ("Frame", "Toplevel", "Tk", "Panedwindow"):
        _configure(widget, background=p["bg"])
    elif cls == "Labelframe":
        _configure(widget, background=p["bg"], foreground=text_role or p["heading"])
    elif cls == "Label":
        _configure(widget, background=p["bg"], foreground=text_role or p["fg"])
    elif cls in ("Button", "Menubutton"):
        _button(widget, p, p["button_bg"], p["button_fg"], p["button_active"])
    elif cls in ("Checkbutton", "Radiobutton"):
        try:
            toggle = not widget.getboolean(widget.cget("indicatoron"))
        except (tk.TclError, ValueError):
            toggle = False
        if toggle:  # push-button style toggles
            _button(widget, p, p["button_bg"], p["button_fg"], p["button_active"])
            _configure(widget, selectcolor=p["toggle_on"])  # contrasts with button_fg
        else:
            _configure(widget, background=p["bg"], foreground=text_role or p["fg"], activebackground=p["bg"],
                       activeforeground=p["fg"], selectcolor=p["input_bg"], highlightbackground=p["bg"])
    elif cls in ("Entry", "Spinbox", "Text", "Listbox"):
        _configure(widget, background=p["input_bg"], foreground=p["input_fg"], insertbackground=p["input_fg"],
                   selectbackground=p["select_bg"], selectforeground=p["select_fg"], highlightbackground=p["bg"],
                   disabledbackground=p["bg"], readonlybackground=p["input_bg"], buttonbackground=p["button_bg"],
                   highlightcolor=p["select_bg"])
    elif cls == "Scale":
        _configure(widget, background=p["bg"], foreground=p["fg"], troughcolor=p["trough"],
                   activebackground=p["button_active"], highlightbackground=p["bg"])
    elif cls == "Scrollbar":
        _configure(widget, background=p["button_bg"], troughcolor=p["trough"], activebackground=p["button_active"],
                   highlightbackground=p["bg"])
    elif cls == "Canvas":
        _configure(widget, background=p["bg"], highlightbackground=p["bg"])
    elif cls == "Menu":
        _configure(widget, background=p["menu_bg"], foreground=p["menu_fg"], activebackground=p["menu_active_bg"],
                   activeforeground=p["menu_active_fg"], selectcolor=p["menu_fg"], disabledforeground=p["muted"])


def style_tree(widget, key=None):
    """Recolours `widget` and all of its descendants (including menus and toplevels)."""
    p = palette(key)
    stack = [widget]
    while stack:
        w = stack.pop()
        try:
            style_widget(w, p)
            stack.extend(w.winfo_children())
        except tk.TclError:
            continue  # destroyed while walking


def _install_option_defaults(root, p):
    """Option database defaults so widgets created later (dialogs, demo window) match."""
    opts = {
        "*Background": p["bg"], "*Foreground": p["fg"],
        "*activeBackground": p["button_active"], "*activeForeground": p["fg"],
        "*highlightBackground": p["bg"], "*selectBackground": p["select_bg"], "*selectForeground": p["select_fg"],
        "*troughColor": p["trough"], "*insertBackground": p["input_fg"],
        "*Button.Background": p["button_bg"], "*Button.Foreground": p["button_fg"],
        "*Entry.Background": p["input_bg"], "*Entry.Foreground": p["input_fg"],
        "*Spinbox.Background": p["input_bg"], "*Spinbox.Foreground": p["input_fg"],
        "*Text.Background": p["input_bg"], "*Text.Foreground": p["input_fg"],
        "*Listbox.Background": p["input_bg"], "*Listbox.Foreground": p["input_fg"],
        "*Checkbutton.selectColor": p["input_bg"], "*Radiobutton.selectColor": p["input_bg"],
        "*Menu.Background": p["menu_bg"], "*Menu.Foreground": p["menu_fg"],
        "*Menu.activeBackground": p["menu_active_bg"], "*Menu.activeForeground": p["menu_active_fg"],
        "*Labelframe.Foreground": p["heading"],
    }
    for pattern, value in opts.items():
        root.option_add(pattern, value, "interactive")


def _install_ttk_style(root, p):
    style = ttk.Style(root)
    if "clam" in style.theme_names():
        style.theme_use("clam")  # the most colour-configurable built-in ttk theme
    style.configure(".", background=p["bg"], foreground=p["fg"], fieldbackground=p["input_bg"],
                    bordercolor=p["border"], lightcolor=p["bg"], darkcolor=p["border"], troughcolor=p["trough"],
                    selectbackground=p["select_bg"], selectforeground=p["select_fg"], insertcolor=p["input_fg"])
    style.configure("TNotebook", background=p["bg"], bordercolor=p["border"])
    style.configure("TNotebook.Tab", background=p["button_bg"], foreground=p["button_fg"], bordercolor=p["border"])
    style.map("TNotebook.Tab", background=[("selected", p["input_bg"])], foreground=[("selected", p["fg"])])
    style.configure("TCombobox", fieldbackground=p["input_bg"], foreground=p["input_fg"], background=p["button_bg"],
                    arrowcolor=p["fg"])
    style.map("TCombobox", fieldbackground=[("readonly", p["input_bg"])], foreground=[("readonly", p["input_fg"])],
              selectbackground=[("readonly", p["input_bg"])], selectforeground=[("readonly", p["input_fg"])])
    style.configure("Horizontal.TProgressbar", background=p["accent_bg"], troughcolor=p["trough"])
    # Combobox drop-down lists are classic Listboxes configured through the option database.
    root.option_add("*TCombobox*Listbox.background", p["input_bg"], "interactive")
    root.option_add("*TCombobox*Listbox.foreground", p["input_fg"], "interactive")
    root.option_add("*TCombobox*Listbox.selectBackground", p["select_bg"], "interactive")
    root.option_add("*TCombobox*Listbox.selectForeground", p["select_fg"], "interactive")


def apply_theme(root, key):
    """Activates theme `key` for the whole application rooted at `root`. Returns the active key."""
    global _current
    if key not in THEMES:
        key = DEFAULT_THEME
    _current = key
    p = THEMES[key]
    _install_option_defaults(root, p)
    _install_ttk_style(root, p)
    style_tree(root, key)
    return key
