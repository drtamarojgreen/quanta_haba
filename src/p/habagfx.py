"""
habagfx.py - Python binding (ctypes) for the QuantaHaba C++ graphics engine.

The engine (libhabagfx) implements 2D/3D modeling, sculpting, rendering and
animation in multithreaded C++. This module exposes it with a small Pythonic
API used by the graphics editors, tests and user scripts::

    import habagfx as hg
    doc = hg.Document.new(hg.DOC_3D)
    ball = doc.add_primitive(hg.PRIM_ICOSPHERE, 4, "Ball")
    doc.frame_camera()
    rgba = doc.render3d(640, 480, mode=hg.SHADE_LIT)
    hg.write_png("ball.png", rgba, 640, 480)
    doc.save("ball.habab")

ctypes releases the GIL while a foreign function runs, so long renders can be
run from a worker thread (on a ``doc.clone()``) without freezing Tkinter.
"""

import ctypes
import ctypes.util
import json
import os
import sys

# ---------------------------------------------------------------- constants
DOC_2D, DOC_3D, DOC_ANIM2D, DOC_ANIM3D = 1, 2, 3, 4
DOC_TYPE_NAMES = {
    DOC_2D: "2D",
    DOC_3D: "3D",
    DOC_ANIM2D: "2D Animation",
    DOC_ANIM3D: "3D Animation",
}

PRIM_CUBE, PRIM_PLANE, PRIM_UVSPHERE, PRIM_ICOSPHERE, PRIM_CYLINDER, PRIM_CONE, PRIM_TORUS = range(7)
PRIMITIVE_NAMES = ["Cube", "Plane", "UV Sphere", "Ico Sphere", "Cylinder", "Cone", "Torus"]
PRIMITIVE_DEFAULT_DETAIL = [4, 8, 24, 4, 24, 24, 24]

SHADE_SOLID, SHADE_LIT, SHADE_NORMALS = 0, 1, 2
FLAG_WIREFRAME, FLAG_GRID = 1, 2

BRUSH_DRAW, BRUSH_INFLATE, BRUSH_SMOOTH, BRUSH_FLATTEN, BRUSH_PINCH, BRUSH_GRAB, BRUSH_CREASE = range(7)
BRUSH_NAMES = ["Draw", "Inflate", "Smooth", "Flatten", "Pinch", "Grab", "Crease"]
SCULPT_INVERT, SCULPT_SYMMETRY_X = 1, 2

SHAPE_RECT, SHAPE_ELLIPSE, SHAPE_LINE, SHAPE_POLYLINE, SHAPE_POLYGON = range(5)
SHAPE_NAMES = ["Rectangle", "Ellipse", "Line", "Polyline", "Polygon"]

TARGET_NODE, TARGET_CAMERA, TARGET_SHAPE = 0, 1, 2
INTERP_STEP, INTERP_LINEAR, INTERP_EASE, INTERP_SMOOTH = range(4)
INTERP_NAMES = ["Step", "Linear", "Ease", "Smooth"]

# Animatable property ids (must match Animation.h)
PROP_TX, PROP_TY, PROP_TZ = 0, 1, 2
PROP_RX, PROP_RY, PROP_RZ = 3, 4, 5
PROP_SX, PROP_SY, PROP_SZ = 6, 7, 8
PROP_COLOR_R, PROP_COLOR_G, PROP_COLOR_B, PROP_COLOR_A = 9, 10, 11, 12
PROP_OPACITY, PROP_VISIBLE = 13, 14
PROP_CAM_PX, PROP_CAM_PY, PROP_CAM_PZ, PROP_CAM_TX, PROP_CAM_TY, PROP_CAM_TZ, PROP_CAM_FOV = range(20, 27)
PROP_ROTATION_2D, PROP_STROKE_WIDTH = 30, 31
NODE_TRANSFORM_PROPS = [PROP_TX, PROP_TY, PROP_TZ, PROP_RX, PROP_RY, PROP_RZ, PROP_SX, PROP_SY, PROP_SZ]
SHAPE_TRANSFORM_PROPS = [PROP_TX, PROP_TY, PROP_ROTATION_2D, PROP_SX, PROP_SY]

HABAB_MAGIC = b"\x89HABAB\r\n"


class GfxError(RuntimeError):
    """Raised when the graphics engine reports an error."""


class LibraryNotFound(GfxError):
    """Raised when libhabagfx cannot be located."""


