#!/usr/bin/env python3
"""Benchmarks the C++ editor against the Python editor and writes JSON + Markdown tables.

Both editors use the same engine build (libhabagfx from --build), the same documents
(bench/make_bench_docs.py) and the same viewport size. Needs an X display (Linux).

  python3 bench/run_editor_benchmarks.py --build src/c/build --python /path/to/venv/bin/python

--build    CMake build dir with gui_editor, editor_bench (`cmake --build . --target editor_bench`)
           and libhabagfx.so
--python   interpreter for the Python editor (needs tkinter + the src/p/pyproject.toml packages)
"""
import argparse
import datetime
import json
import os
import platform
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))


def sh(args, **kw):
    return subprocess.run(args, capture_output=True, text=True, **kw)


def system_info(python):
    cpu = "unknown"
    try:
        with open("/proc/cpuinfo") as f:
            m = re.search(r"model name\s*:\s*(.+)", f.read())
            cpu = m.group(1).strip() if m else cpu
    except OSError:
        pass
    py = sh([python, "-c", "import sys, tkinter; print(sys.version.split()[0], tkinter.TkVersion)"]).stdout.split()
    return {"cpu": cpu, "cpus": os.cpu_count(), "os": platform.platform(), "python": py[0] if py else "?",
            "tk": py[1] if len(py) > 1 else "?", "display": os.environ.get("DISPLAY", "")}


# ---------------------------------------------------------------- start-up and memory
def visible_windows():
    r = sh(["xdotool", "search", "--onlyvisible", "--name", ""])
    return set(r.stdout.split()) if r.returncode == 0 else set()


def proc_memory(pid):
    vals = {}
    with open(f"/proc/{pid}/status") as f:
        for line in f:
            if line.startswith(("VmRSS:", "VmHWM:")):
                vals[line.split(":")[0]] = int(line.split()[1]) / 1024.0  # MiB
    return vals


def startup(cmd, env, runs, settle=2.0):
    times, rss, hwm = [], [], []
    for _ in range(runs):
        home = tempfile.mkdtemp(prefix="haba-bench-home-")
        e = dict(env, HOME=home)
        # Tk does not set _NET_WM_PID, so wait for any new visible top-level window (one app at a time).
        before = visible_windows()
        t0 = time.perf_counter()
        p = subprocess.Popen(cmd, env=e, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, cwd=home)
        try:
            while not (visible_windows() - before):
                if p.poll() is not None:
                    raise RuntimeError(f"{cmd[0]} exited with {p.returncode}")
                if time.perf_counter() - t0 > 60:
                    raise RuntimeError(f"{cmd[0]}: no window after 60 s")
                time.sleep(0.005)
            times.append((time.perf_counter() - t0) * 1000.0)
            time.sleep(settle)  # idle after the first frames
            m = proc_memory(p.pid)
            rss.append(m.get("VmRSS", 0))
            hwm.append(m.get("VmHWM", 0))
        finally:
            p.terminate()
            try:
                p.wait(5)
            except subprocess.TimeoutExpired:
                p.kill()
            shutil.rmtree(home, ignore_errors=True)
    return {"window_ms": round(statistics.median(times), 1), "rss_mib": round(statistics.median(rss), 1),
            "peak_rss_mib": round(statistics.median(hwm), 1), "runs": runs}


# ---------------------------------------------------------------- engine parity (same library)
def raytrace_parity(build, python, doc, env):
    out = os.path.join(tempfile.gettempdir(), "haba-bench-rt.png")
    args = ["--width", "640", "--height", "360", "--samples", "8"]
    t0 = time.perf_counter()
    r = sh([os.path.join(build, "habab-tool"), "render", doc, out, "--raytrace"] + args)
    cpp = (time.perf_counter() - t0) * 1000.0
    if r.returncode != 0:
        cpp = None
    code = ("import sys, time; sys.path.insert(0, %r); import habagfx as hg; t0 = time.perf_counter(); "
            "d = hg.Document.load(%r); d.raytrace(640, 360, samples=8); print((time.perf_counter() - t0) * 1000)"
            % (os.path.join(ROOT, "src", "p"), doc))
    r = sh([python, "-c", code], env=env)
    py = float(r.stdout.strip()) if r.returncode == 0 and r.stdout.strip() else None
    return {"cpp_ms": round(cpp, 1) if cpp else None, "python_ms": round(py, 1) if py else None}


