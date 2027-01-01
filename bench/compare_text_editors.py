#!/usr/bin/env python3
"""Compares the context editor with other editors on large text documents, from the outside: real key
events go in (XTest), and what comes back is measured on the screen (X Damage) and in /proc.

  python3 bench/compare_text_editors.py --build src/c/build --tissdb ~/.quanta_haba/tissdb/bin/tissdb

Needs Xvfb, a Python with python-xlib, and whichever of these editors should take part:
  writer   LibreOffice Writer (the maintained successor of OpenOffice.org), with python3-uno for /usr/bin/python3
  gnome    GNOME Text Editor
  emacs    GNU Emacs (--emacs /path/to/emacs), with visual-line-mode and flyspell-mode

Every editor gets a new home folder, a 1320x840 window on its own virtual display and the same files. See
docs/large_document_comparison.md for what is measured and the results.
"""
import argparse
import datetime
import json
import os
import platform
import shutil
import signal
import statistics
import subprocess
import sys
import tempfile
import time

from Xlib import X, XK, display
from Xlib.ext import damage, xtest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
WIDTH, HEIGHT = 1320, 840
TICK = os.sysconf("SC_CLK_TCK")
FIND, FROM, TO = "quicksilver lighthouse", "garden", "greenhouse"


class Timeout(Exception):
    pass


# ------------------------------------------------------------------ processes
def tree(pid):
    children = {}
    for d in os.listdir("/proc"):
        if d.isdigit():
            try:
                with open(f"/proc/{d}/stat") as f:
                    children.setdefault(int(f.read().rsplit(")", 1)[1].split()[1]), []).append(int(d))
            except OSError:
                pass
    out, todo = [], [pid]
    while todo:
        p = todo.pop()
        out.append(p)
        todo += children.get(p, [])
    return out


def name(pid):
    try:
        with open(f"/proc/{pid}/comm") as f:
            return f.read().strip()
    except OSError:
        return ""


def cpu(pids):
    total = 0
    for p in pids:
        try:
            with open(f"/proc/{p}/stat") as f:
                v = f.read().rsplit(")", 1)[1].split()
                total += int(v[11]) + int(v[12])
        except OSError:
            pass
    return total


def memory(pids):
    """Proportional memory in MiB by program."""
    out = {}
    for p in pids:
        try:
            with open(f"/proc/{p}/smaps_rollup") as f:
                kb = sum(int(line.split()[1]) for line in f if line.startswith("Pss:"))
            out[name(p)] = round(out.get(name(p), 0) + kb / 1024.0, 1)
        except OSError:
            pass
    return out


