/* habagfx_c.h - C ABI for the QuantaHaba graphics engine (libhabagfx).
 *
 * Conventions
 *  - Every function taking HgDoc* tolerates NULL and fails with a negative result.
 *  - Ints: >= 0 success / ids / counts, < 0 error (see hg_last_error()).
 *  - Ids are positive; 0 means "none".
 *  - Calls on one document must be serialized by the caller. Use hg_doc_clone()
 *    to hand an independent copy to a worker thread (meshes are copy-on-write).
 *  - Long-running calls (render/raytrace/sequence) do not hold any Python lock
 *    when invoked through ctypes, and honour hg_job_cancel().
 */
#ifndef HABAGFX_C_H
#define HABAGFX_C_H

#include <stdint.h>

#if defined(_WIN32)
#define HG_API __declspec(dllexport)
#else
#define HG_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct HgDoc HgDoc;

/* Document types */
enum { HG_DOC_2D = 1, HG_DOC_3D = 2, HG_DOC_ANIM2D = 3, HG_DOC_ANIM3D = 4 };
/* Primitives */
enum { HG_PRIM_CUBE = 0, HG_PRIM_PLANE, HG_PRIM_UVSPHERE, HG_PRIM_ICOSPHERE, HG_PRIM_CYLINDER, HG_PRIM_CONE, HG_PRIM_TORUS };
/* Shading modes & render flags */
enum { HG_SHADE_SOLID = 0, HG_SHADE_LIT = 1, HG_SHADE_NORMALS = 2 };
enum { HG_FLAG_WIREFRAME = 1, HG_FLAG_GRID = 2 };
/* Brushes & sculpt flags */
enum { HG_BRUSH_DRAW = 0, HG_BRUSH_INFLATE, HG_BRUSH_SMOOTH, HG_BRUSH_FLATTEN, HG_BRUSH_PINCH, HG_BRUSH_GRAB, HG_BRUSH_CREASE };
enum { HG_SCULPT_INVERT = 1, HG_SCULPT_SYMMETRY_X = 2 };
/* 2D shapes */
enum { HG_SHAPE_RECT = 0, HG_SHAPE_ELLIPSE, HG_SHAPE_LINE, HG_SHAPE_POLYLINE, HG_SHAPE_POLYGON };
/* Animation target kinds & interpolation (property ids: see Animation.h) */
enum { HG_TARGET_NODE = 0, HG_TARGET_CAMERA = 1, HG_TARGET_SHAPE = 2 };
enum { HG_INTERP_STEP = 0, HG_INTERP_LINEAR, HG_INTERP_EASE, HG_INTERP_SMOOTH };

/* ---- library ---- */
HG_API const char* hg_version(void);
HG_API int hg_thread_count(void);
HG_API void hg_set_thread_count(int threads);
HG_API const char* hg_last_error(void);

/* ---- documents ---- */
HG_API HgDoc* hg_doc_new(int type);
HG_API HgDoc* hg_doc_load(const char* path);
HG_API HgDoc* hg_doc_clone(HgDoc* doc);
HG_API void hg_doc_free(HgDoc* doc);
HG_API int hg_doc_save(HgDoc* doc, const char* path);
HG_API int hg_doc_type(HgDoc* doc);
HG_API int hg_file_type(const char* path);
HG_API int hg_doc_info_json(HgDoc* doc, char* buf, int len); /* returns required length */
HG_API int hg_doc_set_meta(HgDoc* doc, const char* key, const char* value);
HG_API int hg_undo_push(HgDoc* doc);
HG_API int hg_undo(HgDoc* doc);
HG_API int hg_redo(HgDoc* doc);

/* ---- jobs (progress/cancel for long calls on this document) ---- */
HG_API void hg_job_cancel(HgDoc* doc);
HG_API void hg_job_reset(HgDoc* doc);
HG_API void hg_job_progress(HgDoc* doc, int* done, int* total);