# ---------------------------------------------------------------- report
def ratio(py, cpp):
    return f"{py / cpp:.1f}×" if py and cpp else "–"


def ms(v):
    if v is None:
        return "–"
    return f"{v:,.0f} ms" if v >= 100 else f"{v:.1f} ms"


def markdown(res):
    c, p = res["cpp"], res["python"]
    L = []
    s = res["system"]
    L.append(f"Measured {res['date']} on {s['cpu']} ({s['cpus']} hardware threads), {s['os']}, "
             f"Python {s['python']} / Tk {s['tk']}, engine `{c['engine']}` ({c['threads']} threads), "
             f"viewport {c['viewport'][0]}×{c['viewport'][1]} in both editors. Medians; lower is better.")
    L.append("")
    L.append("**Start-up and memory** (launch → window visible; resident memory after 2 s idle)")
    L.append("")
    L.append("| Document | C++ start | Python start | Ratio | C++ RSS | Python RSS |")
    L.append("|---|---:|---:|---:|---:|---:|")
    for name, v in res["startup"].items():
        L.append(f"| {name} | {ms(v['cpp']['window_ms'])} | {ms(v['python']['window_ms'])} | "
                 f"{ratio(v['python']['window_ms'], v['cpp']['window_ms'])} | {v['cpp']['rss_mib']:.0f} MiB | "
                 f"{v['python']['rss_mib']:.0f} MiB |")
    L.append("")
    L.append("**3D viewport** (per input event, including engine render and display)")
    L.append("")
    L.append("| Mesh | Orbit C++ | Orbit Python | Ratio | Sculpt C++ | Sculpt Python | Ratio | Redraw C++ | Redraw Python | Ratio |")
    L.append("|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|")
    for name in sorted(c["mesh"], key=lambda n: c["mesh"][n]["triangles"]):
        a, b = c["mesh"][name], p["mesh"].get(name)
        if not b:
            continue
        row = [f"{a['triangles']:,} triangles"]
        for k in ("orbit", "sculpt", "redraw"):
            row += [ms(a[k]["median_ms"]), ms(b[k]["median_ms"]), ratio(b[k]["median_ms"], a[k]["median_ms"])]
        L.append("| " + " | ".join(row) + " |")
    L.append("")
    L.append(f"**2D canvas** ({c['canvas']['shapes']} shapes, per input event)")
    L.append("")
    L.append("| Action | C++ | Python | Ratio |")
    L.append("|---|---:|---:|---:|")
    for k, label in (("pan", "Pan (Shift+drag)"), ("zoom", "Wheel zoom")):
        a, b = c["canvas"][k]["median_ms"], p["canvas"][k]["median_ms"]
        L.append(f"| {label} | {ms(a)} | {ms(b)} | {ratio(b, a)} |")
    L.append("")
    L.append("**Presentation editor** (live WYSIWYG preview)")
    L.append("")
    L.append("| Document | Preview rebuild C++ | Python | Ratio | Keystroke→screen C++ | Python | Ratio |")
    L.append("|---|---:|---:|---:|---:|---:|---:|")
    for name in sorted(c["presentation"], key=lambda n: c["presentation"][n]["content_lines"]):
        a, b = c["presentation"][name], p["presentation"].get(name, {})
        lines = a["content_lines"]
        if "preview_rebuild" in b:
            L.append(f"| {lines} styled lines | {ms(a['preview_rebuild']['median_ms'])} | "
                     f"{ms(b['preview_rebuild']['median_ms'])} | {ratio(b['preview_rebuild']['median_ms'], a['preview_rebuild']['median_ms'])} | "
                     f"{ms(a['keystroke_with_preview']['median_ms'])} | {ms(b['keystroke']['median_ms'])} | "
                     f"{ratio(b['keystroke']['median_ms'], a['keystroke_with_preview']['median_ms'])} |")
        else:
            L.append(f"| {lines} styled lines | {ms(a['preview_rebuild']['median_ms'])} | not run ({b.get('skipped', '')}) | – | "
                     f"{ms(a['keystroke_with_preview']['median_ms'])} | not run | – |")
    L.append("")
    rt = res.get("raytrace")
    if rt:
        L.append(f"**Engine parity:** ray-traced 640×360 render, 8 samples/pixel, of the 82k-triangle mesh "
                 f"(same library, called from each language): C++ (`habab-tool`, incl. process start) {ms(rt['cpp_ms'])}, "
                 f"Python (ctypes, in-process) {ms(rt['python_ms'])}.")
    return "\n".join(L) + "\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", required=True)
    ap.add_argument("--python", default=sys.executable)
    ap.add_argument("--docs", default=os.path.join(tempfile.gettempdir(), "haba-bench-docs"))
    ap.add_argument("--runs", type=int, default=5, help="start-up repetitions")
    ap.add_argument("--out", default=os.path.join(ROOT, "bench", "results"))
    args = ap.parse_args()
    build = os.path.abspath(args.build)
    lib = os.path.join(build, "libhabagfx.so")
    env = dict(os.environ, HABAGFX_LIB=lib, QUANTA_HABA_TISSDB="unused")  # set: the editor does not offer to install TissDB
    for f in ("gui_editor", "editor_bench", "habab-tool", "libhabagfx.so"):
        if not os.path.exists(os.path.join(build, f)):
            sys.exit(f"{build}/{f} missing (cmake --build {build} --target gui_editor editor_bench habab-tool habagfx)")
    if not shutil.which("xdotool"):
        sys.exit("xdotool is needed for the start-up measurements")

    print("generating documents ...", flush=True)
    subprocess.run([args.python, os.path.join(ROOT, "bench", "make_bench_docs.py"), args.docs], env=env, check=True,
                   stdout=subprocess.DEVNULL)
    res = {"date": datetime.date.today().isoformat(), "system": system_info(args.python)}
    print("C++ editor (in-process) ...", flush=True)
    res["cpp"] = json.loads(subprocess.run([os.path.join(build, "editor_bench"), args.docs], capture_output=True, text=True,
                                           check=True).stdout)
    print("Python editor (in-process) ...", flush=True)
    home = tempfile.mkdtemp(prefix="haba-bench-home-")
    res["python"] = json.loads(subprocess.run([args.python, os.path.join(ROOT, "bench", "bench_python_editor.py"), args.docs],
                                              capture_output=True, text=True, check=True, env=dict(env, HOME=home)).stdout)
    shutil.rmtree(home, ignore_errors=True)
    print("start-up and memory ...", flush=True)
    res["startup"] = {}
    for doc in ("pres_7.haba", "mesh_82k.habab"):
        path = os.path.join(args.docs, doc)
        label = "demo presentation (.haba)" if doc.startswith("pres") else "3D model, 82k triangles (.habab)"
        res["startup"][label] = {
            "cpp": startup([os.path.join(build, "gui_editor"), path], env, args.runs),
            "python": startup([args.python, os.path.join(ROOT, "src", "p", "editor.py"), path], env, args.runs),
        }
    print("engine parity ...", flush=True)
    res["raytrace"] = raytrace_parity(build, args.python, os.path.join(args.docs, "mesh_82k.habab"), env)
    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, "latest.json"), "w") as f:
        json.dump(res, f, indent=1)
    md = markdown(res)
    with open(os.path.join(args.out, "latest.md"), "w") as f:
        f.write(md)
    print(md)


if __name__ == "__main__":
    main()
