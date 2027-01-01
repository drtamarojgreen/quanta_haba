#!/usr/bin/env python3
"""Editing a document of about a thousand pages: the context editor, LibreOffice Writer and GNOME Text Editor.
Every editor gets the same text and the same keys, in the middle of the document. Method, needs and options
are those of compare_text_editors.py; this also needs xclip.

  python3 bench/compare_edits.py --build src/c/build --tissdb ~/.quanta_haba/tissdb/bin/tissdb

Writes results/edits.json and results/edits.md.
"""
import argparse
import datetime
import json
import os
import platform
import shutil
import statistics
import subprocess
import sys
import tempfile
import time

import compare_text_editors as c
from make_text_docs import write

MEGABYTES = 3.9  # 1000 pages in LibreOffice Writer; the context editor divides it into about 1140
MARK = "pasted page"

PAGES = c.UNO[:c.UNO.index("t = time.perf_counter()")] + "print(doc.CurrentController.PageCount)\n"


def writer_pages(editor):
    r = subprocess.run(["/usr/bin/python3", "-c", PAGES, editor.pipe], capture_output=True, text=True, timeout=60)
    return int(r.stdout)


def measure(editor, screen, source, clip, limit):
    folder = tempfile.mkdtemp(prefix="haba-edits-")
    path = os.path.join(folder, "document.txt")
    shutil.copy(source, path)
    with open(path) as f:
        original = f.read()
    matches, others = original.lower().count(c.FROM), original.lower().count(c.TO)

    def saved():
        with open(path, errors="replace") as f:
            return f.read()

    def check(what, ok):
        if not ok:
            raise RuntimeError(f"wrong result: {what}")

    r = {}
    s = c.Session(editor, screen, path, limit)
    step = "visible"
    try:
        r["visible"] = s.visible()
        step = "loaded"
        r["loaded"] = s.settle(s.t0, quiet=1.5)
        r["memory"] = sum(c.memory(s.pids()).values())
        if editor.key == "writer":
            r["pages"] = writer_pages(editor)
        screen.fit(s.win)
        s.settle(time.perf_counter())
        editor.start(s)
        step = "find"
        editor.find(s)  # a phrase in the middle
        s.act("Right")
        s.settle(time.perf_counter())
        step = "typing"
        r["typing"] = s.typing()
        s.settle(time.perf_counter())
        step = "newline"
        r["newline"] = s.act("Return")
        subprocess.run(["xclip", "-display", screen.name, "-selection", "clipboard", clip], check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        s.settle(time.perf_counter())
        step = "paste"
        r["paste"] = s.act("Ctrl+v")
        s.settle(time.perf_counter())
        c.shot(s, "pasted")
        step = "undo_paste"
        r["undo_paste"] = s.act("Ctrl+z")
        s.settle(time.perf_counter())
        s.act("Ctrl+v")  # stays: the saved file shows that pasting and undoing worked
        s.settle(time.perf_counter())
        step = "replace"
        r["replace"] = editor.replace(s)
        s.settle(time.perf_counter())
        step = "save"
        r["save"] = editor.save(s)
        s.settle(time.perf_counter())
        text = saved()
        check("typing", "abcdefghij klmnop" in text)
        check(f"{text.count(MARK)} pasted pages", text.count(MARK) == 1)
        low = text.lower()
        check(f"replace all left {low.count(c.FROM)}", low.count(c.FROM) == 0 and low.count(c.TO) == matches + others)
        step = "undo_replace"
        screen.focus(s.win)
        r["undo_replace"] = s.act("Ctrl+z")
        s.settle(time.perf_counter())
        editor.save(s)
        s.settle(time.perf_counter())
        low = saved().lower()
        check(f"undo restored {low.count(c.FROM)} of {matches}", low.count(c.FROM) == matches and low.count(c.TO) == others)
        r["memory_after"] = sum(c.memory(s.pids()).values())
    except (c.Timeout, RuntimeError) as e:
        r["stopped"], r["error"] = step, str(e) or type(e).__name__
        print(f"    stopped in '{step}': {e}", flush=True)
        c.shot(s, "stopped")
    s.close()
    shutil.rmtree(folder, ignore_errors=True)
    return r


def combine(runs):
    out = {"runs": len(runs), "stopped": next((f"{r['stopped']}: {r['error']}" for r in runs if "stopped" in r), None)}
    for k in [k for k, _ in ROWS] + ["pages"]:
        v = [r[k] for r in runs if k in r]
        if v and k == "typing":
            out[k] = {m: round(statistics.median(x[m] for x in v), 1) for m in ("median", "p95", "max")}
        elif v:
            out[k] = round(statistics.median(v), 1)
            out[k + "_range"] = [round(min(v), 1), round(max(v), 1)]
    return out


ROWS = [("visible", "Open: first text on screen"), ("loaded", "Open: loaded and idle"),
        ("typing", "Type in the middle: key to screen, median (95%)"), ("newline", "Start a new line"),
        ("paste", "Paste a page of text"), ("undo_paste", "Undo the paste"), ("replace", "Replace a word everywhere"),
        ("undo_replace", "Undo the replacement"), ("save", "Save"), ("memory", "Memory after opening"),
        ("memory_after", "Memory after all edits")]


def markdown(res):
    d, editors = res["document"], res["editors"]
    out = [f"Measured {res['date']} on {res['system']['cpu']} ({res['system']['cpus']} hardware threads), Xvfb {c.WIDTH}×{c.HEIGHT}. "
           f"Medians of {res['runs']} runs, lower is better. The document: {d['bytes'] / 1e6:.1f} MB of text, {d['words']:,} words, "
           f"{d['matches']:,} matches replaced.\n",
           "| | " + " | ".join(f"{e['title']} {e['version']}".replace(" this repository", "") for e in editors.values()) + " |",
           "|---|" + "---:|" * len(editors)]
    for key, label in ROWS:
        row = []
        for e in editors:
            v = res["results"][e].get(key)
            row.append("–" if v is None else f"{v['median']:.0f} ms ({c.ms(v['p95'])})" if key == "typing"
                       else f"{v:.0f} MB" if key.startswith("memory") else c.ms(v))
        out.append(f"| {label} | " + " | ".join(row) + " |")
    return "\n".join(out) + "\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", default=os.path.join(c.ROOT, "src", "c", "build"))
    ap.add_argument("--tissdb", default=os.path.expanduser("~/.quanta_haba/tissdb/bin/tissdb"))
    ap.add_argument("--editors", default="haba,writer,gnome")
    ap.add_argument("--runs", type=int, default=5)
    ap.add_argument("--limit", type=int, default=300, help="seconds for one step")
    ap.add_argument("--out", default=os.path.join(c.ROOT, "bench", "results"))
    a = ap.parse_args()
    a.build = os.path.abspath(a.build)
    editors = {e.key: e(a) for e in (c.Haba, c.Writer, c.Gnome) if e.key in a.editors.split(",")}

    work = tempfile.mkdtemp(prefix="haba-edits-docs-")
    path, clip = os.path.join(work, "document.txt"), os.path.join(work, "clip.txt")
    write(path, int(MEGABYTES * 1000000))
    with open(path) as f:
        text = f.read()
    page = text[:text.rfind("\n\n", 0, 3300)]
    for word in (c.FROM, c.FROM.capitalize(), c.TO, c.TO.capitalize()):
        page = page.replace(word, "meadow")  # pasting does not change how much is replaced
    with open(clip, "w") as f:
        f.write(f"The {MARK} starts here.\n\n" + page)
    at = text.rfind("\n\n", 0, len(text) // 2) + 2
    text = text[:at] + f"The {c.FIND} was seen.\n\n" + text[at:]
    with open(path, "w") as f:
        f.write(text)

    with open("/proc/cpuinfo") as f:
        model = next((line.split(":")[1].strip() for line in f if line.startswith("model name")), "?")
    res = {"date": datetime.date.today().isoformat(), "runs": a.runs,
           "system": {"cpu": model, "cpus": os.cpu_count(), "os": platform.platform()},
           "document": {"bytes": len(text), "words": len(text.split()), "lines": text.count("\n"), "matches": text.lower().count(c.FROM)},
           "editors": {k: {"title": e.title, "version": e.version()} for k, e in editors.items()}, "results": {}}
    for k, e in editors.items():
        runs = []
        for i in range(a.runs):
            print(f"{k} run {i + 1}", flush=True)
            screen = c.Screen(90 + i % 9)
            try:
                runs.append(measure(e, screen, path, clip, a.limit))
            finally:
                screen.close()
        res["results"][k] = combine(runs)
        print("   ", json.dumps(res["results"][k]), flush=True)
    os.makedirs(a.out, exist_ok=True)
    with open(os.path.join(a.out, "edits.json"), "w") as f:
        json.dump(res, f, indent=1)
    with open(os.path.join(a.out, "edits.md"), "w") as f:
        f.write(markdown(res))
    shutil.rmtree(work, ignore_errors=True)
    print(markdown(res))


if __name__ == "__main__":
    sys.exit(main())