/* ---- 3D nodes & meshes ---- */
HG_API int hg3_add_primitive(HgDoc* doc, int primitive, int detail, const char* name);
HG_API int hg3_node_count(HgDoc* doc);
HG_API int hg3_node_id_at(HgDoc* doc, int index);
HG_API int hg3_node_get_name(HgDoc* doc, int id, char* buf, int len);
HG_API int hg3_node_set_name(HgDoc* doc, int id, const char* name);
HG_API int hg3_node_get_transform(HgDoc* doc, int id, float out[9]);      /* t3 r3(deg) s3, rest pose */
HG_API int hg3_node_eval_transform(HgDoc* doc, int id, float frame, float out[9]); /* animated */
HG_API int hg3_node_set_transform(HgDoc* doc, int id, const float in[9]);
HG_API int hg3_node_get_material(HgDoc* doc, int id, float out[7]);       /* r g b a rough metal emission */
HG_API int hg3_node_set_material(HgDoc* doc, int id, const float in[7]);
HG_API int hg3_node_get_visible(HgDoc* doc, int id);
HG_API int hg3_node_set_visible(HgDoc* doc, int id, int visible);
HG_API int hg3_node_delete(HgDoc* doc, int id);
HG_API int hg3_node_duplicate(HgDoc* doc, int id);
HG_API int hg3_mesh_stats(HgDoc* doc, int id, int* vertices, int* triangles);
HG_API int hg3_subdivide(HgDoc* doc, int id);
HG_API int hg3_smooth(HgDoc* doc, int id, int iterations, float factor);
HG_API int hg3_export_obj(HgDoc* doc, const char* path, int id /* 0 = all visible */);
HG_API int hg3_import_obj(HgDoc* doc, const char* path, const char* name);

/* ---- camera & lights ---- */
HG_API int hg3_camera_get(HgDoc* doc, float out[10]); /* pos3 target3 up3 fov */
HG_API int hg3_camera_set(HgDoc* doc, const float in[10]);
HG_API void hg3_camera_orbit(HgDoc* doc, float yawDeg, float pitchDeg);
HG_API void hg3_camera_pan(HgDoc* doc, float dx, float dy);
HG_API void hg3_camera_dolly(HgDoc* doc, float factor);
HG_API void hg3_camera_frame(HgDoc* doc, int id /* 0 = all */);
HG_API int hg3_light_count(HgDoc* doc);
HG_API int hg3_light_get(HgDoc* doc, int index, float out[8]); /* type color3 intensity vec3 */
HG_API int hg3_light_set(HgDoc* doc, int index, const float in[8]);

/* ---- 3D rendering, picking, sculpting ---- */
HG_API int hg3_render(HgDoc* doc, float frame, uint8_t* rgba, int w, int h, int mode, int flags, int selected);
/* Same as hg3_render with several selected nodes; selected[0] is the active one (count may be 0). */
HG_API int hg3_render_sel(HgDoc* doc, float frame, uint8_t* rgba, int w, int h, int mode, int flags, const int* selected,
                          int count);
HG_API int hg3_raytrace(HgDoc* doc, float frame, uint8_t* rgba, int w, int h, int samples, int maxDepth, int aoSamples,
                        int groundPlane);
HG_API int hg3_pick(HgDoc* doc, float frame, float x, float y, int w, int h, int onlyNode, float out[7]);
HG_API int hg3_project(HgDoc* doc, float frame, const float p[3], int w, int h, float out[2]);
HG_API int hg3_sculpt(HgDoc* doc, float frame, int id, int brush, const float center[3], const float normal[3],
                      const float grab[3], float radius, float strength, int flags);

