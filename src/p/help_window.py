"""
help_window.py - Help ▸ Help Contents… for the Python editor.

Topics live in ``help/<code>.json`` (shared with the C++ editors, see src/c/app/Help.h):
``{"topics": [{"id", "title", "body"}]}`` where body lines starting with ``## `` are
subheadings. Missing languages and topics fall back to English.
"""

import json
import os
import tkinter as tk

try:
    from . import i18n, themes
    from .i18n import tr
except ImportError:
    import i18n
    import themes
    from i18n import tr

HELP_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "help")
SHORTCUTS_TOPIC = "shortcuts"   # Help ▸ Keyboard Shortcuts
GRAPHICS_TOPIC = "modeling"     # Help ▸ Graphics Guide


def _load(code, directory):
    try:
        with open(os.path.join(directory, f"{code}.json"), encoding="utf-8") as f:
            data = json.load(f)
    except (OSError, ValueError):
        return []
    topics = []
    for t in data.get("topics", []) if isinstance(data, dict) else []:
        if isinstance(t, dict) and isinstance(t.get("id"), str) and t["id"]:
            topics.append({"id": t["id"], "title": str(t.get("title") or t["id"]), "body": str(t.get("body") or "")})
    return topics


def load_topics(language=None, directory=HELP_DIR):
    """Topics of a language in file order; English fills in anything the translation lacks."""
    language = language or i18n.current_language()
    english = _load("en", directory)
    if language == "en":
        return english
    translated = _load(language, directory)
    if not translated:
        return english
    ids = {t["id"] for t in translated}
    return translated + [t for t in english if t["id"] not in ids]


def search_topics(topics, query):
    """Indices of the topics whose title or body contains every word of the query (case-insensitive)."""
    words = query.lower().split()
    return [i for i, t in enumerate(topics)
            if all(w in (t["title"] + "\n" + t["body"]).lower() for w in words)]


def find_topic(topics, topic_id):
    for i, t in enumerate(topics):
        if t["id"] == topic_id:
            return i
    return -1


class HelpWindow(tk.Toplevel):
    """Topic list, search field and the selected topic's text (modeless)."""

    def __init__(self, master):
        super().__init__(master)
        self.title(tr("Help"))
        self.geometry("880x580")
        self.minsize(560, 360)
        self.topics = []
        self.visible = []
        self.current = -1

        left = tk.Frame(self)
        left.pack(side=tk.LEFT, fill=tk.Y, padx=(10, 0), pady=10)
        tk.Label(left, text=tr("Search"), anchor="w").pack(fill=tk.X)
        self.query = tk.StringVar()
        self.search = tk.Entry(left, textvariable=self.query, width=30)
        self.search.pack(fill=tk.X, pady=(2, 8))
        self.listbox = tk.Listbox(left, exportselection=False, activestyle="none", width=30)
        self.listbox.pack(fill=tk.BOTH, expand=True)

        right = tk.Frame(self)
        right.pack(side=tk.LEFT, fill=tk.BOTH, expand=True, padx=10, pady=10)
        body = tk.Frame(right)
        body.pack(fill=tk.BOTH, expand=True)
        self.text = tk.Text(body, wrap=tk.WORD, padx=10, pady=8, cursor="arrow")
        scroll = tk.Scrollbar(body, command=self.text.yview)
        self.text.configure(yscrollcommand=scroll.set)
        scroll.pack(side=tk.RIGHT, fill=tk.Y)
        self.text.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        tk.Button(right, text=tr("Close"), command=self.destroy).pack(side=tk.RIGHT, pady=(8, 0))

        self.query.trace_add("write", lambda *_: self.filter())
        self.listbox.bind("<<ListboxSelect>>", self._on_select)
        self.bind("<Escape>", lambda e: self.destroy())
        themes.style_tree(self)
        self.text.configure(font="TkDefaultFont")  # prose, not the monospace editor font
        self._configure_tags()

    def _configure_tags(self):
        try:
            base = self.text.cget("font")
            family = self.tk.call("font", "actual", base, "-family")
            size = abs(int(self.tk.call("font", "actual", base, "-size"))) or 10
        except (tk.TclError, ValueError):
            family, size = "TkDefaultFont", 10
        try:
            heading = themes.color("heading")
        except Exception:  # unknown role in a custom theme
            heading = None
        self.text.tag_configure("title", font=(family, size + 5, "bold"), spacing3=6)
        self.text.tag_configure("heading", font=(family, size + 2, "bold"), spacing1=10, spacing3=2)
        self.text.tag_configure("bullet", lmargin1=0, lmargin2=18)
        if heading:
            self.text.tag_configure("title", foreground=heading)
            self.text.tag_configure("heading", foreground=heading)

    def open(self, topic_id=""):
        """Reloads the topics (the language may have changed) and shows `topic_id` ("" keeps the current one)."""
        keep = topic_id or (self.topics[self.current]["id"] if 0 <= self.current < len(self.topics) else "")
        self.topics = load_topics()
        if topic_id and self.query.get():
            self.query.set("")  # triggers filter()
        self.current = find_topic(self.topics, keep)
        self.filter()
        if self.current < 0 and self.visible:
            self.select(self.visible[0])
        self.deiconify()
        self.lift()
        self.search.focus_set()

    def current_topic(self):
        return self.topics[self.current]["id"] if 0 <= self.current < len(self.topics) else ""

    def filter(self):
        self.visible = search_topics(self.topics, self.query.get())
        self.listbox.delete(0, tk.END)
        for i in self.visible:
            self.listbox.insert(tk.END, self.topics[i]["title"])
        if not self.visible:
            self.current = -1
            self.render()
        else:
            self.select(self.current if self.current in self.visible else self.visible[0])

    def select(self, topic):
        self.current = topic
        if topic in self.visible:
            row = self.visible.index(topic)
            self.listbox.selection_clear(0, tk.END)
            self.listbox.selection_set(row)
            self.listbox.see(row)
        self.render()

    def _on_select(self, _event=None):
        rows = self.listbox.curselection()
        if rows and rows[0] < len(self.visible) and self.visible[rows[0]] != self.current:
            self.current = self.visible[rows[0]]
            self.render()

    def render(self):
        t = self.text
        t.configure(state=tk.NORMAL)
        t.delete("1.0", tk.END)
        if not 0 <= self.current < len(self.topics):
            t.insert(tk.END, tr("No matching topics"))
        else:
            topic = self.topics[self.current]
            t.insert(tk.END, topic["title"] + "\n", "title")
            for line in topic["body"].split("\n"):
                if line.startswith("## "):
                    t.insert(tk.END, line[3:] + "\n", "heading")
                elif line:
                    t.insert(tk.END, line + "\n", "bullet" if line.startswith("• ") else ())
        t.configure(state=tk.DISABLED)
        t.yview_moveto(0)


_window = None


def show_help(master, topic_id=""):
    """Opens (or reuses) the help window at `topic_id`."""
    global _window
    try:
        alive = _window is not None and bool(_window.winfo_exists())
    except tk.TclError:
        alive = False
    if not alive:
        _window = HelpWindow(master)
    _window.open(topic_id)
    return _window
