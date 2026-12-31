"""Tests for user settings, colour themes and internationalization."""
import json
import os
import sys
import tempfile
import unittest
from unittest import mock

ROOT = os.path.join(os.path.dirname(__file__), '..', '..')
sys.path.insert(0, os.path.join(ROOT, 'src', 'p'))
sys.path.insert(0, os.path.join(ROOT, 'scripts'))

# Other suites may have replaced tkinter with a MagicMock; undo that for these modules.
for _name in ('tkinter', 'tkinter.ttk', 'themes', 'settings', 'i18n', 'settings_dialog'):
    if isinstance(sys.modules.get(_name), mock.Base) or (
            _name in sys.modules and isinstance(getattr(sys.modules[_name], 'tk', None), mock.Base)):
        del sys.modules[_name]

import tkinter as tk
import i18n
import i18n_extract
import settings as settings_mod
import themes
import settings_dialog


def _display():
    try:
        r = tk.Tk()
        r.destroy()
        return True
    except tk.TclError:
        return False


HAVE_DISPLAY = _display()


class TestI18n(unittest.TestCase):
    def tearDown(self):
        i18n.set_language("en")

    def test_translation_and_fallback(self):
        self.assertEqual(i18n.set_language("es"), "es")
        self.assertEqual(i18n.tr("File"), "Archivo")
        self.assertEqual(i18n.tr("A string nobody translated"), "A string nobody translated")
        self.assertEqual(i18n.tr("Saved {name}").format(name="x.habab"), "Guardado x.habab")
        self.assertEqual(i18n.set_language("xx"), "en")
        self.assertEqual(i18n.tr("File"), "File")
        self.assertEqual(i18n.N_("File"), "File")  # marker only

    def test_all_languages_load(self):
        for code in i18n.LANGUAGES:
            self.assertEqual(i18n.set_language(code), code)
            if code != "en":
                self.assertNotEqual(i18n.tr("Settings..."), "Settings...", code)

    def test_catalogs_are_complete_and_placeholders_match(self):
        # Covers the Python editor and the C++ (Win32) editor, which share the catalogs.
        ids = i18n_extract.extract_all()
        self.assertGreater(len(ids), 300)
        self.assertIn("Run Model Demo", ids)  # a C++-only string
        for code in i18n.LANGUAGES:
            if code == "en":
                continue
            _, missing, _, bad = i18n_extract.check_catalog(code, ids)
            self.assertEqual(missing, [], f"{code}: untranslated strings")
            self.assertEqual(bad, [], f"{code}: placeholder mismatches")

    def test_system_language_detection(self):
        with mock.patch.dict(os.environ, {"LANGUAGE": "", "LC_ALL": "", "LC_MESSAGES": "", "LANG": "de_DE.UTF-8"}):
            self.assertEqual(i18n.detect_system_language(), "de")
        with mock.patch.dict(os.environ, {"LANGUAGE": "pt_BR:fr_FR", "LC_ALL": "", "LC_MESSAGES": "", "LANG": ""}):
            self.assertEqual(i18n.detect_system_language(), "fr")


class TestSettings(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = os.path.join(self.tmp.name, "sub", "settings.json")

    def tearDown(self):
        self.tmp.cleanup()

    def test_roundtrip_and_validation(self):
        s = settings_mod.Settings(self.path)
        s.theme, s.language = "dark", "ja"
        self.assertTrue(s.save())
        loaded = settings_mod.Settings(self.path)
        self.assertEqual((loaded.theme, loaded.language), ("dark", "ja"))
        s.theme, s.language = "neon", "klingon"  # invalid values fall back
        self.assertEqual((s.theme, s.language), (themes.DEFAULT_THEME, i18n.DEFAULT_LANGUAGE))

    def test_corrupt_file_uses_defaults(self):
        os.makedirs(os.path.dirname(self.path))
        with open(self.path, "w") as f:
            f.write("{not json")
        s = settings_mod.Settings(self.path)
        self.assertEqual(s.theme, themes.DEFAULT_THEME)

    def test_config_dir_override(self):
        with mock.patch.dict(os.environ, {"QUANTA_HABA_CONFIG_DIR": self.tmp.name}):
            self.assertEqual(settings_mod.Settings().path, os.path.join(self.tmp.name, "settings.json"))

    def test_unknown_keys_are_preserved(self):
        os.makedirs(os.path.dirname(self.path))
        with open(self.path, "w") as f:
            json.dump({"theme": "classic", "future_option": 3}, f)
        s = settings_mod.Settings(self.path)
        s.save()
        with open(self.path) as f:
            self.assertEqual(json.load(f)["future_option"], 3)


class TestThemes(unittest.TestCase):
    def test_palettes_define_every_role(self):
        keys = set(themes.THEMES[themes.DEFAULT_THEME])
        for name, pal in themes.THEMES.items():
            self.assertEqual(set(pal), keys, name)

    @unittest.skipUnless(HAVE_DISPLAY, "needs a display")
    def test_apply_theme_recolours_by_class_and_role(self):
        root = tk.Tk()
        try:
            entry = tk.Entry(root)
            frame = tk.Frame(root)
            label = tk.Label(frame, text="x")
            accent = themes.set_role(tk.Button(frame, text="Go"), "accent")
            swatch = themes.set_role(tk.Button(frame, bg="#123456"), "skip")
            paper = themes.set_role(tk.Text(root), "paper")
            later_key = themes.apply_theme(root, "dark")
            p = themes.THEMES["dark"]
            self.assertEqual(later_key, "dark")
            self.assertEqual(themes.current_theme(), "dark")
            self.assertEqual(entry.cget("background"), p["input_bg"])
            self.assertEqual(label.cget("foreground"), p["fg"])
            self.assertEqual(accent.cget("background"), p["accent_bg"])
            self.assertEqual(swatch.cget("background"), "#123456")
            self.assertEqual(paper.cget("background"), p["paper_bg"])
            late = tk.Entry(root)  # created after the theme: option database applies
            self.assertEqual(late.cget("background"), p["input_bg"])
            self.assertEqual(themes.apply_theme(root, "no-such-theme"), themes.DEFAULT_THEME)
        finally:
            themes.apply_theme(root, themes.DEFAULT_THEME)
            root.destroy()

    @unittest.skipUnless(HAVE_DISPLAY, "needs a display")
    def test_settings_dialog_reports_selection(self):
        root = tk.Tk()
        root.withdraw()
        got = []
        try:
            dlg = settings_dialog.SettingsDialog(root, "classic", "fr", lambda t, l: got.append((t, l)))
            self.assertEqual((dlg.selected_theme, dlg.selected_language), ("classic", "fr"))
            dlg.theme_var.set(dlg._theme_label("high_contrast"))
            dlg.lang_var.set("日本語")
            dlg.ok()
            self.assertEqual(got, [("high_contrast", "ja")])
        finally:
            root.destroy()


if __name__ == "__main__":
    unittest.main()