/* ---- 2D canvas ---- */
HG_API int hg2_canvas_get(HgDoc* doc, float out[6]); /* w h bg_r bg_g bg_b bg_a */
HG_API int hg2_canvas_set(HgDoc* doc, const float in[6]);
HG_API int hg2_layer_add(HgDoc* doc, const char* name);
HG_API int hg2_layer_count(HgDoc* doc);
HG_API int hg2_layer_id_at(HgDoc* doc, int index);
HG_API int hg2_layer_get_name(HgDoc* doc, int id, char* buf, int len);
HG_API int hg2_layer_set_name(HgDoc* doc, int id, const char* name);
HG_API int hg2_layer_get_props(HgDoc* doc, int id, float out[3]); /* visible locked opacity */
HG_API int hg2_layer_set_props(HgDoc* doc, int id, const float in[3]);
HG_API int hg2_layer_delete(HgDoc* doc, int id);
HG_API int hg2_shape_add(HgDoc* doc, int layer, int type, const float* pts, int npts, const float style[10]);
HG_API int hg2_shape_count(HgDoc* doc);
HG_API int hg2_shape_id_at(HgDoc* doc, int index); /* paint order */
HG_API int hg2_shape_get_info(HgDoc* doc, int id, int out[3]); /* type layer closed */
HG_API int hg2_shape_get_style(HgDoc* doc, int id, float out[10]); /* fill4 stroke4 width opacity */
HG_API int hg2_shape_set_style(HgDoc* doc, int id, const float in[10]);
HG_API int hg2_shape_get_transform(HgDoc* doc, int id, float out[5]); /* tx ty rot sx sy */
HG_API int hg2_shape_eval_transform(HgDoc* doc, int id, float frame, float out[5]);
HG_API int hg2_shape_set_transform(HgDoc* doc, int id, const float in[5]);
HG_API int hg2_shape_get_points(HgDoc* doc, int id, float* out, int maxPoints); /* returns point count */
HG_API int hg2_shape_set_points(HgDoc* doc, int id, const float* pts, int npts);
HG_API int hg2_shape_set_closed(HgDoc* doc, int id, int closed);
HG_API int hg2_shape_set_layer(HgDoc* doc, int id, int layer);
HG_API int hg2_shape_delete(HgDoc* doc, int id);
HG_API int hg2_shape_move(HgDoc* doc, int id, int delta);
HG_API int hg2_shape_duplicate(HgDoc* doc, int id);
HG_API int hg2_hit_test(HgDoc* doc, float frame, float x, float y, float tolerance);
HG_API int hg2_shape_bounds(HgDoc* doc, float frame, int id, float out[4]);
HG_API int hg2_render(HgDoc* doc, float frame, uint8_t* rgba, int w, int h, const float view[3], int onionBefore,
                      int onionAfter, int onionStep);

/* ---- animation ---- */
HG_API int hg_time_get(HgDoc* doc, float out[3]); /* fps start end */
HG_API int hg_time_set(HgDoc* doc, const float in[3]);
HG_API int hg_key_set(HgDoc* doc, int kind, int target, int prop, float frame, float value, int interp);
HG_API int hg_key_delete(HgDoc* doc, int kind, int target, int prop /* -1 = all */, float frame);
HG_API int hg_key_transform(HgDoc* doc, int kind, int target, float frame, int interp);
HG_API int hg_key_frames(HgDoc* doc, int kind, int target /* -1 = any */, float* out, int maxFrames);
HG_API int hg_track_exists(HgDoc* doc, int kind, int target, int prop);
HG_API int hg_track_count(HgDoc* doc);
HG_API int hg_eval_property(HgDoc* doc, int kind, int target, int prop, float frame, float* out);
HG_API int hg_set_property(HgDoc* doc, int kind, int target, int prop, float value);

/* ---- output ---- */
HG_API int hg_write_png(const char* path, const uint8_t* rgba, int w, int h);
/* Packs RGBA into a binary PPM (P6) image for UI toolkits. Returns bytes written,
 * or the required size when out is NULL / too small. */
HG_API int hg_rgba_to_ppm(const uint8_t* rgba, int w, int h, uint8_t* out, int outLen);
HG_API int hg_render_sequence(HgDoc* doc, const char* dir, const char* prefix, int w, int h, int raytrace, int samples);

#ifdef __cplusplus
}
#endif
#endif /* HABAGFX_C_H */
