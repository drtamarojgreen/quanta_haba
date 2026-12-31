"""Loading files into the Python editor (HabaEditor) on a real, hidden Tk root.

HabaEditor creates Tk variables, which need a real root window: the test needs a display and is
skipped without one. It runs in a scratch directory with its own settings, so the user's
~/.quanta_haba is never read or changed.
"""
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', '..', 'src', 'p'))

import tkinter as tk

try:
    from editor import HabaEditor
    import settings as settings_mod
    _IMPORT_ERROR = None
except Exception as exc:  # pragma: no cover - reported by the skip below
    _IMPORT_ERROR = exc


def _display_available():
    if _IMPORT_ERROR is not None or not os.environ.get("DISPLAY") and sys.platform.startswith("linux"):
        return False
    try:
        root = tk.Tk()
        root.destroy()
        return True
    except tk.TclError:
        return False


@unittest.skipUnless(_display_available(), f"needs a display and the editor's dependencies ({_IMPORT_ERROR})")
class TestGuiEditor(unittest.TestCase):
    def setUp(self):
        self._cwd = os.getcwd()
        self._tmp = tempfile.TemporaryDirectory()
        os.chdir(self._tmp.name)  # ConfigManager creates ./haba
        self.root = tk.Tk()
        self.root.withdraw()
        prefs = settings_mod.Settings(os.path.join(self._tmp.name, "settings.json"))
        prefs.theme, prefs.language = "greenhouse", "en"
        self.app = HabaEditor(master=self.root, settings=prefs)

    def tearDown(self):
        self.root.destroy()
        os.chdir(self._cwd)
        self._tmp.cleanup()

    def test_parser_integration(self):
        data = self.app.parser.parse("<content_layer>Load Test</content_layer>")
        self.assertEqual(data.content, "Load Test")

    def test_load_file_logic(self):
        path = os.path.join(self._tmp.name, "doc.haba")
        with open(path, "w", encoding="utf-8") as f:
            f.write("<content_layer>Load Test</content_layer>\n<script_layer>console.log('hi');</script_layer>\n")
        self.app.open_file(path)
        self.root.update()
        self.assertEqual(os.path.abspath(path), os.path.abspath(self.app.current_filepath))
        self.assertIn("Load Test", self.app.raw_text.get("1.0", tk.END))
        self.assertIn("console.log('hi');", self.app.script_text.get("1.0", tk.END))
        self.assertIn("doc.haba", self.root.title())


if __name__ == '__main__':
    unittest.main()