# ------------------------------------------------------------------ screen and keyboard
class Screen:
    def __init__(self, number):
        self.name = f":{number}"
        self.server = subprocess.Popen(["Xvfb", self.name, "-screen", "0", f"{WIDTH}x{HEIGHT}x24", "-nolisten", "tcp"],
                                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for _ in range(100):
            try:
                self.d = display.Display(self.name)
                break
            except Exception:
                time.sleep(0.05)
        self.root = self.d.screen().root
        self.d.damage_query_version()
        self.damage = self.root.damage_create(damage.DamageReportRawRectangles)
        self.d.sync()

    def close(self):
        self.d.close()
        self.server.terminate()
        self.server.wait()

    def window(self):
        """The largest visible window."""
        best = None
        for w in self.root.query_tree().children:
            try:
                g, a = w.get_geometry(), w.get_attributes()
            except Exception:
                continue
            if a.map_state == X.IsViewable and g.width > 300 and g.height > 200 and (best is None or g.width * g.height > best[1]):
                best = (w, g.width * g.height)
        return best[0] if best else None

    def fit(self, w):
        w.configure(x=0, y=0, width=WIDTH, height=HEIGHT, border_width=0)
        self.focus(w)

    def focus(self, w):
        w.set_input_focus(X.RevertToParent, X.CurrentTime)
        self.d.sync()

    def has_text(self):
        """Dark text on light ground in the middle of the window."""
        img = self.root.get_image(380, 330, 420, 220, X.ZPixmap, 0xFFFFFF).data
        green = img[1::4]
        dark = sum(1 for v in green[::3] if v < 140)
        light = sum(1 for v in green[::3] if v > 220)
        return dark * 3 > 1500 and light > len(green) / 3 * 0.6

    def drain(self):
        """True when something was drawn since the last call. Blinking carets (Writer's) do not count."""
        changed = False
        while self.d.pending_events():
            e = self.d.next_event()
            changed = changed or (hasattr(e, "area") and e.area.width > 4)
        return changed

    def key(self, combo):
        *mods, k = combo.split("+") if combo != "+" else ["+"]
        code = self.d.keysym_to_keycode(XK.string_to_keysym(k))
        if k in "<>%!":
            code, shift = {"<": ("comma", 1), ">": ("period", 1), "%": ("5", 1), "!": ("1", 1)}[k]
            code, mods = self.d.keysym_to_keycode(XK.string_to_keysym(code)), mods + ["Shift_L"] * shift
        mods = [self.d.keysym_to_keycode(XK.string_to_keysym({"Ctrl": "Control_L", "Alt": "Alt_L", "Shift": "Shift_L"}.get(m, m))) for m in mods]
        for m in mods:
            xtest.fake_input(self.d, X.KeyPress, m)
        xtest.fake_input(self.d, X.KeyPress, code)
        xtest.fake_input(self.d, X.KeyRelease, code)
        for m in reversed(mods):
            xtest.fake_input(self.d, X.KeyRelease, m)
        self.d.sync()

    def type(self, text):
        for c in text:
            self.key("space" if c == " " else c)
            time.sleep(0.03)

    def click(self, x, y):
        xtest.fake_input(self.d, X.MotionNotify, x=x, y=y)
        xtest.fake_input(self.d, X.ButtonPress, 1)
        xtest.fake_input(self.d, X.ButtonRelease, 1)
        self.d.sync()


class Session:
    """One editor with one document."""

    def __init__(self, editor, screen, path, limit):
        self.e, self.s, self.path, self.limit = editor, screen, path, limit
        self.home = tempfile.mkdtemp(prefix="haba-compare-")
        env = {k: v for k, v in os.environ.items() if not k.startswith(("WAYLAND", "QUANTA", "GTK", "XDG", "SAL_", "GDK"))}
        env.update(HOME=self.home, DISPLAY=screen.name, NO_AT_BRIDGE="1", LANG="en_US.UTF-8", XDG_CONFIG_HOME=self.home + "/.config",
                   XDG_DATA_HOME=self.home + "/.local/share", XDG_CACHE_HOME=self.home + "/.cache", XDG_RUNTIME_DIR=self.home + "/run")
        os.makedirs(self.home + "/run", mode=0o700)
        for v in ("3.0", "4.0"):  # a blinking caret would look like a reaction
            os.makedirs(f"{self.home}/.config/gtk-{v}")
            with open(f"{self.home}/.config/gtk-{v}/settings.ini", "w") as f:
                f.write("[Settings]\ngtk-cursor-blink=0\ngtk-enable-animations=0\n")
        env.update(editor.env(self.home))
        screen.drain()
        self.t0 = time.perf_counter()
        self.p = subprocess.Popen(editor.command(self.home, path), env=env, cwd=self.home, stdout=subprocess.DEVNULL,
                                  stderr=subprocess.DEVNULL, start_new_session=True)

    def pids(self):
        return tree(self.p.pid)

    def visible(self):
        fitted = None
        while True:
            if time.perf_counter() - self.t0 > self.limit:
                raise Timeout("no text")
            if self.p.poll() is not None:
                raise RuntimeError(f"{self.e.title} ended")
            w = self.s.window()
            if w is not None:
                if fitted != w.id:
                    self.s.fit(w)
                    fitted = w.id
                if self.s.has_text():
                    self.win = w
                    return (time.perf_counter() - self.t0) * 1000
            time.sleep(0.005)

    def settle(self, since, quiet=1.0, limit=None):
        """Milliseconds from `since` until the program last did something - it used the CPU (more than 5%)
        or drew - before a pause of `quiet` seconds."""
        limit = limit or self.limit
        if self.background:
            return self.drawn(since, quiet)
        pids, n = self.pids(), 0
        samples = [(time.perf_counter(), cpu(pids))]
        last_draw = since
        while True:
            time.sleep(0.01)
            n += 1
            if n % 50 == 0:
                pids = self.pids()
            now = time.perf_counter()
            if self.s.drain():
                last_draw = now
            samples.append((now, cpu(pids)))
            first = next((i for i, (t, _) in enumerate(samples) if t >= now - quiet), 0)
            if now - samples[0][0] > quiet and samples[-1][1] - samples[first][1] <= quiet * TICK * 0.05 and now - last_draw > quiet:
                break
            if now - since > limit:
                raise Timeout("still busy")
        total = samples[-1][1]
        busy = next((t for t, c in reversed(samples) if total - c > quiet * TICK * 0.05), since)
        return (max(busy, last_draw) - since) * 1000

    background = False  # still busy with something (spelling) when the time was up: the CPU says nothing then

    def drawn(self, since, quiet):
        """The same by drawing alone."""
        last, quiet = None, min(quiet, 0.3)
        while True:
            time.sleep(0.002)
            now = time.perf_counter()
            if self.s.drain():
                last = now
            if now - (last or since) > (quiet if last else 1.5):
                return ((last or now) - since) * 1000
            if now - since > 30:
                raise Timeout("drawing all the time")

    # An action is over at the first pause of 0.3 s; what idle timers do later (Emacs redraws after half a
    # second, Haba stores the page) is not part of it.
    def act(self, *keys, quiet=0.3, limit=None):
        self.s.drain()
        since = time.perf_counter()
        for k in keys:
            self.s.key(k)
        return self.settle(since, quiet, limit)

    def typing(self, count=40):
        """Key press to the last repaint it causes, one key at a time."""
        out = []
        for i in range(count):
            time.sleep(0.12)
            self.s.drain()
            t = time.perf_counter()
            self.s.key("abcdefghij klmnop"[i % 17].replace(" ", "space"))
            last = None
            while True:
                now = time.perf_counter()
                if self.s.drain():
                    last = time.perf_counter()
                if last and now - last > 0.08:
                    break
                if now - t > 20:
                    raise Timeout("typing")
                time.sleep(0.0003)
            out.append((last - t) * 1000)
        out.sort()
        return {"median": out[len(out) // 2], "p95": out[int(len(out) * 0.95)], "max": out[-1]}

    def close(self):
        for p in self.pids():
            try:
                os.kill(p, signal.SIGKILL)
            except OSError:
                pass
        self.p.wait()
        time.sleep(0.3)
        shutil.rmtree(self.home, ignore_errors=True)


# ------------------------------------------------------------------ editors
def shot(s, what):
    """For checking the benchmark itself: screenshots in $HABA_COMPARE_SHOTS."""
    if os.environ.get("HABA_COMPARE_SHOTS"):
        subprocess.run(["import", "-display", s.s.name, "-window", "root", f"{os.environ['HABA_COMPARE_SHOTS']}/{s.e.key}_{what}.png"])


class Haba:
    key, title = "haba", "Haba context editor"

    def __init__(self, a):
        self.a = a

    def version(self):
        return "this repository"

    def env(self, home):
        return {"QUANTA_HABA_TISSDB": os.path.abspath(self.a.tissdb)}

    def command(self, home, path):
        return [os.path.join(self.a.build, "gui_editor"), "--context", path]

    def start(self, s):
        s.s.click(500, 300)
        s.act("Ctrl+Home")

    def end(self, s):
        return s.act("Ctrl+End")

    def home(self, s):
        return s.act("Ctrl+Home")

    def find(self, s):
        s.s.key("Ctrl+f")
        time.sleep(0.3)
        s.s.type(FIND)
        s.settle(time.perf_counter())
        ms = s.act("Return")
        shot(s, "find")
        s.s.key("Escape")
        return ms

    def replace(self, s):
        s.s.key("Ctrl+h")
        time.sleep(0.3)
        s.s.key("Ctrl+a")
        s.s.type(FROM)
        s.s.click(240, 114)
        s.s.type(TO)
        s.settle(time.perf_counter())
        s.s.drain()
        since = time.perf_counter()
        s.s.click(523, 114)
        ms = s.settle(since, 0.3)
        s.s.key("Escape")
        return ms

    def save(self, s):
        return s.act("Ctrl+s")


class Gnome:
    key, title = "gnome", "GNOME Text Editor"

    def __init__(self, a):
        pass

    def version(self):
        return subprocess.run(["/usr/bin/gnome-text-editor", "--version"], capture_output=True, text=True).stdout.split("(")[0].split()[-1]

    def env(self, home):
        folder = home + "/.config/glib-2.0/settings"
        os.makedirs(folder)
        with open(folder + "/keyfile", "w") as f:
            f.write("[org/gnome/TextEditor]\nspellcheck=true\n")
        return {"GSETTINGS_BACKEND": "keyfile"}

    def command(self, home, path):
        return ["dbus-run-session", "--", "/usr/bin/gnome-text-editor", "--standalone", path]

    def start(self, s):
        s.s.click(500, 400)
        s.act("Ctrl+Home")

    end, home, save = Haba.end, Haba.home, Haba.save

    def find(self, s):
        s.s.key("Ctrl+f")
        time.sleep(0.4)
        s.s.type(FIND)
        s.settle(time.perf_counter())
        ms = s.act("Return")
        shot(s, "find")
        s.s.key("Escape")
        time.sleep(0.3)
        return ms

    def replace(self, s):
        s.s.key("Ctrl+h")
        time.sleep(0.5)
        s.s.key("Ctrl+a")
        s.s.type(FROM)
        s.s.key("Tab")
        time.sleep(0.2)
        s.s.type(TO)
        s.settle(time.perf_counter())
        shot(s, "replace")
        s.s.drain()
        since = time.perf_counter()
        s.s.click(*self.REPLACE_ALL)
        ms = s.settle(since, 0.3)
        s.s.key("Escape")
        time.sleep(0.3)
        return ms

    REPLACE_ALL = (1254, 103)


class Emacs:
    key, title = "emacs", "GNU Emacs"

    def __init__(self, a):
        self.a = a

    def version(self):
        return subprocess.run([self.a.emacs, "--version"], capture_output=True, text=True).stdout.split("\n")[0].split()[-1]

    def env(self, home):
        return {}

    def command(self, home, path):
        setup = ("(progn (blink-cursor-mode -1) (setq native-comp-jit-compilation nil inhibit-startup-screen t large-file-warning-threshold nil ispell-program-name \"hunspell\""
                 " ispell-dictionary \"en_US\" make-backup-files nil) (add-hook 'text-mode-hook 'visual-line-mode)"
                 " (add-hook 'text-mode-hook 'flyspell-mode))")
        return [self.a.emacs, "-Q", "--eval", setup, path]

    def start(self, s):
        s.s.click(500, 400)
        s.act("Alt+<")

    def end(self, s):
        return s.act("Alt+>")

    def home(self, s):
        return s.act("Alt+<")

    def find(self, s):
        s.s.key("Ctrl+s")
        time.sleep(0.2)
        s.s.type(FIND[:-1])
        s.settle(time.perf_counter())
        ms = s.act(FIND[-1])  # searches while typing
        shot(s, "find")
        s.s.key("Return")
        return ms

    def replace(self, s):
        s.act("Alt+<")
        s.s.key("Alt+%")
        time.sleep(0.2)
        s.s.type(FROM)
        s.s.key("Return")
        s.s.type(TO)
        s.s.key("Return")
        s.settle(time.perf_counter())
        return s.act("!")

    def save(self, s):
        s.s.key("Ctrl+x")
        time.sleep(0.1)
        return s.act("Ctrl+s")


UNO = r'''
import sys, time, uno
from com.sun.star.beans import PropertyValue
ctx = uno.getComponentContext()
resolver = ctx.ServiceManager.createInstanceWithContext("com.sun.star.bridge.UnoUrlResolver", ctx)
remote = resolver.resolve("uno:pipe,name=%s;urp;StarOffice.ComponentContext" % sys.argv[1])
desktop = remote.ServiceManager.createInstanceWithContext("com.sun.star.frame.Desktop", remote)
doc = desktop.CurrentComponent
t = time.perf_counter()
if sys.argv[2] == "replace":
    d = doc.createReplaceDescriptor()
    d.SearchString, d.ReplaceString = sys.argv[3:5]
    n = doc.replaceAll(d)
elif sys.argv[2] == "find":
    d = doc.createSearchDescriptor()
    d.SearchString = sys.argv[3]
    n = doc.findFirst(d)
    doc.CurrentController.select(n)
    n = int(n is not None)
else:
    doc.store()
    n = 1
print(n, (time.perf_counter() - t) * 1000)
'''


class Writer:
    """Typing and moving with real keys; find, replace all and save through LibreOffice's own API, which
    leaves out its dialogs (an advantage for Writer, if anything)."""
    key, title = "writer", "LibreOffice Writer"

    def __init__(self, a):
        pass

    def version(self):
        return subprocess.run(["/usr/bin/soffice", "--version"], capture_output=True, text=True).stdout.split()[1]

    def env(self, home):
        return {"SAL_USE_VCLPLUGIN": "gtk3"}

    def command(self, home, path):
        self.pipe = "haba" + os.path.basename(home)[-6:].replace("_", "x")
        return ["/usr/bin/soffice", f"-env:UserInstallation=file://{home}/profile", "--norestore", "--nologo", "--nofirststartwizard", "--writer",
                f"--accept=pipe,name={self.pipe};urp;", path]

    def start(self, s):
        s.s.click(640, 500)
        s.act("Ctrl+Home")

    end, home = Haba.end, Haba.home

    def api(self, s, *args):
        s.s.drain()
        env = {k: v for k, v in os.environ.items() if k != "PYTHONHOME"}
        p = subprocess.Popen(["/usr/bin/python3", "-c", UNO, self.pipe, *args], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env)
        try:
            out, err = p.communicate(timeout=s.limit)
        except subprocess.TimeoutExpired:
            p.kill()
            raise Timeout("still busy")
        if p.returncode:
            raise RuntimeError(err.strip()[-300:])
        n, ms = out.split()
        if args[0] != "store" and int(n) == 0:
            raise RuntimeError("nothing found")
        return float(ms) + s.settle(time.perf_counter(), 0.3)  # and until it has shown the result

    def find(self, s):
        return self.api(s, "find", FIND)

    def replace(self, s):
        return self.api(s, "replace", FROM, TO)

    def save(self, s):
        return self.api(s, "store")


# ------------------------------------------------------------------ measuring
def measure(editor, screen, source, expected, limit):
    path = os.path.join(tempfile.mkdtemp(prefix="haba-compare-doc-"), "document.txt")
    shutil.copy(source, path)
    r = {}
    s = Session(editor, screen, path, limit)
    stage = "visible"
    try:
        r["visible"] = s.visible()
        stage = "loaded"
        try:
            r["loaded"] = s.settle(s.t0, quiet=1.5, limit=2 * limit)
        except Timeout:
            s.background = r["background"] = True
            print(f"    still busy {2 * limit} s after the start", flush=True)
        r["memory"] = memory(s.pids())
        screen.fit(s.win)
        s.settle(time.perf_counter())
        editor.start(s)
        stage = "typing_start"
        r["typing_start"] = s.typing()
        s.settle(time.perf_counter())
        stage = "end"
        r["end"] = editor.end(s)
        stage = "typing_end"
        r["typing_end"] = s.typing()
        s.settle(time.perf_counter())
        stage = "find"
        editor.home(s)
        r["find"] = editor.find(s)
        shot(s, "found")
        s.settle(time.perf_counter())
        stage = "replace"
        if s.background:
            raise Timeout("not measured while busy")
        r["replace"] = editor.replace(s)
        s.settle(time.perf_counter())
        r["memory_after"] = memory(s.pids())
        stage = "save"
        r["save"] = editor.save(s)
        s.settle(time.perf_counter())
        with open(path, errors="replace") as f:
            text = f.read().lower()
        r["verified"] = text.count(FROM) == 0 and text.count(TO) == expected
        if not r["verified"]:
            print(f"    ! saved file: {text.count(FROM)} '{FROM}', {text.count(TO)} '{TO}' (expected 0, {expected})", flush=True)
    except Timeout as e:
        r["stopped"] = stage
        r["memory_stopped"] = memory(s.pids())
        print(f"    stopped in '{stage}' after {limit} s: {e}", flush=True)
    except RuntimeError as e:
        r["stopped"] = stage
        r["error"] = str(e)
        print(f"    failed in '{stage}': {e}", flush=True)
    shot(s, os.path.basename(source))
    s.close()
    shutil.rmtree(os.path.dirname(path), ignore_errors=True)
    return r


def combine(runs):
    """Medians of the runs; memory of the programs added up, with TissDB apart."""
    out = {}
    for k in ("visible", "loaded", "end", "find", "replace", "save"):
        v = [r[k] for r in runs if k in r]
        if v:
            out[k] = round(statistics.median(v), 1)
    for k in ("typing_start", "typing_end"):
        v = [r[k] for r in runs if k in r]
        if v:
            out[k] = {m: round(statistics.median(x[m] for x in v), 1) for m in ("median", "p95", "max")}
    for k in ("memory", "memory_after", "memory_stopped"):
        v = [r[k] for r in runs if k in r]
        if v:
            out[k] = round(statistics.median(sum(x.values()) for x in v), 1)
            out[k + "_tissdb"] = round(statistics.median(x.get("tissdb", 0) for x in v), 1)
    out["background"] = any(r.get("background") for r in runs)
    out["runs"] = len(runs)
    out["verified"] = all(r.get("verified") for r in runs)
    out["stopped"] = next((r["stopped"] for r in runs if "stopped" in r), None)
    return out


def ms(v):
    return f"{v / 1000:.1f} s" if v >= 1000 else f"{v:.0f} ms"


ROWS = [("visible", "Start until the first text is on screen"), ("loaded", "Start until the document is loaded and the program idle"),
        ("typing_start", "Typing on page 1: key to screen, median (95%)"), ("end", "Jump to the end"),
        ("typing_end", "Typing at the end: key to screen, median (95%)"), ("find", "Find a phrase near the end"),
        ("replace", "Replace all"), ("save", "Save"), ("memory", "Memory after loading"), ("memory_after", "Memory after replace all")]


def markdown(res):
    s, out = res["system"], []
    out.append(f"Measured {res['date']} on {s['cpu']} ({s['cpus']} hardware threads), {s['os']}, Xvfb {WIDTH}×{HEIGHT}. "
               f"Medians of {res['runs']} runs (one for documents over 20 MB), lower is better. An editor was stopped when one step took longer than {res['limit']} s. \"Not measured\": "
               f"the editor was still checking the document {2 * res['limit']} s after its start.\n")
    editors = list(res["editors"])
    for doc, info in res["documents"].items():
        out.append(f"### {info['bytes'] / 1e6:.0f} MB ({info['lines']:,} lines, {info['matches']:,} matches replaced)\n")
        out.append("| | " + " | ".join(f"{res['editors'][e]['title']} {res['editors'][e]['version']}".replace(" this repository", "") for e in editors) + " |")
        out.append("|---|" + "---:|" * len(editors))
        for key, label in ROWS:
            row = []
            for e in editors:
                r = res["results"].get(doc, {}).get(e)
                if not r:
                    row.append("–")
                elif key not in r and key == r["stopped"] and key.startswith("typing"):
                    row.append("no reaction in 20 s")
                elif key not in r:
                    if key == "loaded" and r["background"]:
                        row.append(f"> {2 * res['limit']} s")
                    elif r["background"]:
                        row.append("not measured")
                    else:
                        row.append(f"> {res['limit']} s" if r["stopped"] == key else "–")
                elif key.startswith("typing"):
                    row.append(f"{r[key]['median']:.0f} ms ({ms(r[key]['p95'])})")
                elif key.startswith("memory"):
                    t = r.get(key + "_tissdb", 0)
                    row.append(f"{r[key]:.0f} MB" + (f" (editor {r[key] - t:.0f} + TissDB {t:.0f})" if t else ""))
                else:
                    row.append(ms(r[key]))
            out.append(f"| {label} | " + " | ".join(row) + " |")
        out.append("")
    return "\n".join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", default=os.path.join(ROOT, "src", "c", "build"))
    ap.add_argument("--tissdb", default=os.path.expanduser("~/.quanta_haba/tissdb/bin/tissdb"))
    ap.add_argument("--emacs", default=shutil.which("emacs") or "")
    ap.add_argument("--sizes", default="1,10,50", help="megabytes")
    ap.add_argument("--editors", default="haba,writer,gnome,emacs")
    ap.add_argument("--runs", type=int, default=3, help="of each editor (one for documents over 20 MB)")
    ap.add_argument("--limit", type=int, default=300, help="seconds for one step")
    ap.add_argument("--new", action="store_true", help="forget the results in --out instead of updating them")
    ap.add_argument("--out", default=os.path.join(ROOT, "bench", "results"))
    a = ap.parse_args()
    a.build = os.path.abspath(a.build)
    editors = {c.key: c(a) for c in (Haba, Writer, Gnome, Emacs)}
    editors = {k: editors[k] for k in a.editors.split(",") if k in editors and not (k == "emacs" and not a.emacs)}
    with open("/proc/cpuinfo") as f:
        model = next((line.split(":")[1].strip() for line in f if line.startswith("model name")), "?")
    res = {"date": datetime.date.today().isoformat(), "runs": a.runs, "limit": a.limit, "documents": {}, "results": {},
           "system": {"cpu": model, "cpus": os.cpu_count(), "os": platform.platform()},
           "editors": {k: {"title": e.title, "version": e.version()} for k, e in editors.items()}}
    previous = os.path.join(a.out, "text_editors.json")
    if os.path.exists(previous) and not a.new:  # results of other editors and sizes are kept
        with open(previous) as f:
            old = json.load(f)
        res["editors"] = {**old["editors"], **res["editors"]}
        res["documents"], res["results"] = old["documents"], old["results"]
    docs = tempfile.mkdtemp(prefix="haba-compare-docs-")
    subprocess.run([sys.executable, os.path.join(ROOT, "bench", "make_text_docs.py"), docs, *a.sizes.split(",")], check=True)
    number = 90
    for size in a.sizes.split(","):
        path = os.path.join(docs, f"text_{size}mb.txt")
        with open(path) as f:
            text = f.read()
        at = text.rfind("\n\n", 0, int(len(text) * 0.95)) + 2  # the phrase to find
        text = text[:at] + f"The {FIND} was seen.\n\n" + text[at:]
        with open(path, "w") as f:
            f.write(text)
        low = text.lower()
        doc = f"{size}mb"
        res["documents"][doc] = {"bytes": len(text), "lines": text.count("\n"), "matches": low.count(FROM)}
        res["results"].setdefault(doc, {})
        for k, e in editors.items():
            runs = []
            for i in range(a.runs if float(size) <= 20 else 1):
                print(f"{doc} {k} run {i + 1}", flush=True)
                number = 90 + (number - 89) % 9
                screen = Screen(number)
                try:
                    runs.append(measure(e, screen, path, low.count(FROM) + low.count(TO), a.limit))
                finally:
                    screen.close()
                if "stopped" in runs[-1]:
                    break
            res["results"][doc][k] = combine(runs)
            print("   ", json.dumps(res["results"][doc][k]), flush=True)
            os.makedirs(a.out, exist_ok=True)
            with open(os.path.join(a.out, "text_editors.json"), "w") as f:
                json.dump(res, f, indent=1)
            with open(os.path.join(a.out, "text_editors.md"), "w") as f:
                f.write(markdown(res))
    shutil.rmtree(docs, ignore_errors=True)
    print(markdown(res))


if __name__ == "__main__":
    main()