# ---------------------------------------------------------------- loading
_lib = None
_lib_error = None


def _candidate_paths():
    here = os.path.dirname(os.path.abspath(__file__))
    names = {
        "linux": ["libhabagfx.so"],
        "darwin": ["libhabagfx.dylib"],
        "win32": ["habagfx.dll", "libhabagfx.dll"],
    }.get(sys.platform, ["libhabagfx.so"])
    env = os.environ.get("HABAGFX_LIB")
    if env:
        yield env
    dirs = [
        here,
        os.path.join(here, "..", "c", "build"),
        os.path.join(here, "..", "c", "build", "Release"),
        os.path.join(here, "lib"),
        os.getcwd(),
    ]
    for d in dirs:
        for n in names:
            yield os.path.normpath(os.path.join(d, n))
    found = ctypes.util.find_library("habagfx")
    if found:
        yield found


def _declare(lib):
    c_int, c_float, c_char_p, c_void_p = ctypes.c_int, ctypes.c_float, ctypes.c_char_p, ctypes.c_void_p
    fp = ctypes.POINTER(ctypes.c_float)
    ip = ctypes.POINTER(ctypes.c_int)
    u8p = ctypes.c_void_p  # raw buffers passed as addresses
    sigs = {
        "hg_version": (c_char_p, []),
        "hg_thread_count": (c_int, []),
        "hg_set_thread_count": (None, [c_int]),
        "hg_last_error": (c_char_p, []),
        "hg_doc_new": (c_void_p, [c_int]),
        "hg_doc_load": (c_void_p, [c_char_p]),
        "hg_doc_clone": (c_void_p, [c_void_p]),
        "hg_doc_free": (None, [c_void_p]),
        "hg_doc_save": (c_int, [c_void_p, c_char_p]),
        "hg_doc_type": (c_int, [c_void_p]),
        "hg_file_type": (c_int, [c_char_p]),
        "hg_doc_info_json": (c_int, [c_void_p, c_char_p, c_int]),
        "hg_doc_set_meta": (c_int, [c_void_p, c_char_p, c_char_p]),
        "hg_undo_push": (c_int, [c_void_p]),
        "hg_undo": (c_int, [c_void_p]),
        "hg_redo": (c_int, [c_void_p]),
        "hg_job_cancel": (None, [c_void_p]),
        "hg_job_reset": (None, [c_void_p]),
        "hg_job_progress": (None, [c_void_p, ip, ip]),
        "hg3_add_primitive": (c_int, [c_void_p, c_int, c_int, c_char_p]),
        "hg3_node_count": (c_int, [c_void_p]),
        "hg3_node_id_at": (c_int, [c_void_p, c_int]),
        "hg3_node_get_name": (c_int, [c_void_p, c_int, c_char_p, c_int]),
        "hg3_node_set_name": (c_int, [c_void_p, c_int, c_char_p]),
        "hg3_node_get_transform": (c_int, [c_void_p, c_int, fp]),
        "hg3_node_eval_transform": (c_int, [c_void_p, c_int, c_float, fp]),
        "hg3_node_set_transform": (c_int, [c_void_p, c_int, fp]),
        "hg3_node_get_material": (c_int, [c_void_p, c_int, fp]),
        "hg3_node_set_material": (c_int, [c_void_p, c_int, fp]),
        "hg3_node_get_visible": (c_int, [c_void_p, c_int]),
        "hg3_node_set_visible": (c_int, [c_void_p, c_int, c_int]),
        "hg3_node_delete": (c_int, [c_void_p, c_int]),
        "hg3_node_duplicate": (c_int, [c_void_p, c_int]),
        "hg3_mesh_stats": (c_int, [c_void_p, c_int, ip, ip]),
        "hg3_subdivide": (c_int, [c_void_p, c_int]),
        "hg3_smooth": (c_int, [c_void_p, c_int, c_int, c_float]),
        "hg3_export_obj": (c_int, [c_void_p, c_char_p, c_int]),
        "hg3_import_obj": (c_int, [c_void_p, c_char_p, c_char_p]),
        "hg3_camera_get": (c_int, [c_void_p, fp]),
        "hg3_camera_set": (c_int, [c_void_p, fp]),
        "hg3_camera_orbit": (None, [c_void_p, c_float, c_float]),
        "hg3_camera_pan": (None, [c_void_p, c_float, c_float]),
        "hg3_camera_dolly": (None, [c_void_p, c_float]),
        "hg3_camera_frame": (None, [c_void_p, c_int]),
        "hg3_light_count": (c_int, [c_void_p]),
        "hg3_light_get": (c_int, [c_void_p, c_int, fp]),
        "hg3_light_set": (c_int, [c_void_p, c_int, fp]),
        "hg3_render": (c_int, [c_void_p, c_float, u8p, c_int, c_int, c_int, c_int, c_int]),
        "hg3_render_sel": (c_int, [c_void_p, c_float, u8p, c_int, c_int, c_int, c_int, ctypes.POINTER(c_int), c_int]),
        "hg3_raytrace": (c_int, [c_void_p, c_float, u8p, c_int, c_int, c_int, c_int, c_int, c_int]),
        "hg3_pick": (c_int, [c_void_p, c_float, c_float, c_float, c_int, c_int, c_int, fp]),
        "hg3_project": (c_int, [c_void_p, c_float, fp, c_int, c_int, fp]),
        "hg3_sculpt": (c_int, [c_void_p, c_float, c_int, c_int, fp, fp, fp, c_float, c_float, c_int]),
        "hg2_canvas_get": (c_int, [c_void_p, fp]),
        "hg2_canvas_set": (c_int, [c_void_p, fp]),
        "hg2_layer_add": (c_int, [c_void_p, c_char_p]),
        "hg2_layer_count": (c_int, [c_void_p]),
        "hg2_layer_id_at": (c_int, [c_void_p, c_int]),
        "hg2_layer_get_name": (c_int, [c_void_p, c_int, c_char_p, c_int]),
        "hg2_layer_set_name": (c_int, [c_void_p, c_int, c_char_p]),
        "hg2_layer_get_props": (c_int, [c_void_p, c_int, fp]),
        "hg2_layer_set_props": (c_int, [c_void_p, c_int, fp]),
        "hg2_layer_delete": (c_int, [c_void_p, c_int]),
        "hg2_shape_add": (c_int, [c_void_p, c_int, c_int, fp, c_int, fp]),
        "hg2_shape_count": (c_int, [c_void_p]),
        "hg2_shape_id_at": (c_int, [c_void_p, c_int]),
        "hg2_shape_get_info": (c_int, [c_void_p, c_int, ip]),
        "hg2_shape_get_style": (c_int, [c_void_p, c_int, fp]),
        "hg2_shape_set_style": (c_int, [c_void_p, c_int, fp]),
        "hg2_shape_get_transform": (c_int, [c_void_p, c_int, fp]),
        "hg2_shape_eval_transform": (c_int, [c_void_p, c_int, c_float, fp]),
        "hg2_shape_set_transform": (c_int, [c_void_p, c_int, fp]),
        "hg2_shape_get_points": (c_int, [c_void_p, c_int, fp, c_int]),
        "hg2_shape_set_points": (c_int, [c_void_p, c_int, fp, c_int]),
        "hg2_shape_set_closed": (c_int, [c_void_p, c_int, c_int]),
        "hg2_shape_set_layer": (c_int, [c_void_p, c_int, c_int]),
        "hg2_shape_delete": (c_int, [c_void_p, c_int]),
        "hg2_shape_move": (c_int, [c_void_p, c_int, c_int]),
        "hg2_shape_duplicate": (c_int, [c_void_p, c_int]),
        "hg2_hit_test": (c_int, [c_void_p, c_float, c_float, c_float, c_float]),
        "hg2_shape_bounds": (c_int, [c_void_p, c_float, c_int, fp]),
        "hg2_render": (c_int, [c_void_p, c_float, u8p, c_int, c_int, fp, c_int, c_int, c_int]),
        "hg_time_get": (c_int, [c_void_p, fp]),
        "hg_time_set": (c_int, [c_void_p, fp]),
        "hg_key_set": (c_int, [c_void_p, c_int, c_int, c_int, c_float, c_float, c_int]),
        "hg_key_delete": (c_int, [c_void_p, c_int, c_int, c_int, c_float]),
        "hg_key_transform": (c_int, [c_void_p, c_int, c_int, c_float, c_int]),
        "hg_key_frames": (c_int, [c_void_p, c_int, c_int, fp, c_int]),
        "hg_track_exists": (c_int, [c_void_p, c_int, c_int, c_int]),
        "hg_track_count": (c_int, [c_void_p]),
        "hg_eval_property": (c_int, [c_void_p, c_int, c_int, c_int, c_float, fp]),
        "hg_set_property": (c_int, [c_void_p, c_int, c_int, c_int, c_float]),
        "hg_write_png": (c_int, [c_char_p, u8p, c_int, c_int]),
        "hg_rgba_to_ppm": (c_int, [u8p, c_int, c_int, u8p, c_int]),
        "hg_render_sequence": (c_int, [c_void_p, c_char_p, c_char_p, c_int, c_int, c_int, c_int]),
    }
    for name, (res, args) in sigs.items():
        fn = getattr(lib, name)
        fn.restype = res
        fn.argtypes = args


