"""Tests for the habagfx ctypes binding to the C++ graphics engine.

Skipped when libhabagfx has not been built (make build-cpp).
"""
import os
import sys
import tempfile
import threading
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', '..', 'src', 'p'))

import habagfx as hg

AVAILABLE = hg.is_available()


@unittest.skipUnless(AVAILABLE, "libhabagfx not built (run: make build-cpp)")
class TestHabagfx3D(unittest.TestCase):
    def setUp(self):
        self.doc = hg.Document.new(hg.DOC_3D)
        self.ball = self.doc.add_primitive(hg.PRIM_ICOSPHERE, 3, "Ball")
        self.doc.frame_camera()

    def tearDown(self):
        self.doc.close()

    def test_version_and_threads(self):
        self.assertIn("habagfx", hg.version())
        self.assertGreaterEqual(hg.thread_count(), 1)

    def test_nodes_and_materials(self):
        self.assertEqual(self.doc.node_ids(), [self.ball])
        self.assertEqual(self.doc.node_name(self.ball), "Ball")
        self.doc.set_node_transform(self.ball, [1, 2, 3, 10, 20, 30, 1, 2, 1])
        self.assertAlmostEqual(self.doc.node_transform(self.ball)[1], 2.0)
        self.doc.set_node_material(self.ball, color=(1, 0, 0), metallic=0.8)
        m = self.doc.node_material(self.ball)
        self.assertAlmostEqual(m["metallic"], 0.8, places=5)
        self.assertAlmostEqual(m["color"][0], 1.0)
        dup = self.doc.duplicate_node(self.ball)
        self.assertEqual(len(self.doc.node_ids()), 2)
        self.doc.delete_node(dup)
        self.assertEqual(self.doc.node_ids(), [self.ball])

    def test_render_pick_and_sculpt(self):
        w, h = 80, 60
        buf = self.doc.render3d(w, h, mode=hg.SHADE_LIT, selected=self.ball)
        self.assertEqual(len(buf), w * h * 4)
        hit = self.doc.pick(w / 2, h / 2, w, h)
        self.assertIsNotNone(hit)
        node, pos, normal = hit
        self.assertEqual(node, self.ball)
        before = self.doc.mesh_stats(self.ball)
        affected = self.doc.sculpt(node, hg.BRUSH_DRAW, pos, normal, 0.5, 0.8, symmetry=True)
        self.assertGreater(affected, 0)
        self.assertEqual(self.doc.mesh_stats(self.ball), before)  # sculpting keeps topology
        self.assertIsNone(self.doc.pick(1, 1, w, h))  # corner misses the sphere

    def test_subdivide_and_undo(self):
        v, t = self.doc.mesh_stats(self.ball)
        self.doc.push_undo()
        self.assertEqual(self.doc.subdivide(self.ball), t * 4)
        self.assertTrue(self.doc.undo())
        self.assertEqual(self.doc.mesh_stats(self.ball), (v, t))
        self.assertTrue(self.doc.redo())
        self.assertEqual(self.doc.mesh_stats(self.ball)[1], t * 4)

    def test_save_load_roundtrip(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "scene.habab")
            self.doc.set_meta("title", "Test Scene")
            self.doc.save(path)
            self.assertTrue(hg.is_habab_file(path))
            self.assertEqual(hg.file_type(path), hg.DOC_3D)
            loaded = hg.Document.load(path)
            info = loaded.info()
            self.assertEqual(info["nodes"], 1)
            self.assertEqual(info["meta"]["title"], "Test Scene")
            loaded.close()

    def test_corrupted_file_is_rejected(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "bad.habab")
            self.doc.save(path)
            data = bytearray(open(path, "rb").read())
            data[len(data) // 2] ^= 0xFF
            open(path, "wb").write(bytes(data))
            with self.assertRaises(hg.GfxError):
                hg.Document.load(path)

    def test_obj_export_import(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "ball.obj")
            self.assertEqual(self.doc.export_obj(path), 1)
            nid = self.doc.import_obj(path)
            self.assertEqual(self.doc.mesh_stats(nid), self.doc.mesh_stats(self.ball))

    def test_raytrace_on_worker_thread_with_cancel(self):
        clone = self.doc.clone()
        result = {}

        def work():
            result["buf"] = clone.raytrace(48, 32, samples=1, ao_samples=0)

        t = threading.Thread(target=work)
        t.start()
        t.join(60)
        self.assertIsNotNone(result["buf"])
        done, total = clone.job_progress()
        self.assertEqual(done, total)
        clone.cancel_job()
        self.assertIsNone(clone.raytrace(48, 32, samples=1))  # cancelled before start
        clone.close()

    def test_png_and_ppm_output(self):
        buf = self.doc.render3d(32, 24)
        ppm = hg.rgba_to_ppm(buf, 32, 24)
        self.assertTrue(ppm.startswith(b"P6 32 24 255\n"))
        self.assertEqual(len(ppm), len(b"P6 32 24 255\n") + 32 * 24 * 3)
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "out.png")
            hg.write_png(path, buf, 32, 24)
            self.assertEqual(open(path, "rb").read(8), b"\x89PNG\r\n\x1a\n")

    def test_wrong_document_kind_raises(self):
        with self.assertRaises(hg.GfxError):
            self.doc.shape_ids()


