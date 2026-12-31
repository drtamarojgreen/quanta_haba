#!/usr/bin/env python3
"""
i18n_extract.py - collects translatable strings and checks the locale catalogs.

Strings are the first argument of tr("...") / N_("...") calls in the Python editor
(src/p/*.py, parsed with the ast module) and of tr(...) / T(...) / N_(...) calls with
string-literal arguments in the C++ editor (src/c/app, src/c/editor). Both editors share
the catalogs in src/p/locales/.

Usage:
  python3 scripts/i18n_extract.py            # list all message ids
  python3 scripts/i18n_extract.py --check    # report missing/obsolete/bad entries per catalog (exit 1 on problems)
  python3 scripts/i18n_extract.py --update   # add missing ids (empty value) and drop obsolete ones
"""
import ast
import codecs
import json
import os
import re
import string
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "src", "p")
CPP_DIRS = [os.path.join(ROOT, "src", "c", "app"), os.path.join(ROOT, "src", "c", "editor")]
# tr("..."), T("..."), N_("..."), incl. adjacent literals "a" "b"; also the message()/promptText()
# helpers whose title/label parameters are English source text.
_CPP_LITERALS = r'((?:"(?:[^"\\\n]|\\.)*"\s*)+)'
_CPP_CALL = re.compile(r'\b(?:tr|T|N_)\(\s*' + _CPP_LITERALS + r'\s*[),]')
_CPP_TITLE = re.compile(r'\b(?:message|activeGraphics|git)\(\s*[\w>\-().]*\s*,?\s*' + _CPP_LITERALS + r'\s*,')
_CPP_PROMPT = re.compile(r'\bpromptText\([^,]+,\s*' + _CPP_LITERALS + r'\s*,\s*' + _CPP_LITERALS)
_CPP_MENU = re.compile(r'\bm\.(?:item|radio|cascade)\([^"]*?' + _CPP_LITERALS)
_CPP_FILTER = re.compile(r'\{\s*' + _CPP_LITERALS + r'\s*,\s*L"')


def _cpp_unescape(literals):
    parts = re.findall(r'"((?:[^"\\]|\\.)*)"', literals)
    raw = "".join(parts)
    # C++ \uXXXX and escapes -> text (source files are UTF-8).
    return codecs.decode(raw.encode("utf-8").decode("unicode_escape").encode("latin-1"), "utf-8")


def extract_cpp(dirs=None):
    ids = {}
    for d in dirs or CPP_DIRS:
        for base, _, files in os.walk(d):
            for name in sorted(files):
                if not name.endswith((".cpp", ".h")):
                    continue
                path = os.path.join(base, name)
                with open(path, encoding="utf-8") as f:
                    text = f.read()
                for rx in (_CPP_CALL, _CPP_TITLE, _CPP_MENU, _CPP_FILTER):
                    for m in rx.finditer(text):
                        msg = _cpp_unescape(m.group(1))
                        if msg and re.search(r"[A-Za-z]", msg):
                            ids.setdefault(msg, f"{os.path.relpath(path, ROOT)}:{text.count(chr(10), 0, m.start()) + 1}")
                for m in _CPP_PROMPT.finditer(text):
                    for g in (1, 2):
                        msg = _cpp_unescape(m.group(g))
                        if msg:
                            ids.setdefault(msg, f"{os.path.relpath(path, ROOT)}:{text.count(chr(10), 0, m.start()) + 1}")
    return ids
LOCALES = os.path.join(SRC, "locales")


def extract(src_dir=SRC):
    ids = {}
    for name in sorted(os.listdir(src_dir)):
        if not name.endswith(".py") or name.startswith("test_"):
            continue
        path = os.path.join(src_dir, name)
        with open(path, encoding="utf-8") as f:
            tree = ast.parse(f.read(), path)
        for node in ast.walk(tree):
            if (isinstance(node, ast.Call) and isinstance(node.func, ast.Name) and node.func.id in ("tr", "N_")
                    and node.args and isinstance(node.args[0], ast.Constant) and isinstance(node.args[0].value, str)):
                ids.setdefault(node.args[0].value, f"{name}:{node.lineno}")
    return ids


def placeholders(text):
    try:
        return sorted({f for _, f, _, _ in string.Formatter().parse(text) if f})
    except ValueError:
        return None  # malformed braces


def check_catalog(code, ids):
    path = os.path.join(LOCALES, f"{code}.json")
    with open(path, encoding="utf-8") as f:
        catalog = json.load(f)
    entries = {k: v for k, v in catalog.items() if not k.startswith("@")}
    missing = [k for k in ids if not entries.get(k)]
    obsolete = [k for k in entries if k not in ids]
    bad = [k for k, v in entries.items() if v and k in ids and placeholders(k) != placeholders(v)]
    return catalog, missing, obsolete, bad


def extract_all():
    ids = extract()
    for k, v in extract_cpp().items():
        ids.setdefault(k, v)
    return ids


def main(argv):
    ids = extract_all()
    codes = sorted(f[:-5] for f in os.listdir(LOCALES) if f.endswith(".json"))
    if "--check" in argv:
        problems = 0
        for code in codes:
            _, missing, obsolete, bad = check_catalog(code, ids)
            print(f"{code}: {len(ids) - len(missing)}/{len(ids)} translated, {len(obsolete)} obsolete, {len(bad)} placeholder errors")
            for k in missing:
                print(f"  missing: {k!r} ({ids[k]})")
            for k in bad:
                print(f"  placeholder mismatch: {k!r}")
            problems += len(missing) + len(bad)
        return 1 if problems else 0
    if "--update" in argv:
        for code in codes:
            catalog, missing, obsolete, _ = check_catalog(code, ids)
            for k in obsolete:
                catalog.pop(k, None)
            for k in missing:
                catalog.setdefault(k, "")
            path = os.path.join(LOCALES, f"{code}.json")
            with open(path, "w", encoding="utf-8") as f:
                json.dump(catalog, f, ensure_ascii=False, indent=1, sort_keys=False)
                f.write("\n")
            print(f"{code}: +{len(missing)} -{len(obsolete)}")
        return 0
    for k, where in ids.items():
        print(f"{where}\t{k!r}")
    print(f"{len(ids)} message ids", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