def load_library():
    """Loads libhabagfx (cached). Raises LibraryNotFound with build instructions."""
    global _lib, _lib_error
    if _lib is not None:
        return _lib
    errors = []
    for path in _candidate_paths():
        if not os.path.exists(path) and os.sep in path:
            continue
        try:
            lib = ctypes.CDLL(path)
            _declare(lib)
            _lib = lib
            return _lib
        except (OSError, AttributeError) as exc:
            errors.append(f"{path}: {exc}")
    _lib_error = (
        "The QuantaHaba graphics engine (libhabagfx) was not found.\n"
        "Build it with:  make build-cpp   (or: cd src/c && mkdir -p build && cd build && cmake .. && cmake --build .)\n"
        "or point HABAGFX_LIB at the library file."
    )
    if errors:
        _lib_error += "\n\nLoad attempts:\n" + "\n".join(errors)
    raise LibraryNotFound(_lib_error)


def is_available():
    try:
        load_library()
        return True
    except LibraryNotFound:
        return False


def _err():
    msg = load_library().hg_last_error()
    return GfxError(msg.decode("utf-8", "replace") if msg else "unknown graphics engine error")


def _check(rc):
    if rc is None:
        return rc
    if rc < 0:
        raise _err()
    return rc


def _enc(s):
    return s.encode("utf-8") if isinstance(s, str) else s


