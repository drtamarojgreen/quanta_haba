"""Tab / Shift+Tab move between the menus of the menu bar (src/p/menu.py), like the C++ editor.

Needs a display with Tk-drawn menus (X11); skipped elsewhere.
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "src", "p"))

import importlib

tk = None  # the real tkinter, imported in setUpClass


@unittest.skipUnless(os.environ.get("DISPLAY") and sys.platform.startswith("linux"), "needs Tk on an X11 display")
class TestMenuTabNavigation(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # Some older tests replace tkinter in sys.modules with a MagicMock and leave it there: import the
        # real module (and menu.py against it) for this test, then put everything back.
        global tk
        names = [n for n in sys.modules if n == "tkinter" or n.startswith("tkinter.") or n == "menu"]
        cls._saved = {n: sys.modules.pop(n) for n in names}
        try:
            tk = importlib.import_module("tkinter")
            cls.menu = importlib.import_module("menu")
        except ImportError as exc:  # pragma: no cover
            cls.tearDownClass()
            raise unittest.SkipTest(f"tkinter unavailable: {exc}")

    @classmethod
    def tearDownClass(cls):
        for n in [n for n in sys.modules if n == "tkinter" or n.startswith("tkinter.") or n == "menu"]:
            del sys.modules[n]
        sys.modules.update(cls._saved)

    def setUp(self):
        enable_menu_tab_navigation = self.menu.enable_menu_tab_navigation
        try:
            self.root = tk.Tk()
        except tk.TclError as exc:
            self.skipTest(f"no display: {exc}")
        self.root.geometry("300x120")
        bar = tk.Menu(self.root)
        self.root.config(menu=bar)
        for name in ("File", "Edit", "View"):
            m = tk.Menu(bar, tearoff=0)
            m.add_command(label=name + " item")
            bar.add_cascade(label=name, menu=m)
        enable_menu_tab_navigation(self.root)
        self.root.update()
        self.root.focus_force()
        self.root.update()

    def tearDown(self):
        try:
            self.root.tk.call("tk::MenuUnpost", "")
        except tk.TclError:
            pass
        self.root.destroy()

    def send(self, sequence):
        focus = self.root.tk.call("focus") or "."
        self.root.tk.call("event", "generate", focus, sequence)
        self.root.update()

    def active_title(self):
        clone = ".#!menu"  # Tk's clone of the menu bar on X11
        return self.root.tk.call(clone, "entrycget", self.root.tk.call(clone, "index", "active"), "-label")

    def test_tab_and_shift_tab_cycle_menus(self):
        self.send("<F10>")
        if str(self.root.tk.call("focus")) in ("", "."):
            self.skipTest("window manager did not give the window the keyboard focus")
        self.assertEqual(self.active_title(), "File")
        self.send("<Tab>")
        self.assertEqual(self.active_title(), "Edit")
        self.send("<Tab>")
        self.assertEqual(self.active_title(), "View")
        self.send("<<PrevWindow>>")  # Shift+Tab
        self.assertEqual(self.active_title(), "Edit")


if __name__ == "__main__":
    unittest.main()
