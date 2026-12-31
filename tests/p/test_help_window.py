"""Help ▸ Help Contents… in the Python editor (src/p/help_window.py) and the shared help topics.

The loader tests need no display; the window test needs Tk on an X11 display.
"""
import importlib
import json
import os
import sys
import tempfile
import unittest

SRC_P = os.path.join(os.path.dirname(__file__), "..", "..", "src", "p")
if os.path.abspath(SRC_P) not in map(os.path.abspath, sys.path):
    sys.path.append(SRC_P)  # appended: src/p also has test_*.py files that must not shadow tests/p

LANGUAGES = ("en", "es", "fr", "de", "ja")
_ISOLATED = ("tkinter", "help_window", "themes", "menu")


def _isolated(name):
    return any(name == n or name.startswith(n + ".") for n in _ISOLATED)


class _RealModules(unittest.TestCase):
    """Some older tests replace tkinter in sys.modules with a MagicMock and leave it there: import the
    real modules for these tests, then put everything back."""

    @classmethod
    def setUpClass(cls):
        cls._saved = {n: sys.modules.pop(n) for n in [n for n in sys.modules if _isolated(n)]}
        try:
            cls.hw = importlib.import_module("help_window")
            cls.i18n = importlib.import_module("i18n")
        except ImportError as exc:  # pragma: no cover
            cls.tearDownClass()
            raise unittest.SkipTest(f"tkinter unavailable: {exc}")

    @classmethod
    def tearDownClass(cls):
        for n in [n for n in sys.modules if _isolated(n)]:
            del sys.modules[n]
        sys.modules.update(cls._saved)


class TestHelpTopics(_RealModules):
    def test_every_language_has_the_same_topics(self):
        english = self.hw.load_topics("en")
        self.assertGreaterEqual(len(english), 8)
        ids = [t["id"] for t in english]
        self.assertIn(self.hw.SHORTCUTS_TOPIC, ids)
        self.assertIn(self.hw.GRAPHICS_TOPIC, ids)
        for code in LANGUAGES:
            with open(os.path.join(self.hw.HELP_DIR, f"{code}.json"), encoding="utf-8") as f:
                raw = json.load(f)["topics"]
            self.assertEqual(ids, [t["id"] for t in raw], code)  # translated, not filled in from English
            for t in raw:
                self.assertTrue(t["title"] and t["body"], f"{code}:{t['id']}")
            if code != "en":
                self.assertNotEqual(english[0]["title"], raw[0]["title"], code)

    def test_help_names_the_menu_items_like_the_menus(self):
        previous = self.i18n.current_language()
        try:
            for code in LANGUAGES:
                self.i18n.set_language(code)
                intro = self.hw.load_topics(code)[0]["body"]
                self.assertIn(self.i18n.tr("Help Contents...").replace("...", "…"), intro, code)
                self.assertIn(self.i18n.tr("Keyboard Shortcuts"), intro, code)
        finally:
            self.i18n.set_language(previous)

    def test_search_and_fallback(self):
        with tempfile.TemporaryDirectory() as d:
            with open(os.path.join(d, "en.json"), "w", encoding="utf-8") as f:
                json.dump({"topics": [{"id": "a", "title": "Drawing", "body": "## Tools\nPick the Pen tool."},
                                      {"id": "b", "title": "Sculpting", "body": "Drag with a brush."}]}, f)
            with open(os.path.join(d, "es.json"), "w", encoding="utf-8") as f:
                json.dump({"topics": [{"id": "b", "title": "Escultura", "body": "Arrastre."}]}, f)
            with open(os.path.join(d, "fr.json"), "w", encoding="utf-8") as f:
                f.write("not json")
            self.assertEqual(["Escultura", "Drawing"], [t["title"] for t in self.hw.load_topics("es", d)])
            self.assertEqual(["Drawing", "Sculpting"], [t["title"] for t in self.hw.load_topics("fr", d)])
            self.assertEqual(["Drawing", "Sculpting"], [t["title"] for t in self.hw.load_topics("de", d)])
            en = self.hw.load_topics("en", d)
            self.assertEqual([0, 1], self.hw.search_topics(en, "  "))
            self.assertEqual([0], self.hw.search_topics(en, "PEN tools"))
            self.assertEqual([], self.hw.search_topics(en, "pen brush"))
            self.assertEqual(-1, self.hw.find_topic(en, "zz"))

    def test_search_matches_the_cpp_editor(self):
        # Same query and result as tests/bdd/features/help.feature.
        en = self.hw.load_topics("en")
        found = [en[i]["title"] for i in self.hw.search_topics(en, "sculpt brush")]
        self.assertEqual(["3D modeling and sculpting", "Selecting objects and item menus", "Keyboard shortcuts"], found)


@unittest.skipUnless(os.environ.get("DISPLAY") and sys.platform.startswith("linux"), "needs Tk on an X11 display")
class TestHelpWindow(_RealModules):
    def setUp(self):
        import tkinter
        try:
            self.root = tkinter.Tk()
        except tkinter.TclError as exc:
            self.skipTest(f"no display: {exc}")
        self.root.withdraw()
        self.i18n.set_language("en")

    def tearDown(self):
        self.root.destroy()

    def test_opens_searches_and_is_reused(self):
        w = self.hw.show_help(self.root, self.hw.SHORTCUTS_TOPIC)
        self.root.update()
        self.assertEqual("shortcuts", w.current_topic())
        self.assertEqual(len(self.hw.load_topics()), w.listbox.size())
        text = w.text.get("1.0", "end")
        self.assertTrue(text.startswith("Keyboard shortcuts"))
        self.assertNotIn("## ", text)
        self.assertIn("F1", text)

        w.query.set("sculpt brush")
        self.assertEqual(3, w.listbox.size())
        self.assertEqual("shortcuts", w.current_topic())  # still listed, so kept
        w.query.set("no-such-words-anywhere")
        self.assertEqual(0, w.listbox.size())
        self.assertEqual("No matching topics", w.text.get("1.0", "end").strip())

        again = self.hw.show_help(self.root, self.hw.GRAPHICS_TOPIC)  # same window, search cleared
        self.assertIs(w, again)
        self.assertEqual("modeling", w.current_topic())
        self.assertEqual(len(self.hw.load_topics()), w.listbox.size())

        w.listbox.selection_clear(0, "end")
        w.listbox.selection_set(0)
        w._on_select()
        self.assertEqual("getting_started", w.current_topic())

        w.destroy()
        fresh = self.hw.show_help(self.root)
        self.assertIsNot(w, fresh)
        fresh.destroy()


if __name__ == "__main__":
    unittest.main()