def _floats(values):
    values = list(values)
    return (ctypes.c_float * len(values))(*values)


def _out(n):
    return (ctypes.c_float * n)()


def version():
    return load_library().hg_version().decode()


def thread_count():
    return load_library().hg_thread_count()


def set_thread_count(n):
    load_library().hg_set_thread_count(int(n))


def file_type(path):
    """Returns the document type stored in a .habab header, or raises GfxError."""
    return _check(load_library().hg_file_type(_enc(path)))


def is_habab_file(path):
    try:
        with open(path, "rb") as f:
            return f.read(8) == HABAB_MAGIC
    except OSError:
        return False


def _as_ctypes_buffer(data):
    if isinstance(data, ctypes.Array):
        return data
    raw = bytes(data)
    return (ctypes.c_uint8 * len(raw)).from_buffer_copy(raw)


def write_png(path, rgba, width, height):
    if len(rgba) < width * height * 4:
        raise GfxError("pixel buffer is smaller than width*height*4")
    buf = _as_ctypes_buffer(rgba)
    _check(load_library().hg_write_png(_enc(path), ctypes.addressof(buf), int(width), int(height)))


def rgba_to_ppm(rgba, width, height):
    """Converts an RGBA buffer into binary PPM bytes (for tkinter.PhotoImage)."""
    lib = load_library()
    src = _as_ctypes_buffer(rgba)
    need = _check(lib.hg_rgba_to_ppm(ctypes.addressof(src), width, height, None, 0))
    out = (ctypes.c_uint8 * need)()
    _check(lib.hg_rgba_to_ppm(ctypes.addressof(src), width, height, ctypes.addressof(out), need))
    return bytes(out)


