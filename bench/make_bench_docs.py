#!/usr/bin/env python3
"""Generates the documents used by the editor benchmarks (same files for both editors).

  mesh_<n>k.habab   3D: one ico sphere (5k triangles) subdivided 0..3 times (5k / 20k / 82k / 328k)
  canvas_800.habab  2D: 1280x720 canvas with 800 seeded rectangles / ellipses / polylines on 4 layers
  pres_<n>.haba     presentation: the demo document with its content repeated to n styled lines (8 / 128 / 2000)
"""
import math
import os
import random
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
sys.path.insert(0, os.path.join(ROOT, "src", "p"))
import habagfx as hg  # noqa: E402


def mesh_docs(out):
    names = []
    for level in range(4):
        doc = hg.Document.new(hg.DOC_3D)
        node = doc.add_primitive(hg.PRIM_ICOSPHERE, 4, "Sphere")
        for _ in range(level):
            doc.subdivide(node)
        doc.frame_camera()
        tris = doc.mesh_stats(node)[1]
        name = f"mesh_{round(tris / 1000)}k.habab"
        doc.save(os.path.join(out, name))
        names.append((name, tris))
    return names


def canvas_doc(out, count=800):
    rnd = random.Random(1234)
    doc = hg.Document.new(hg.DOC_2D)
    doc.set_canvas(1280, 720)
    layers = doc.layer_ids() or [doc.add_layer("Layer 1")]
    while len(layers) < 4:
        layers.append(doc.add_layer(f"Layer {len(layers) + 1}"))
    for i in range(count):
        kind = (hg.SHAPE_RECT, hg.SHAPE_ELLIPSE, hg.SHAPE_POLYLINE)[i % 3]
        x, y = rnd.uniform(0, 1200), rnd.uniform(0, 660)
        w, h = rnd.uniform(10, 120), rnd.uniform(10, 90)
        if kind == hg.SHAPE_POLYLINE:
            pts = [(x + k * w / 8, y + h / 2 * math.sin(k)) for k in range(9)]
        else:
            pts = [(x, y), (x + w, y + h)]
        fill = (rnd.random(), rnd.random(), rnd.random(), 1.0)
        doc.add_shape(kind, pts, fill=fill, stroke=(0.1, 0.1, 0.1, 1.0), stroke_width=2.0, opacity=0.9,
                      layer=layers[i % len(layers)])
    name = f"canvas_{count}.habab"
    doc.save(os.path.join(out, name))
    return name


def presentation_doc(out, lines):
    with open(os.path.join(ROOT, "demo.haba"), encoding="utf-8") as f:
        demo = f.read()
    content = demo.split("<content_layer>")[1].split("</content_layer>")[0].strip("\n").splitlines()
    containers = demo.split("<containers>")[1].split("</containers>")[0].strip("\n").splitlines()
    styles = demo.split("<styles>")[1].split("</styles>")[0].strip("\n").splitlines()
    reps = max(1, round(lines / len(content)))
    body = (
        "<content_layer>\n" + "\n".join(content * reps) + "\n</content_layer>\n"
        "<presentation_layer>\n    <containers>\n" + "\n".join(containers * reps) + "\n    </containers>\n"
        "    <styles>\n" + "\n".join(styles * reps) + "\n    </styles>\n</presentation_layer>\n"
        + demo[demo.index("<script_layer>"):]
    )
    name = f"pres_{len(content) * reps}.haba"
    with open(os.path.join(out, name), "w", encoding="utf-8") as f:
        f.write(body)
    return name, len(content) * reps


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "bench", "docs")
    os.makedirs(out, exist_ok=True)
    for name, tris in mesh_docs(out):
        print(f"{name}: {tris} triangles")
    print(canvas_doc(out))
    for lines in (1, 125, 2000):  # 1 -> the shipped demo document once
        name, n = presentation_doc(out, lines)
        print(f"{name}: {n} content lines")


if __name__ == "__main__":
    main()
