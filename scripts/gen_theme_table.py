#!/usr/bin/env python3
"""Regenerates src/c/app/ThemeTable.inc from src/p/themes.py so both editors share one palette.

Run after editing THEMES in src/p/themes.py:  python3 scripts/gen_theme_table.py
(tests/c/test_app.cpp fails if the two drift apart).
"""
import ast
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main():
    src = open(os.path.join(ROOT, "src", "p", "themes.py"), encoding="utf-8").read()
    themes = next(n.value for n in ast.parse(src).body
                  if isinstance(n, ast.Assign) and getattr(n.targets[0], "id", "") == "THEMES")
    order, data = [], {}
    for k, v in zip(themes.keys, themes.values):
        d = {}
        for kk, vv in zip(v.keys, v.values):
            d[kk.value] = vv.args[0].value if isinstance(vv, ast.Call) else vv.value
        order.append(k.value)
        data[k.value] = d
    roles = [r for r in data[order[0]] if r != "name"]
    lines = []
    for key in order:
        d = data[key]
        entries = ", ".join(f'{{"{r}", 0x{d[r][1:]}}}' for r in roles)
        lines.append(f'    {{"{key}", "{d["name"]}", {{{entries}}}}},')
    out = ("// ThemeTable.inc - GENERATED from src/p/themes.py by scripts/gen_theme_table.py (do not edit).\n"
           "// {key, English display name, {role, 0xRRGGBB}...}\n" + "\n".join(lines) + "\n")
    with open(os.path.join(ROOT, "src", "c", "app", "ThemeTable.inc"), "w", encoding="utf-8") as f:
        f.write(out)
    print(f"{len(order)} themes, {len(roles)} roles")


if __name__ == "__main__":
    main()