# ---------------------------------------------------------------- document
class Document:
    """A .habab document (2D, 3D, 2D animation or 3D animation)."""

    def __init__(self, handle):
        if not handle:
            raise _err()
        self._lib = load_library()
        self._h = ctypes.c_void_p(handle)
        self.path = None

    # ---- lifecycle
    @classmethod
    def new(cls, doc_type):
        lib = load_library()
        return cls(lib.hg_doc_new(int(doc_type)))

    @classmethod
    def load(cls, path):
        lib = load_library()
        doc = cls(lib.hg_doc_load(_enc(path)))
        doc.path = path
        return doc

    def clone(self):
        """Independent copy for worker threads (meshes are shared copy-on-write)."""
        return Document(self._lib.hg_doc_clone(self._h))

    def close(self):
        if getattr(self, "_h", None) and self._h.value:
            self._lib.hg_doc_free(self._h)
            self._h = ctypes.c_void_p(None)

    def __del__(self):
        try:
            self.close()
        except Exception:
            pass

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def save(self, path=None):
        path = path or self.path
        if not path:
            raise GfxError("no file name given")
        _check(self._lib.hg_doc_save(self._h, _enc(path)))
        self.path = path

    @property
    def doc_type(self):
        return _check(self._lib.hg_doc_type(self._h))

    @property
    def is_3d(self):
        return self.doc_type in (DOC_3D, DOC_ANIM3D)

    @property
    def is_animated(self):
        return self.doc_type in (DOC_ANIM2D, DOC_ANIM3D)

    def info(self):
        n = _check(self._lib.hg_doc_info_json(self._h, None, 0))
        buf = ctypes.create_string_buffer(n + 1)
        self._lib.hg_doc_info_json(self._h, buf, n + 1)
        return json.loads(buf.value.decode("utf-8"))

    def set_meta(self, key, value):
        _check(self._lib.hg_doc_set_meta(self._h, _enc(key), _enc(value) if value is not None else None))

    # ---- undo
    def push_undo(self):
        return _check(self._lib.hg_undo_push(self._h))

    def undo(self):
        return bool(_check(self._lib.hg_undo(self._h)))

    def redo(self):
        return bool(_check(self._lib.hg_redo(self._h)))

    # ---- jobs
    def cancel_job(self):
        self._lib.hg_job_cancel(self._h)

    def reset_job(self):
        self._lib.hg_job_reset(self._h)

    def job_progress(self):
        done, total = ctypes.c_int(0), ctypes.c_int(0)
        self._lib.hg_job_progress(self._h, ctypes.byref(done), ctypes.byref(total))
        return done.value, total.value

    # ---- 3D nodes
    def add_primitive(self, primitive, detail=None, name=""):
        if detail is None:
            detail = PRIMITIVE_DEFAULT_DETAIL[primitive]
        return _check(self._lib.hg3_add_primitive(self._h, int(primitive), int(detail), _enc(name)))

    def node_ids(self):
        n = _check(self._lib.hg3_node_count(self._h))
        return [_check(self._lib.hg3_node_id_at(self._h, i)) for i in range(n)]

    def node_name(self, node_id):
        buf = ctypes.create_string_buffer(256)
        _check(self._lib.hg3_node_get_name(self._h, node_id, buf, 256))
        return buf.value.decode("utf-8", "replace")

    def set_node_name(self, node_id, name):
        _check(self._lib.hg3_node_set_name(self._h, node_id, _enc(name)))

    def node_transform(self, node_id, frame=None):
        """Returns [tx, ty, tz, rx, ry, rz, sx, sy, sz]; animated value when frame is given."""
        out = _out(9)
        if frame is None:
            _check(self._lib.hg3_node_get_transform(self._h, node_id, out))
        else:
            _check(self._lib.hg3_node_eval_transform(self._h, node_id, float(frame), out))
        return list(out)

    def set_node_transform(self, node_id, values):
        _check(self._lib.hg3_node_set_transform(self._h, node_id, _floats(values)))

    def node_material(self, node_id):
        """Returns dict(color=(r,g,b,a), roughness, metallic, emission)."""
        out = _out(7)
        _check(self._lib.hg3_node_get_material(self._h, node_id, out))
        return {"color": tuple(out[0:4]), "roughness": out[4], "metallic": out[5], "emission": out[6]}

    def set_node_material(self, node_id, color=None, roughness=None, metallic=None, emission=None):
        cur = self.node_material(node_id)
        color = color if color is not None else cur["color"]
        if len(color) == 3:
            color = tuple(color) + (1.0,)
        vals = list(color) + [
            cur["roughness"] if roughness is None else roughness,
            cur["metallic"] if metallic is None else metallic,
            cur["emission"] if emission is None else emission,
        ]
        _check(self._lib.hg3_node_set_material(self._h, node_id, _floats(vals)))

    def node_visible(self, node_id):
        return bool(_check(self._lib.hg3_node_get_visible(self._h, node_id)))

    def set_node_visible(self, node_id, visible):
        _check(self._lib.hg3_node_set_visible(self._h, node_id, 1 if visible else 0))

    def delete_node(self, node_id):
        _check(self._lib.hg3_node_delete(self._h, node_id))

    def duplicate_node(self, node_id):
        return _check(self._lib.hg3_node_duplicate(self._h, node_id))

    def mesh_stats(self, node_id):
        v, t = ctypes.c_int(0), ctypes.c_int(0)
        _check(self._lib.hg3_mesh_stats(self._h, node_id, ctypes.byref(v), ctypes.byref(t)))
        return v.value, t.value

    def subdivide(self, node_id):
        return _check(self._lib.hg3_subdivide(self._h, node_id))

    def smooth_mesh(self, node_id, iterations=2, factor=0.5):
        _check(self._lib.hg3_smooth(self._h, node_id, int(iterations), float(factor)))

    def export_obj(self, path, node_id=0):
        return _check(self._lib.hg3_export_obj(self._h, _enc(path), int(node_id)))

    def import_obj(self, path, name=None):
        name = name or os.path.splitext(os.path.basename(path))[0]
        return _check(self._lib.hg3_import_obj(self._h, _enc(path), _enc(name)))

    # ---- camera & lights
    def camera(self):
        out = _out(10)
        _check(self._lib.hg3_camera_get(self._h, out))
        return list(out)

    def set_camera(self, values):
        _check(self._lib.hg3_camera_set(self._h, _floats(values)))

    def orbit_camera(self, yaw, pitch):
        self._lib.hg3_camera_orbit(self._h, float(yaw), float(pitch))

    def pan_camera(self, dx, dy):
        self._lib.hg3_camera_pan(self._h, float(dx), float(dy))

    def dolly_camera(self, factor):
        self._lib.hg3_camera_dolly(self._h, float(factor))

    def frame_camera(self, node_id=0):
        self._lib.hg3_camera_frame(self._h, int(node_id))

    def lights(self):
        n = _check(self._lib.hg3_light_count(self._h))
        result = []
        for i in range(n):
            out = _out(8)
            _check(self._lib.hg3_light_get(self._h, i, out))
            result.append(list(out))
        return result

    def set_light(self, index, values):
        _check(self._lib.hg3_light_set(self._h, int(index), _floats(values)))

    # ---- 3D rendering / interaction
    def render3d(self, width, height, frame=0.0, mode=SHADE_SOLID, flags=FLAG_GRID, selected=0, buffer=None):
        """selected: a node id, or a sequence of ids (multi-selection; the first one is the active object)."""
        buf = buffer if buffer is not None else (ctypes.c_uint8 * (width * height * 4))()
        ids = [int(i) for i in selected if i] if isinstance(selected, (list, tuple)) else ([int(selected)] if selected else [])
        arr = (ctypes.c_int * max(1, len(ids)))(*ids)
        _check(self._lib.hg3_render_sel(self._h, float(frame), ctypes.addressof(buf), width, height, mode, flags, arr, len(ids)))
        return buf

    def raytrace(self, width, height, frame=0.0, samples=8, max_depth=3, ao_samples=4, ground=True, buffer=None):
        """Final-quality render. Returns the buffer, or None when cancelled."""
        buf = buffer if buffer is not None else (ctypes.c_uint8 * (width * height * 4))()
        rc = self._lib.hg3_raytrace(self._h, float(frame), ctypes.addressof(buf), width, height, int(samples),
                                    int(max_depth), int(ao_samples), 1 if ground else 0)
        if rc == -2:
            return None
        _check(rc)
        return buf

    def pick(self, x, y, width, height, frame=0.0, only_node=0):
        """Returns (node_id, position(3), normal(3)) or None."""
        out = _out(7)
        nid = _check(self._lib.hg3_pick(self._h, float(frame), float(x), float(y), width, height, int(only_node), out))
        if nid <= 0:
            return None
        return nid, tuple(out[0:3]), tuple(out[3:6])

    def project(self, point, width, height, frame=0.0):
        out = _out(2)
        ok = _check(self._lib.hg3_project(self._h, float(frame), _floats(point), width, height, out))
        return (out[0], out[1]) if ok else None

    def sculpt(self, node_id, brush, center, normal, radius, strength, invert=False, symmetry=False,
               grab=(0.0, 0.0, 0.0), frame=0.0):
        flags = (SCULPT_INVERT if invert else 0) | (SCULPT_SYMMETRY_X if symmetry else 0)
        return _check(self._lib.hg3_sculpt(self._h, float(frame), int(node_id), int(brush), _floats(center),
                                           _floats(normal), _floats(grab), float(radius), float(strength), flags))

    # ---- 2D canvas
    def canvas(self):
        out = _out(6)
        _check(self._lib.hg2_canvas_get(self._h, out))
        return {"width": int(out[0]), "height": int(out[1]), "background": tuple(out[2:6])}

    def set_canvas(self, width, height, background=(1.0, 1.0, 1.0, 1.0)):
        _check(self._lib.hg2_canvas_set(self._h, _floats([width, height] + list(background))))

    def add_layer(self, name=""):
        return _check(self._lib.hg2_layer_add(self._h, _enc(name)))

    def layer_ids(self):
        n = _check(self._lib.hg2_layer_count(self._h))
        return [_check(self._lib.hg2_layer_id_at(self._h, i)) for i in range(n)]

    def layer_name(self, layer_id):
        buf = ctypes.create_string_buffer(256)
        _check(self._lib.hg2_layer_get_name(self._h, layer_id, buf, 256))
        return buf.value.decode("utf-8", "replace")

    def set_layer_name(self, layer_id, name):
        _check(self._lib.hg2_layer_set_name(self._h, layer_id, _enc(name)))

    def layer_props(self, layer_id):
        out = _out(3)
        _check(self._lib.hg2_layer_get_props(self._h, layer_id, out))
        return {"visible": out[0] >= 0.5, "locked": out[1] >= 0.5, "opacity": out[2]}

    def set_layer_props(self, layer_id, visible=None, locked=None, opacity=None):
        cur = self.layer_props(layer_id)
        vals = [
            1.0 if (cur["visible"] if visible is None else visible) else 0.0,
            1.0 if (cur["locked"] if locked is None else locked) else 0.0,
            cur["opacity"] if opacity is None else opacity,
        ]
        _check(self._lib.hg2_layer_set_props(self._h, layer_id, _floats(vals)))

    def delete_layer(self, layer_id):
        _check(self._lib.hg2_layer_delete(self._h, layer_id))

    def add_shape(self, shape_type, points, fill=(0.3, 0.69, 0.31, 1.0), stroke=(0.21, 0.45, 0.22, 1.0),
                  stroke_width=2.0, opacity=1.0, layer=0):
        flat = [c for p in points for c in p]
        style = list(fill) + list(stroke) + [stroke_width, opacity]
        return _check(self._lib.hg2_shape_add(self._h, int(layer), int(shape_type), _floats(flat) if flat else None,
                                              len(points), _floats(style)))

    def shape_ids(self):
        n = _check(self._lib.hg2_shape_count(self._h))
        return [_check(self._lib.hg2_shape_id_at(self._h, i)) for i in range(n)]

    def shape_info(self, shape_id):
        out = (ctypes.c_int * 3)()
        _check(self._lib.hg2_shape_get_info(self._h, shape_id, out))
        return {"type": out[0], "layer": out[1], "closed": bool(out[2])}

    def shape_style(self, shape_id):
        out = _out(10)
        _check(self._lib.hg2_shape_get_style(self._h, shape_id, out))
        return {"fill": tuple(out[0:4]), "stroke": tuple(out[4:8]), "stroke_width": out[8], "opacity": out[9]}

    def set_shape_style(self, shape_id, fill=None, stroke=None, stroke_width=None, opacity=None):
        cur = self.shape_style(shape_id)
        vals = list(fill if fill is not None else cur["fill"]) + list(stroke if stroke is not None else cur["stroke"]) + [
            cur["stroke_width"] if stroke_width is None else stroke_width,
            cur["opacity"] if opacity is None else opacity,
        ]
        _check(self._lib.hg2_shape_set_style(self._h, shape_id, _floats(vals)))

    def shape_transform(self, shape_id, frame=None):
        """Returns [tx, ty, rotation, sx, sy]; animated value when frame is given."""
        out = _out(5)
        if frame is None:
            _check(self._lib.hg2_shape_get_transform(self._h, shape_id, out))
        else:
            _check(self._lib.hg2_shape_eval_transform(self._h, shape_id, float(frame), out))
        return list(out)

    def set_shape_transform(self, shape_id, values):
        _check(self._lib.hg2_shape_set_transform(self._h, shape_id, _floats(values)))

    def shape_points(self, shape_id):
        n = _check(self._lib.hg2_shape_get_points(self._h, shape_id, None, 0))
        out = _out(max(1, n * 2))
        self._lib.hg2_shape_get_points(self._h, shape_id, out, n)
        return [(out[2 * i], out[2 * i + 1]) for i in range(n)]

    def set_shape_points(self, shape_id, points):
        flat = [c for p in points for c in p]
        _check(self._lib.hg2_shape_set_points(self._h, shape_id, _floats(flat) if flat else None, len(points)))

    def set_shape_closed(self, shape_id, closed):
        _check(self._lib.hg2_shape_set_closed(self._h, shape_id, 1 if closed else 0))

    def set_shape_layer(self, shape_id, layer_id):
        _check(self._lib.hg2_shape_set_layer(self._h, shape_id, layer_id))

    def delete_shape(self, shape_id):
        _check(self._lib.hg2_shape_delete(self._h, shape_id))

    def move_shape(self, shape_id, delta):
        return bool(_check(self._lib.hg2_shape_move(self._h, shape_id, int(delta))))

    def duplicate_shape(self, shape_id):
        return _check(self._lib.hg2_shape_duplicate(self._h, shape_id))

    def hit_test(self, x, y, frame=0.0, tolerance=3.0):
        return _check(self._lib.hg2_hit_test(self._h, float(frame), float(x), float(y), float(tolerance)))

    def shape_bounds(self, shape_id, frame=0.0):
        out = _out(4)
        _check(self._lib.hg2_shape_bounds(self._h, float(frame), shape_id, out))
        return tuple(out)

    def render2d(self, width, height, frame=0.0, zoom=1.0, pan=(0.0, 0.0), onion=(0, 0), onion_step=1, buffer=None):
        buf = buffer if buffer is not None else (ctypes.c_uint8 * (width * height * 4))()
        view = _floats([zoom, pan[0], pan[1]])
        _check(self._lib.hg2_render(self._h, float(frame), ctypes.addressof(buf), width, height, view,
                                    int(onion[0]), int(onion[1]), int(onion_step)))
        return buf

    # ---- animation
    def timeline(self):
        out = _out(3)
        _check(self._lib.hg_time_get(self._h, out))
        return {"fps": out[0], "start": int(out[1]), "end": int(out[2])}

    def set_timeline(self, fps, start, end):
        _check(self._lib.hg_time_set(self._h, _floats([fps, start, end])))

    def set_key(self, kind, target, prop, frame, value, interp=INTERP_EASE):
        _check(self._lib.hg_key_set(self._h, kind, int(target), int(prop), float(frame), float(value), int(interp)))

    def delete_key(self, kind, target, frame, prop=-1):
        return _check(self._lib.hg_key_delete(self._h, kind, int(target), int(prop), float(frame)))

    def key_transform(self, kind, target, frame, interp=INTERP_EASE):
        return _check(self._lib.hg_key_transform(self._h, kind, int(target), float(frame), int(interp)))

    def key_frames(self, kind=TARGET_NODE, target=-1):
        n = _check(self._lib.hg_key_frames(self._h, kind, int(target), None, 0))
        out = _out(max(1, n))
        self._lib.hg_key_frames(self._h, kind, int(target), out, n)
        return list(out)[:n]

    def track_exists(self, kind, target, prop):
        return bool(_check(self._lib.hg_track_exists(self._h, kind, int(target), int(prop))))

    def track_count(self):
        return _check(self._lib.hg_track_count(self._h))

    def eval_property(self, kind, target, prop, frame):
        out = ctypes.c_float(0.0)
        _check(self._lib.hg_eval_property(self._h, kind, int(target), int(prop), float(frame), ctypes.byref(out)))
        return out.value

    def set_property(self, kind, target, prop, value):
        _check(self._lib.hg_set_property(self._h, kind, int(target), int(prop), float(value)))

    def render_sequence(self, directory, prefix="frame", width=960, height=540, raytrace=False, samples=4):
        rc = self._lib.hg_render_sequence(self._h, _enc(directory), _enc(prefix), int(width), int(height),
                                          1 if raytrace else 0, int(samples))
        if rc == -2:
            return None
        return _check(rc)
