#!/usr/bin/env python3
"""coverage_summary.py - Markdown summary of scripts/coverage.sh results.

Usage: coverage_summary.py OUT_DIR
Reads OUT_DIR/cpp-<suite>.json (gcovr JSON, one per test suite), OUT_DIR/combined-cpp.json and
OUT_DIR/python.json (coverage.py) and prints per-suite, per-area and lowest-coverage tables.
"""
import json
import os
import sys

SUITES = [("unit", "C++ unit tests (CTest)"), ("bdd", "BDD scenarios"), ("sdd", "SDD cards"),
          ("python", "Python tests, through the engine library")]
# Areas of src/c, most specific first.
AREAS = [("src/c/editor/native/", "native editor views (X11/Cocoa UI)"), ("src/c/editor/", "editor logic"),
         ("src/c/graphics/", "graphics engine"), ("src/c/app/", "editor core (app)"), ("src/c/ui/platform/", "toolkit backends"),
         ("src/c/ui/", "toolkit widgets"), ("src/c/parser/", "parser"), ("src/c/core/", "core"),
         ("src/c/network/", "network (OAuth)"), ("src/c/export/", "HTML export"),
         ("src/c/sorrel/", "Sorrel CLI"), ("src/c/", "other")]


def pct(hit, total):
    return "—" if not total else f"{100.0 * hit / total:.1f}%"


def cell(hit, total):
    return f"{pct(hit, total)} ({hit}/{total})"


def load_gcovr(path):
    """{file: {"lines": {n: count}, "branches": [hit, total], "functions": {name: count}}}"""
    with open(path, encoding="utf-8") as f:
        data = json.load(f)
    files = {}
    for entry in data.get("files", []):
        name = entry["file"].replace("\\", "/")
        rec = files.setdefault(name, {"lines": {}, "branches": {}, "functions": {}})
        for line in entry.get("lines", []):
            if line.get("gcovr/noncode"):
                continue
            n = line["line_number"]
            rec["lines"][n] = max(rec["lines"].get(n, 0), line.get("count", 0))
            for i, b in enumerate(line.get("branches", [])):
                key = (n, i)
                rec["branches"][key] = max(rec["branches"].get(key, 0), b.get("count", 0))
        for fn in entry.get("functions", []):
            key = fn.get("demangled_name") or fn.get("name")
            rec["functions"][key] = max(rec["functions"].get(key, 0), fn.get("execution_count", 0))
    return files


def totals(files, prefix="src/c/", exclude=()):
    t = {"lh": 0, "lt": 0, "bh": 0, "bt": 0, "fh": 0, "ft": 0}
    for name, rec in files.items():
        if not name.startswith(prefix) or any(name.startswith(e) for e in exclude):
            continue
        t["lt"] += len(rec["lines"])
        t["lh"] += sum(1 for c in rec["lines"].values() if c > 0)
        t["bt"] += len(rec["branches"])
        t["bh"] += sum(1 for c in rec["branches"].values() if c > 0)
        t["ft"] += len(rec["functions"])
        t["fh"] += sum(1 for c in rec["functions"].values() if c > 0)
    return t


def area_of(name):
    for prefix, _ in AREAS:
        if name.startswith(prefix):
            return prefix
    return None


