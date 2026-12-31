"""UI tests for the graphics workspaces, the File > New prompt and menu wiring.

Require a display (Tk) and the built graphics engine; skipped otherwise.
"""
import importlib.util
import os
import sys
import unittest
from unittest import mock

SRC = os.path.join(os.path.dirname(__file__), '..', '..', 'src', 'p')
sys.path.insert(0, SRC)

# Other test modules in this suite (e.g. test_local_model) replace tkinter and
# several editor modules with MagicMocks in sys.modules for the whole process.
# Undo any such mocks before importing, then keep direct references to the real
# modules so test ordering cannot affect these tests.
_GUARDED = ('tkinter', 'tkinter.ttk', 'tkinter.filedialog', 'tkinter.font', 'tkinter.messagebox',
            'menu', 'haba_parser', 'components', 'html_exporter', 'oauth_client', 'config_manager',
            'editor', 'new_file_dialog', 'graphics_common', 'timeline_widget', 'graphics_editor_2d',
            'graphics_editor_3d', 'habagfx', 'themes', 'i18n', 'settings', 'settings_dialog')
def _is_polluted(module):
    """True for a mocked module, or a real module that was imported against a mocked tkinter."""
    if isinstance(module, mock.Base):
        return True
    return any(isinstance(getattr(module, attr, None), mock.Base) for attr in ('tk', 'tkinter', 'messagebox', 'ttk'))


for _name in _GUARDED:
    if _name in sys.modules and _is_polluted(sys.modules[_name]):
        del sys.modules[_name]

import tkinter as tk
import habagfx as hg
import new_file_dialog
import graphics_editor_2d
import graphics_editor_3d


def _tk_root():
    try:
        root = tk.Tk()
        root.withdraw()
        return root
    except tk.TclError:
        return None


_probe = _tk_root()
HAVE_DISPLAY = _probe is not None
if _probe is not None:
    _probe.destroy()
READY = HAVE_DISPLAY and hg.is_available()
REASON = "needs a display and the built graphics engine"


@unittest.skipUnless(HAVE_DISPLAY, "needs a display")
class TestNewFileDialog(unittest.TestCase):
    def setUp(self):
        self.root = tk.Tk()
        self.root.withdraw()

    def tearDown(self):
        self.root.destroy()

    def test_offers_all_document_kinds(self):
        NewFileDialog, KIND_KEYS = new_file_dialog.NewFileDialog, new_file_dialog.KIND_KEYS
        self.assertEqual(KIND_KEYS, ["presentation", "2d", "3d", "anim2d", "anim3d"])
        dlg = NewFileDialog(self.root)
        self.assertEqual(set(dlg.buttons), set(KIND_KEYS))
        self.assertEqual(dlg.choice.get(), "presentation")
        dlg.choice.set("anim3d")
        dlg.ok()
        self.assertEqual(dlg.result, "anim3d")

    def test_cancel_returns_none(self):
        NewFileDialog = new_file_dialog.NewFileDialog
        dlg = NewFileDialog(self.root, initial="3d")
        self.assertEqual(dlg.choice.get(), "3d")
        dlg.cancel()
        self.assertIsNone(dlg.result)