@unittest.skipUnless(AVAILABLE, "libhabagfx not built (run: make build-cpp)")
class TestHabagfxAnimationAnd2D(unittest.TestCase):
    def test_3d_keyframes(self):
        doc = hg.Document.new(hg.DOC_ANIM3D)
        n = doc.add_primitive(hg.PRIM_CUBE, 1)
        doc.set_key(hg.TARGET_NODE, n, hg.PROP_TX, 0, 0.0, hg.INTERP_LINEAR)
        doc.set_key(hg.TARGET_NODE, n, hg.PROP_TX, 10, 10.0, hg.INTERP_LINEAR)
        self.assertAlmostEqual(doc.eval_property(hg.TARGET_NODE, n, hg.PROP_TX, 5), 5.0, places=4)
        self.assertAlmostEqual(doc.node_transform(n, 5)[0], 5.0, places=4)
        self.assertEqual(doc.node_transform(n)[0], 0.0)  # rest pose untouched
        self.assertEqual(doc.key_frames(hg.TARGET_NODE, n), [0.0, 10.0])
        self.assertTrue(doc.track_exists(hg.TARGET_NODE, n, hg.PROP_TX))
        self.assertEqual(doc.delete_key(hg.TARGET_NODE, n, 10), 1)
        self.assertEqual(doc.key_frames(hg.TARGET_NODE, n), [0.0])
        doc.set_timeline(30, 0, 5)
        self.assertEqual(doc.timeline(), {"fps": 30.0, "start": 0, "end": 5})
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(doc.render_sequence(d, "f", 32, 24), 6)
            self.assertEqual(sorted(os.listdir(d))[0], "f_0000.png")
        doc.close()

    def test_2d_shapes_layers_and_render(self):
        doc = hg.Document.new(hg.DOC_ANIM2D)
        doc.set_canvas(200, 100, (1, 1, 1, 1))
        top = doc.add_layer("Top")
        r = doc.add_shape(hg.SHAPE_RECT, [(10, 10), (50, 40)], fill=(1, 0, 0, 1), layer=top)
        e = doc.add_shape(hg.SHAPE_ELLIPSE, [(100, 10), (60, 60)])
        p = doc.add_shape(hg.SHAPE_POLYLINE, [(0, 90), (100, 95), (200, 90)], stroke_width=4)
        self.assertEqual(set(doc.shape_ids()), {r, e, p})
        self.assertEqual(doc.hit_test(30, 30), r)
        self.assertEqual(doc.hit_test(130, 40), e)
        self.assertEqual(doc.shape_points(p)[1], (100.0, 95.0))
        self.assertEqual(doc.shape_style(p)["fill"][3], 0.0)  # open strokes have no fill
        doc.set_key(hg.TARGET_SHAPE, r, hg.PROP_TX, 0, 0, hg.INTERP_LINEAR)
        doc.set_key(hg.TARGET_SHAPE, r, hg.PROP_TX, 10, 100, hg.INTERP_LINEAR)
        self.assertAlmostEqual(doc.shape_transform(r, 5)[0], 50.0, places=4)
        self.assertEqual(doc.hit_test(30, 30, frame=10), 0)
        buf = doc.render2d(200, 100, frame=5, onion=(1, 1))
        px = bytes(buf)
        x, y = 30 + 50, 30  # the rectangle moved 50px right at frame 5
        self.assertGreater(px[(y * 200 + x) * 4], 200)      # red channel high
        self.assertLess(px[(y * 200 + x) * 4 + 1], 60)      # green low
        doc.set_layer_props(top, visible=False)
        self.assertEqual(doc.hit_test(80, 30, frame=5), 0)  # hidden layers are not hit
        self.assertTrue(doc.move_shape(e, -1))
        doc.delete_layer(top)
        self.assertNotIn(r, doc.shape_ids())
        doc.close()

    def test_invalid_inputs(self):
        with self.assertRaises(hg.GfxError):
            hg.Document.new(99)
        with self.assertRaises(hg.GfxError):
            hg.Document.load("/nonexistent/path.habab")
        doc = hg.Document.new(hg.DOC_2D)
        with self.assertRaises(hg.GfxError):
            doc.add_shape(hg.SHAPE_RECT, [(0, 0)])
        with self.assertRaises(hg.GfxError):
            doc.add_primitive(hg.PRIM_CUBE)
        doc.close()


if __name__ == "__main__":
    unittest.main()