def cpp_section(out):
    suites = {}
    for key, _ in SUITES:
        path = os.path.join(out, f"cpp-{key}.json")
        if os.path.exists(path):
            suites[key] = load_gcovr(path)
    combined_path = os.path.join(out, "combined-cpp.json")
    if not suites or not os.path.exists(combined_path):
        return ["C++: not measured (run without --skip-cpp)."]
    combined = load_gcovr(combined_path)
    # Every suite is reported against the same files: the union of all compiled sources.
    universe = set(combined)
    for files in suites.values():
        for name in universe - set(files):
            files[name] = {"lines": {n: 0 for n in combined[name]["lines"]},
                           "branches": {k: 0 for k in combined[name]["branches"]},
                           "functions": {k: 0 for k in combined[name]["functions"]}}

    lines = ["## C++ (`src/c`, gcov)", "",
             f"{len(universe)} instrumented source files (Linux build: the Win32 and Cocoa sources are not compiled here).", "",
             "| Suite | Lines | Functions | Branches |", "|---|---:|---:|---:|"]
    for key, title in SUITES:
        if key in suites:
            t = totals(suites[key])
            lines.append(f"| {title} | {cell(t['lh'], t['lt'])} | {cell(t['fh'], t['ft'])} | {cell(t['bh'], t['bt'])} |")
    t = totals(combined)
    lines.append(f"| **All suites combined** | **{cell(t['lh'], t['lt'])}** | **{cell(t['fh'], t['ft'])}** | "
                 f"**{cell(t['bh'], t['bt'])}** |")

    lines += ["", "### Line coverage by area", "",
              "| Area | Files | " + " | ".join(k for k, _ in SUITES if k in suites) + " | Combined |",
              "|---|---:|" + "---:|" * (len(suites) + 1)]
    for prefix, title in AREAS:
        names = [n for n in universe if area_of(n) == prefix]
        if not names:
            continue
        row = [f"{title} (`{prefix[6:] or '.'}`)", str(len(names))]
        for key, _ in SUITES:
            if key in suites:
                sub = {n: suites[key][n] for n in names}
                tt = totals(sub)
                row.append(pct(tt["lh"], tt["lt"]))
        tt = totals({n: combined[n] for n in names})
        row.append(f"**{cell(tt['lh'], tt['lt'])}**")
        lines.append("| " + " | ".join(row) + " |")

    ranked = []
    for name in universe:
        tt = totals({name: combined[name]})
        if tt["lt"] >= 40:
            ranked.append((tt["lh"] / tt["lt"], tt["lt"] - tt["lh"], name, tt))
    ranked.sort()
    lines += ["", "### Least covered C++ files (40+ lines, combined)", "", "| File | Lines | Uncovered lines |", "|---|---:|---:|"]
    for ratio, missed, name, tt in ranked[:12]:
        lines.append(f"| `{name[6:]}` | {cell(tt['lh'], tt['lt'])} | {missed} |")
    return lines


def python_section(out):
    path = os.path.join(out, "python.json")
    if not os.path.exists(path):
        return ["Python: not measured (run without --skip-python)."]
    with open(path, encoding="utf-8") as f:
        data = json.load(f)
    t = data["totals"]
    lines = ["## Python (`src/p`, coverage.py)", "",
             "| | Statements | Branches |", "|---|---:|---:|",
             f"| **All modules** | **{cell(t['covered_lines'], t['num_statements'])}** | "
             f"**{cell(t.get('covered_branches', 0), t.get('num_branches', 0))}** |", "",
             "| Module | Statements | Branches | Missing lines |", "|---|---:|---:|---:|"]
    rows = []
    for name, rec in data["files"].items():
        s = rec["summary"]
        short = os.path.relpath(name, os.path.join(os.path.dirname(out.rstrip("/")), "..")) if os.path.isabs(name) else name
        short = short.replace("\\", "/")
        if "src/p/" in short:
            short = short[short.index("src/p/") + 6:]
        rows.append((s["num_statements"] and s["covered_lines"] / s["num_statements"], short, s))
    for _, short, s in sorted(rows, key=lambda r: (-r[2]["num_statements"], r[1])):
        if s["num_statements"] == 0:
            continue
        lines.append(f"| `{short}` | {cell(s['covered_lines'], s['num_statements'])} | "
                     f"{cell(s.get('covered_branches', 0), s.get('num_branches', 0))} | {s['missing_lines']} |")
    return lines


def main():
    if len(sys.argv) != 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    out = sys.argv[1]
    print("# Test coverage\n")
    print("\n".join(cpp_section(out)))
    print()
    print("\n".join(python_section(out)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