@unittest.skipUnless(READY, REASON)
class TestEditor3D(unittest.TestCase):
    def setUp(self):
        Editor3D = graphics_editor_3d.Editor3D
        self.root = tk.Tk()
        self.root.geometry("900x600")
        self.doc = hg.Document.new(hg.DOC_ANIM3D)
        self.ed = Editor3D(self.root, self.doc)
        self.ed.pack(fill=tk.BOTH, expand=True)
        self.root.update()

    def tearDown(self):
        self.root.destroy()
        self.doc.close()

    def test_add_transform_undo(self):
        self.ed.add_primitive(hg.PRIM_TORUS)
        nid = self.ed.selected
        self.assertTrue(nid)
        self.assertTrue(self.ed.dirty)
        self.ed._xf_vars[0].set("3")
        self.ed.apply_transform()
        self.assertAlmostEqual(self.doc.node_transform(nid)[0], 3.0)
        self.ed.undo()
        self.assertAlmostEqual(self.doc.node_transform(nid)[0], 0.0)
        self.ed.render_viewport()
        self.assertIsNotNone(self.ed.viewport.photo)

    def test_auto_key_on_animated_channels(self):
        self.ed.add_primitive(hg.PRIM_CUBE)
        nid = self.ed.selected
        self.ed.set_frame(0)
        self.ed.key_selected(0, hg.INTERP_LINEAR)
        self.ed.set_frame(10)
        self.ed._xf_vars[0].set("5")
        self.ed.apply_transform()
        self.assertEqual(self.doc.key_frames(hg.TARGET_NODE, nid), [0.0, 10.0])
        self.assertAlmostEqual(self.doc.node_transform(nid, 5)[0], 2.5, places=4)
        self.assertAlmostEqual(self.doc.node_transform(nid)[0], 0.0)  # rest pose unchanged

    def test_sculpt_stroke_via_mouse_events(self):
        self.ed.add_primitive(hg.PRIM_ICOSPHERE)
        self.doc.frame_camera()
        self.ed.mode.set("Sculpt")
        c = self.ed.canvas
        w, h = c.winfo_width(), c.winfo_height()
        before = self.doc.push_undo()
        c.event_generate("<ButtonPress-1>", x=w // 2, y=h // 2)
        for i in range(10):
            c.event_generate("<B1-Motion>", x=w // 2 + i * 5, y=h // 2)
        c.event_generate("<ButtonRelease-1>", x=w // 2 + 50, y=h // 2)
        self.assertGreater(self.doc.push_undo(), before)  # the stroke pushed an undo step
        self.assertIn("Sculpted", self.ed.status_var.get())


@unittest.skipUnless(READY, REASON)
class TestEditor3DSelectionAndMenus(unittest.TestCase):
    """Multi-selection, box selection, right-click item menus and the grid location readout."""

    def setUp(self):
        self.root = tk.Tk()
        self.root.geometry("900x600")
        self.doc = hg.Document.new(hg.DOC_3D)
        self.sphere = self.doc.add_primitive(hg.PRIM_ICOSPHERE, 3, "Sphere")
        self.cube = self.doc.add_primitive(hg.PRIM_CUBE, 4, "Cube")
        self.doc.set_node_transform(self.cube, [2.5, 0, 0, 0, 0, 0, 1, 1, 1])
        self.doc.frame_camera()
        self.ed = graphics_editor_3d.Editor3D(self.root, self.doc)
        self.ed.pack(fill=tk.BOTH, expand=True)
        self.root.update()
        self.c = self.ed.canvas
        self.w, self.h = self.c.winfo_width(), self.c.winfo_height()

    def tearDown(self):
        self.root.destroy()
        self.doc.close()

    def screen(self, nid):
        x, y = self.doc.project(self.doc.node_transform(nid)[:3], self.w, self.h)
        return int(x), int(y)

    def click(self, xy, button=1, state=0):
        self.c.event_generate(f"<ButtonPress-{button}>", x=xy[0], y=xy[1], state=state)
        self.c.event_generate(f"<ButtonRelease-{button}>", x=xy[0], y=xy[1], state=state)

    def test_ctrl_click_group_move_and_delete(self):
        self.click(self.screen(self.sphere))
        self.assertEqual(self.ed.selection(), [self.sphere])
        self.click(self.screen(self.cube), state=0x0004)  # Ctrl+click adds
        self.assertEqual(sorted(self.ed.selection()), sorted([self.sphere, self.cube]))
        self.assertEqual(self.ed.selected, self.cube)
        self.assertIn("2", self.ed.stats_label.cget("text"))
        self.assertEqual(len(self.ed.outliner.curselection()), 2)
        a0, b0 = self.doc.node_transform(self.sphere)[0], self.doc.node_transform(self.cube)[0]
        x, y = self.screen(self.sphere)
        self.c.event_generate("<ButtonPress-1>", x=x, y=y)
        self.c.event_generate("<B1-Motion>", x=x + 30, y=y)
        self.c.event_generate("<ButtonRelease-1>", x=x + 30, y=y)
        da = self.doc.node_transform(self.sphere)[0] - a0
        db = self.doc.node_transform(self.cube)[0] - b0
        self.assertGreater(abs(da), 0.05)
        self.assertAlmostEqual(da, db, places=4)
        self.ed.delete_selected()
        self.assertEqual(self.doc.node_ids(), [])
        self.ed.undo()
        self.assertEqual(len(self.doc.node_ids()), 2)

    def test_box_select_and_select_all(self):
        self.c.event_generate("<ButtonPress-1>", x=2, y=2)
        self.c.event_generate("<B1-Motion>", x=self.w // 2, y=self.h // 2)
        self.assertTrue(self.c.find_withtag("box"))
        self.c.event_generate("<B1-Motion>", x=self.w - 2, y=self.h - 2)
        self.c.event_generate("<ButtonRelease-1>", x=self.w - 2, y=self.h - 2)
        self.assertEqual(len(self.ed.selection()), 2)
        self.assertFalse(self.c.find_withtag("box"))
        self.click((2, 2))  # a plain click on empty space clears it
        self.assertEqual(self.ed.selection(), [])
        self.ed.select_all()
        self.assertEqual(len(self.ed.selection()), 2)

    def test_right_click_menu_and_right_drag_orbit(self):
        with mock.patch.object(self.ed, "_show_context_menu") as menu:
            self.click(self.screen(self.cube), button=3)
            menu.assert_called_once()
            self.assertEqual(self.ed.selection(), [self.cube])
            cam = self.doc.camera()
            self.c.event_generate("<ButtonPress-3>", x=100, y=100)
            self.c.event_generate("<B3-Motion>", x=140, y=110)
            self.c.event_generate("<ButtonRelease-3>", x=140, y=110)
            menu.assert_called_once()  # a drag orbits instead of opening the menu
            self.assertNotEqual(cam, self.doc.camera())

    def test_grid_location_readout(self):
        self.c.event_generate("<Motion>", x=self.w // 2, y=self.h - 10)
        items = self.c.find_withtag("loc")
        texts = [self.c.itemcget(i, "text") for i in items if self.c.type(i) == "text"]
        self.assertEqual(len(texts), 1)
        self.assertTrue(texts[0].startswith("X "))
        x0 = self.c.bbox(items[0])[0]
        self.assertGreater(x0, self.w // 2)  # top-right corner


@unittest.skipUnless(READY, REASON)
class TestEditor2D(unittest.TestCase):
    def setUp(self):
        Editor2D = graphics_editor_2d.Editor2D
        self.root = tk.Tk()
        self.root.geometry("900x600")
        self.doc = hg.Document.new(hg.DOC_ANIM2D)
        self.ed = Editor2D(self.root, self.doc)
        self.ed.pack(fill=tk.BOTH, expand=True)
        self.root.update()
        self.ed.fit_view()

    def tearDown(self):
        self.root.destroy()
        self.doc.close()

    def _drag(self, tool, a, b):
        self.ed.tool.set(tool)
        c = self.ed.canvas
        c.event_generate("<ButtonPress-1>", x=a[0], y=a[1])
        c.event_generate("<B1-Motion>", x=(a[0] + b[0]) // 2, y=(a[1] + b[1]) // 2)
        c.event_generate("<B1-Motion>", x=b[0], y=b[1])
        c.event_generate("<ButtonRelease-1>", x=b[0], y=b[1])

    def test_draw_select_and_move(self):
        self._drag("Rectangle", (100, 100), (200, 180))
        rect = self.ed.selected
        self.assertEqual(self.doc.shape_info(rect)["type"], hg.SHAPE_RECT)
        self._drag("Pen", (100, 300), (300, 320))
        self.assertEqual(self.doc.shape_info(self.ed.selected)["type"], hg.SHAPE_POLYLINE)
        self.ed.tool.set("Select")
        self._drag("Select", (150, 140), (170, 140))
        self.assertEqual(self.ed.selected, rect)
        self.assertGreater(self.doc.shape_transform(rect)[0], 0)
        self.ed.delete_selected()
        self.assertNotIn(rect, self.doc.shape_ids())
        self.ed.undo()
        self.assertIn(rect, self.doc.shape_ids())

    def test_multi_select_box_and_right_click(self):
        for a, b in (((60, 60), (120, 110)), ((300, 200), (360, 260)), ((450, 60), (500, 100))):
            self._drag("Rectangle", a, b)
        r1, r2, r3 = self.doc.shape_ids()
        c = self.ed.canvas
        self.ed.tool.set("Select")
        c.event_generate("<ButtonPress-1>", x=90, y=85)
        c.event_generate("<ButtonRelease-1>", x=90, y=85)
        c.event_generate("<ButtonPress-1>", x=330, y=230, state=0x0001)  # Shift+click adds
        c.event_generate("<ButtonRelease-1>", x=330, y=230, state=0x0001)
        self.assertEqual(sorted(self.ed.selection()), sorted([r1, r2]))
        self.assertIn("2", self.ed.shape_label.cget("text"))
        x0 = self.doc.shape_transform(r2)[0]
        self.ed.nudge(1, 0, 10)
        self.assertAlmostEqual(self.doc.shape_transform(r2)[0], x0 + 10)
        self.assertAlmostEqual(self.doc.shape_transform(r1)[0], self.doc.shape_transform(r2)[0])
        # Box selection touching only the third shape, then Ctrl+box adds the first.
        self._drag("Select", (440, 50), (510, 110))
        self.assertEqual(self.ed.selection(), [r3])
        c.event_generate("<ButtonPress-1>", x=40, y=40, state=0x0004)
        c.event_generate("<B1-Motion>", x=130, y=120, state=0x0004)
        c.event_generate("<ButtonRelease-1>", x=130, y=120, state=0x0004)
        self.assertEqual(sorted(self.ed.selection()), sorted([r1, r3]))
        # Right click on the second shape: it becomes the selection and the menu opens.
        with mock.patch.object(self.ed, "_show_context_menu") as menu:
            c.event_generate("<ButtonPress-3>", x=330, y=230)
            c.event_generate("<ButtonRelease-3>", x=330, y=230)
            menu.assert_called_once()
        self.assertEqual(self.ed.selection(), [r2])
        self.ed.select_all()
        self.ed.delete_selected()
        self.assertEqual(self.doc.shape_ids(), [])
        # Canvas position readout (top right).
        c.event_generate("<Motion>", x=200, y=150)
        texts = [c.itemcget(i, "text") for i in c.find_withtag("loc") if c.type(i) == "text"]
        self.assertEqual(len(texts), 1)
        self.assertRegex(texts[0], r"^X -?\d+  Y -?\d+$")

    def test_polygon_tool_and_keys(self):
        self.ed.tool.set("Polygon")
        c = self.ed.canvas
        for x, y in ((100, 100), (200, 100), (150, 200)):
            c.event_generate("<ButtonPress-1>", x=x, y=y)
        self.ed._finish_polygon()
        poly = self.ed.selected
        self.assertEqual(len(self.doc.shape_points(poly)), 3)
        self.ed.key_selected(0, hg.INTERP_LINEAR)
        self.ed.set_frame(12)
        self.ed._xf_vars[2].set("90")
        self.ed.apply_transform()
        self.assertAlmostEqual(self.doc.shape_transform(poly, 12)[2], 90.0, places=3)
        self.assertEqual(self.doc.key_frames(hg.TARGET_SHAPE, poly), [0.0, 12.0])


_EDITOR_MODULE = None


def _import_editor():
    """Imports editor.py once, stubbing optional third-party modules that are absent.

    Only modules that cannot be found are stubbed, so real installations are used
    whenever present. (sys.modules is not restored afterwards: extension modules
    such as numpy cannot be imported twice in one process.)
    """
    global _EDITOR_MODULE
    if _EDITOR_MODULE is None:
        for name in ('requests_oauthlib', 'keyring', 'requests'):
            if importlib.util.find_spec(name) is None:
                sys.modules.setdefault(name, mock.MagicMock())
        import editor
        _EDITOR_MODULE = editor
    return _EDITOR_MODULE


try:
    _import_editor()
except Exception as _exc:  # pragma: no cover - reported by the skip below
    _EDITOR_IMPORT_ERROR = _exc
else:
    _EDITOR_IMPORT_ERROR = None


@unittest.skipUnless(READY and _EDITOR_IMPORT_ERROR is None, REASON)
class TestHabaEditorWorkspaces(unittest.TestCase):
    def setUp(self):
        self.editor_mod = _import_editor()
        self.root = tk.Tk()
        self.root.geometry("1000x700")
        self._cwd = os.getcwd()
        import tempfile
        self._tmp = tempfile.TemporaryDirectory()
        os.chdir(self._tmp.name)  # ConfigManager creates ./haba
        import settings as settings_mod
        prefs = settings_mod.Settings(os.path.join(self._tmp.name, "settings.json"))
        prefs.theme, prefs.language = "greenhouse", "en"
        self.app = self.editor_mod.HabaEditor(master=self.root, settings=prefs)
        self.root.update()

    def tearDown(self):
        if self.app.graphics_editor is not None:
            self.app.graphics_editor.dirty = False
        import i18n
        i18n.set_language("en")
        self.root.destroy()
        os.chdir(self._cwd)
        self._tmp.cleanup()

    def _menu_labels(self, label):
        mb = self.app.menu_bar.menubar
        menu = mb.nametowidget(mb.entrycget(mb.index(label), "menu"))
        return [menu.entrycget(i, "label") for i in range(menu.index("end") + 1) if menu.type(i) != "separator"]

    def test_menus(self):
        file_items = self._menu_labels("File")
        for item in ("New...", "Open...", "Save", "Save As...", "Render Image...", "Render Animation...", "Import OBJ..."):
            self.assertIn(item, file_items)
        self.assertIn("Presentation Editor", self._menu_labels("View"))
        self.assertIn("Run Script", self._menu_labels("Tools"))
        self.assertIn("Export to HTML", self._menu_labels("Export"))
        self.assertIn("Launch Quanta Demo", self._menu_labels("LLM Assistant"))

    def test_new_prompts_and_switches_workspaces(self):
        with mock.patch.object(self.editor_mod, "ask_new_document_kind", return_value="3d"):
            self.app.new_file()
        self.assertEqual(self.app.workspace, "graphics")
        self.assertEqual(self.app.graphics_editor.doc.doc_type, hg.DOC_3D)
        self.assertIn("[3D]", self.root.title())
        self.app.show_presentation_editor()
        self.assertEqual(self.app.workspace, "presentation")
        self.assertEqual(self.app.menu_bar.workspace_var.get(), "presentation")
        self.app.show_graphics_editor()
        self.assertEqual(self.app.workspace, "graphics")
        with mock.patch.object(self.editor_mod, "ask_new_document_kind", return_value="presentation"):
            self.app.new_file()
        self.assertEqual(self.app.workspace, "presentation")
        self.assertIn("New Presentation", self.app.raw_text.get("1.0", tk.END))

    def _top_menus(self):
        mb = self.app.menu_bar.menubar
        return [mb.entrycget(i, "label") for i in range(mb.index("end") + 1) if mb.type(i) == "cascade"]

    def test_live_settings_switch(self):
        import themes
        with mock.patch.object(self.editor_mod, "ask_new_document_kind", return_value="anim3d"):
            self.app.new_file()
        ed = self.app.graphics_editor
        doc = ed.doc
        ed.dirty = True
        self.app.apply_settings("dark", "de")
        self.assertEqual(themes.current_theme(), "dark")
        self.assertEqual(self._top_menus()[0], "Datei")
        self.assertIn("Haba-Editor", self.root.title())
        self.assertIs(self.app.graphics_editor.doc, doc)          # same document
        self.assertIsNot(self.app.graphics_editor, ed)            # rebuilt, translated UI
        self.assertTrue(self.app.graphics_editor.dirty)           # unsaved state kept
        self.assertEqual(self.app.raw_label.cget("text"), "Roher .haba-Text")
        self.assertEqual(self.app.settings.language, "de")
        self.assertTrue(os.path.exists(self.app.settings.path))
        self.app.apply_settings("greenhouse", "en")
        self.assertEqual(self._top_menus()[0], "File")

    def test_open_and_save_route_by_type(self):
        path = os.path.join(self._tmp.name, "anim.habab")
        doc = hg.Document.new(hg.DOC_ANIM2D)
        doc.add_shape(hg.SHAPE_ELLIPSE, [(0, 0), (10, 10)])
        doc.save(path)
        doc.close()
        self.assertTrue(self.app.open_file(path))
        self.assertEqual(self.app.workspace, "graphics")
        self.assertEqual(len(self.app.graphics_editor.doc.shape_ids()), 1)
        self.app.graphics_editor.add_layer()
        self.assertTrue(self.app.graphics_editor.dirty)
        self.assertTrue(self.app.save_file())
        self.assertFalse(self.app.graphics_editor.dirty)
        self.assertEqual(len(hg.Document.load(path).layer_ids()), 2)
        haba = os.path.join(self._tmp.name, "doc.haba")
        with open(haba, "w") as f:
            f.write("<content_layer>Hello</content_layer>")
        self.assertTrue(self.app.open_file(haba))
        self.assertEqual(self.app.workspace, "presentation")
        self.assertIn("Hello", self.app.raw_text.get("1.0", tk.END))


if __name__ == "__main__":
    unittest.main()
