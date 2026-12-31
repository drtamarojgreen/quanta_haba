"""
script_runner.py - runs the script layer of a .haba document (Tools ▸ Run Script, cli_runner).

The JavaScript runs in a JavaScript runtime found on the PATH (Node.js, Bun or Deno; set
QUANTA_HABA_JS to choose one) instead of a browser, so the Python editor needs no browser
driver or extra Python package. A small prelude gives the script what it typically uses in a page:
``window``, a minimal ``document`` whose body holds the content layer, ``alert`` and timers.
Console output (including output from timers) and an uncaught error are collected and turned into
tasks: the error becomes an "error" task and every TODO/FIXME line a "todo" task.
"""
import json
import os
import re
import shutil
import subprocess
import tempfile

try:
    from .haba_parser import HabaParser
    from .i18n import tr
except ImportError:
    from haba_parser import HabaParser
    from i18n import tr

RUNTIMES = ("node", "nodejs", "bun", "deno")  # searched in this order
TIMEOUT_SECONDS = 10
_RESULT_MARK = "\u0001HABA_SCRIPT_RESULT\u0001"

# Runs the script with indirect eval (global scope, syntax errors are caught too) and prints one
# marked JSON line with the console output and the first uncaught error when the runtime exits.
_PRELUDE = r"""
const __haba = { logs: [], error: null, done: false };
const __habaOut = console.log.bind(console);
const __habaFmt = (a) => typeof a === 'string' ? a : (() => { try { const s = JSON.stringify(a); return s === undefined ? String(a) : s; } catch (e) { return String(a); } })();
for (const level of ['log', 'info', 'warn', 'error', 'debug']) {
  console[level] = (...args) => { __haba.logs.push(args.map(__habaFmt).join(' ')); };
}
const __habaError = (e) => {
  if (__haba.error) return;
  __haba.error = (e && typeof e === 'object')
    ? { name: String(e.name || 'Error'), message: String(e.message || e), stack: String(e.stack || '') }
    : { name: 'Error', message: String(e), stack: '' };
};
const __habaEmit = () => {
  if (__haba.done) return;
  __haba.done = true;
  __habaOut(MARK + JSON.stringify({ logs: __haba.logs, error: __haba.error }));
};
globalThis.window = globalThis;
const __habaBody = { innerHTML: CONTENT, textContent: CONTENT, children: [], appendChild(c) { this.children.push(c); return c; } };
globalThis.document = {
  title: 'Haba Script Execution', body: __habaBody,
  getElementById: () => null, querySelector: () => null, querySelectorAll: () => [],
  createElement: (tag) => ({ tagName: String(tag).toUpperCase(), style: {}, children: [], textContent: '', innerHTML: '',
                             setAttribute() {}, appendChild(c) { this.children.push(c); return c; }, addEventListener() {} }),
  addEventListener: () => {},
};
if (typeof globalThis.alert !== 'function') globalThis.alert = (m) => console.log(m);
if (typeof process !== 'undefined' && typeof process.on === 'function') {
  process.on('uncaughtException', (e) => { __habaError(e); __habaEmit(); process.exit(0); });
  process.on('unhandledRejection', (e) => { __habaError(e); });
  process.on('exit', __habaEmit);
} else if (typeof addEventListener === 'function') {
  addEventListener('error', (ev) => { __habaError(ev.error || ev.message); ev.preventDefault && ev.preventDefault(); });
  addEventListener('unload', __habaEmit);
}
try { (0, eval)(SCRIPT); } catch (e) { __habaError(e); }
if (typeof process === 'undefined' || typeof process.on !== 'function') setTimeout(__habaEmit, 0);
"""


def find_js_runtime():
    """Path of the JavaScript runtime to use, or None. QUANTA_HABA_JS overrides the search."""
    override = os.environ.get("QUANTA_HABA_JS", "").strip()
    if override:
        return shutil.which(override) or (override if os.path.isfile(override) else None)
    for name in RUNTIMES:
        path = shutil.which(name)
        if path:
            return path
    return None


def _script_frames(stack):
    """The error line and the stack frames inside the script layer (not the runner's own frames)."""
    lines = stack.splitlines()
    frames = [re.sub(r"eval at <anonymous> \([^)]*\), ", "", l).replace("<anonymous>:", "script_layer:")
              for l in lines[1:] if "<anonymous>:" in l]
    return "\n".join(lines[:1] + frames)


def _command(runtime, script_path):
    name = os.path.basename(runtime).lower()
    if name.startswith("deno"):
        return [runtime, "run", "--quiet", script_path]
    return [runtime, script_path]


class ScriptRunner:
    """Executes the JavaScript of a .haba document's script layer and collects its console output."""

    def __init__(self, runtime=None, timeout=TIMEOUT_SECONDS):
        self.runtime = runtime  # None: find_js_runtime() at run time
        self.timeout = timeout

    def build_program(self, content, script):
        """The JavaScript program that runs `script` with `content` as the page body."""
        values = {"MARK": _RESULT_MARK, "CONTENT": content, "SCRIPT": script}
        # One pass, so placeholder words inside the document are never replaced.
        return re.sub(r"\b(MARK|CONTENT|SCRIPT)\b", lambda m: json.dumps(values[m.group(1)]), _PRELUDE)

    def run_script(self, haba_content):
        """
        Runs the script layer of `haba_content`.

        :return: (logs, tasks) - console lines and task dicts ({'type', 'description', 'details'}).
        """
        haba_data = HabaParser().parse(haba_content)
        if not haba_data.script.strip():
            return [], []  # no script to run

        runtime = self.runtime or find_js_runtime()
        if not runtime:
            message = tr("No JavaScript runtime found. Install Node.js (or Bun or Deno) to run scripts.")
            return [message], [{"type": "error", "description": message, "details": ""}]

        path = None
        try:
            with tempfile.NamedTemporaryFile(mode="w", delete=False, suffix=".js", encoding="utf-8") as f:
                f.write(self.build_program(haba_data.content, haba_data.script))
                path = f.name
            result = subprocess.run(_command(runtime, path), capture_output=True, text=True,
                                    encoding="utf-8", errors="replace", timeout=self.timeout)
        except subprocess.TimeoutExpired:
            message = tr("Script execution timed out (limit: {seconds} s).").format(seconds=self.timeout)
            return [message], [{"type": "error", "description": message, "details": ""}]
        except OSError as exc:
            message = tr("Could not start the JavaScript runtime: {error}").format(error=exc)
            return [message], [{"type": "error", "description": message, "details": ""}]
        finally:
            if path and os.path.exists(path):
                os.remove(path)

        logs, error = self._read_result(result)
        if error and error.get("stack"):
            error = dict(error, stack=_script_frames(error["stack"]))
        return logs, self._parse_tasks(logs, error)

    @staticmethod
    def _read_result(result):
        """(logs, error) from the runtime's output; anything unexpected is reported as an error."""
        other = []
        for line in (result.stdout or "").splitlines():
            if line.startswith(_RESULT_MARK):
                try:
                    data = json.loads(line[len(_RESULT_MARK):])
                    return [str(x) for x in data.get("logs") or []], data.get("error")
                except ValueError:
                    break
            other.append(line)
        stderr = (result.stderr or "").strip()
        detail = stderr.splitlines()[-1] if stderr else "exit code {}".format(result.returncode)
        return other + (stderr.splitlines() if stderr else []), {"name": "Error", "message": detail, "stack": stderr}

    def _parse_tasks(self, logs, error):
        """Turns an uncaught error and TODO/FIXME console lines into tasks."""
        tasks = []
        if error:
            tasks.append({
                'type': 'error',
                'description': f"{error.get('name', 'Error')}: {error.get('message', 'An unknown error occurred.')}",
                'details': error.get('stack', '')
            })
        for log in logs:
            log_str = str(log)
            if 'TODO' in log_str or 'FIXME' in log_str:
                tasks.append({
                    'type': 'todo',
                    'description': log_str.strip().replace('"', ''),
                    'details': ''
                })
        return tasks


def run_python_script(script_content):
    """
    Runs a python script and captures its output.
    """
    logs = []
    tasks = []
    temp_py_path = None
    try:
        # Create a temporary file to write the script content
        with tempfile.NamedTemporaryFile(mode='w', delete=False, suffix='.py', encoding='utf-8') as f:
            f.write(script_content)
            temp_py_path = f.name

        # Execute the script using subprocess
        result = subprocess.run(
            ['python', temp_py_path],
            capture_output=True,
            text=True,
            timeout=10  # 10 second timeout
        )

        # Process stdout
        if result.stdout:
            logs.extend(result.stdout.strip().split('\n'))

        # Process stderr
        if result.stderr:
            stderr_lines = result.stderr.strip().split('\n')
            logs.extend(stderr_lines)
            if stderr_lines:
                tasks.append({
                    'type': 'error',
                    'description': stderr_lines[-1]  # Get the last line of the error message
                })

    except subprocess.TimeoutExpired:
        logs.append("Script execution timed out after 10 seconds.")
        tasks.append({
            'type': 'error',
            'description': "Script execution timed out."
        })
    except Exception as e:
        logs.append(f"Failed to run python script: {e}")
        tasks.append({
            'type': 'error',
            'description': f"An unexpected error occurred while running the script: {e}"
        })
    finally:
        # Clean up the temporary file
        if temp_py_path and os.path.exists(temp_py_path):
            os.remove(temp_py_path)

    return logs, tasks
