import unittest
import sys
import os
import json
import shutil
import subprocess
from unittest.mock import patch, MagicMock

# Add src/p to path for imports
sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', '..', 'src', 'p'))

import script_runner
from script_runner import ScriptRunner, find_js_runtime, run_python_script
from haba_parser import HabaParser, HabaData


def fake_run(logs=(), error=None, stdout_extra="", stderr="", returncode=0):
    """A subprocess.run result as the runner's JavaScript program prints it."""
    line = script_runner._RESULT_MARK + json.dumps({"logs": list(logs), "error": error})
    return MagicMock(stdout=stdout_extra + line + "\n", stderr=stderr, returncode=returncode)


class TestScriptRunner(unittest.TestCase):
    """ScriptRunner with the JavaScript runtime replaced by canned output (no runtime needed)."""

    def setUp(self):
        self.script_runner = ScriptRunner(runtime="node")
        self.parser = HabaParser()

    def test_script_runner_initialization(self):
        self.assertIsInstance(self.script_runner, ScriptRunner)
        self.assertEqual(script_runner.TIMEOUT_SECONDS, ScriptRunner().timeout)

    @patch('script_runner.subprocess.run')
    def test_run_script_with_empty_haba_content(self, mock_run):
        self.assertEqual(([], []), self.script_runner.run_script(""))
        mock_run.assert_not_called()

    @patch('script_runner.subprocess.run')
    def test_run_script_with_no_script_layer(self, mock_run):
        self.assertEqual(([], []), self.script_runner.run_script("Hello World\nThis has no script layer.\n"))
        mock_run.assert_not_called()

    @patch('script_runner.subprocess.run')
    def test_run_script_with_javascript(self, mock_run):
        mock_run.return_value = fake_run(['Test log message'])
        logs, tasks = self.script_runner.run_script(
            "<content_layer>Test Content</content_layer>\n<script_layer>\nconsole.log('Test log message');\n</script_layer>\n")
        self.assertEqual(logs, ['Test log message'])
        self.assertEqual(tasks, [])
        cmd = mock_run.call_args[0][0]
        self.assertEqual("node", cmd[0])
        self.assertTrue(cmd[1].endswith(".js"))
        self.assertFalse(os.path.exists(cmd[1]))  # the temporary program is removed
        self.assertEqual(script_runner.TIMEOUT_SECONDS, mock_run.call_args[1]["timeout"])

    @patch('script_runner.subprocess.run')
    def test_run_script_with_javascript_error(self, mock_run):
        stack = ("ReferenceError: undefined variable\n"
                 "    at eval (eval at <anonymous> (/tmp/x.js:37:16), <anonymous>:2:13)\n"
                 "    at Module._compile (node:internal/modules/cjs/loader:1781:14)")
        mock_run.return_value = fake_run([], {'name': 'ReferenceError', 'message': 'undefined variable', 'stack': stack})
        logs, tasks = self.script_runner.run_script("<script_layer>\nconsole.log(undefinedVariable);\n</script_layer>")
        self.assertEqual(logs, [])
        self.assertEqual(len(tasks), 1)
        self.assertEqual(tasks[0]['type'], 'error')
        self.assertEqual(tasks[0]['description'], 'ReferenceError: undefined variable')
        # Only the script's own frames, without the runner's temporary file.
        self.assertEqual("ReferenceError: undefined variable\n    at eval (script_layer:2:13)", tasks[0]['details'])

    @patch('script_runner.subprocess.run')
    def test_run_script_with_todo_comments(self, mock_run):
        mock_run.return_value = fake_run(['TODO: Fix this function', 'FIXME: Handle edge case', 'plain'])
        logs, tasks = self.script_runner.run_script("<script_layer>\nconsole.log('TODO');\n</script_layer>")
        self.assertEqual(len(logs), 3)
        self.assertEqual([('todo', 'TODO: Fix this function'), ('todo', 'FIXME: Handle edge case')],
                         [(t['type'], t['description']) for t in tasks])

    @patch('script_runner.subprocess.run')
    def test_runtime_that_fails_without_a_result(self, mock_run):
        mock_run.return_value = MagicMock(stdout="partial\n", stderr="Segmentation fault\n", returncode=139)
        logs, tasks = self.script_runner.run_script("<script_layer>1</script_layer>")
        self.assertEqual(['partial', 'Segmentation fault'], logs)
        self.assertEqual('Error: Segmentation fault', tasks[0]['description'])
        mock_run.return_value = MagicMock(stdout="", stderr="", returncode=3)
        self.assertEqual('Error: exit code 3', self.script_runner.run_script("<script_layer>1</script_layer>")[1][0]['description'])
        mock_run.return_value = MagicMock(stdout=script_runner._RESULT_MARK + "{broken\n", stderr="", returncode=0)
        self.assertEqual('error', self.script_runner.run_script("<script_layer>1</script_layer>")[1][0]['type'])

    @patch('script_runner.subprocess.run')
    def test_run_script_timeout_and_start_failure(self, mock_run):
        mock_run.side_effect = subprocess.TimeoutExpired('node', 10)
        logs, tasks = self.script_runner.run_script("<script_layer>while (true) {}</script_layer>")
        self.assertIn("timed out", logs[0])
        self.assertEqual('error', tasks[0]['type'])
        mock_run.side_effect = OSError("permission denied")
        logs, tasks = self.script_runner.run_script("<script_layer>1</script_layer>")
        self.assertIn("permission denied", logs[0])
        self.assertEqual('error', tasks[0]['type'])

    def test_no_runtime_is_reported_as_a_task(self):
        with patch('script_runner.find_js_runtime', return_value=None):
            logs, tasks = ScriptRunner().run_script("<script_layer>console.log(1)</script_layer>")
        self.assertIn("No JavaScript runtime found", logs[0])
        self.assertEqual('error', tasks[0]['type'])

    def test_find_js_runtime_and_commands(self):
        with patch.dict(os.environ, {"QUANTA_HABA_JS": ""}), \
             patch('script_runner.shutil.which', side_effect=lambda n: "/opt/bun" if n == "bun" else None):
            self.assertEqual("/opt/bun", find_js_runtime())  # node/nodejs missing: the next runtime
        with patch.dict(os.environ, {"QUANTA_HABA_JS": "no-such-runtime-xyz"}):
            self.assertIsNone(find_js_runtime())
        with patch.dict(os.environ, {"QUANTA_HABA_JS": sys.executable}):
            self.assertEqual(sys.executable, find_js_runtime())  # an explicit path
        self.assertEqual(["/usr/bin/deno", "run", "--quiet", "a.js"], script_runner._command("/usr/bin/deno", "a.js"))
        self.assertEqual(["node", "a.js"], script_runner._command("node", "a.js"))

    def test_program_substitutes_placeholders_once(self):
        program = self.script_runner.build_program("SCRIPT MARK CONTENT", "console.log('CONTENT')")
        self.assertIn(json.dumps("SCRIPT MARK CONTENT"), program)
        self.assertIn(json.dumps("console.log('CONTENT')"), program)
        self.assertNotIn("(0, eval)(SCRIPT)", program)


@unittest.skipUnless(find_js_runtime(), "needs Node.js, Bun or Deno on the PATH")
class TestScriptRunnerWithRuntime(unittest.TestCase):
    """The real JavaScript runtime: console output, errors, timers and the page prelude."""

    def run_js(self, script, content="Page text", timeout=10):
        return ScriptRunner(timeout=timeout).run_script(
            f"<content_layer>{content}</content_layer>\n<script_layer>\n{script}\n</script_layer>")

    def test_console_output_and_values(self):
        logs, tasks = self.run_js("console.log('hi', 3, {a: 1}, [1, 'x'], null, undefined);\nconsole.warn('careful');")
        self.assertEqual(['hi 3 {"a":1} [1,"x"] null undefined', 'careful'], logs)
        self.assertEqual([], tasks)

    def test_page_prelude(self):
        logs, _ = self.run_js("console.log(document.body.textContent, typeof window, document.getElementById('x'));\n"
                              "const el = document.createElement('div'); document.body.appendChild(el);\n"
                              "console.log(el.tagName, document.body.children.length); alert('shown');",
                              content="Hello SCRIPT")
        self.assertEqual(['Hello SCRIPT object null', 'DIV 1', 'shown'], logs)

    def test_errors_become_tasks(self):
        logs, tasks = self.run_js("console.log('before');\nfunction f() { g(); }\nf();\nconsole.log('after');")
        self.assertEqual(['before'], logs)
        self.assertEqual('ReferenceError: g is not defined', tasks[0]['description'])
        self.assertIn('script_layer:', tasks[0]['details'])
        _, tasks = self.run_js("let x = ;")
        self.assertTrue(tasks[0]['description'].startswith('SyntaxError'))
        _, tasks = self.run_js("throw 'plain string';")
        self.assertEqual('Error: plain string', tasks[0]['description'])

    def test_timers_and_async_errors(self):
        logs, tasks = self.run_js("setTimeout(() => console.log('TODO: later'), 5);\n"
                                  "Promise.resolve().then(() => console.log('micro'));\nconsole.log('now');")
        self.assertEqual(['now', 'micro', 'TODO: later'], logs)
        self.assertEqual([('todo', 'TODO: later')], [(t['type'], t['description']) for t in tasks])
        logs, tasks = self.run_js("setTimeout(() => { throw new TypeError('async boom'); }, 5); console.log('a');")
        self.assertEqual(['a'], logs)
        self.assertEqual('TypeError: async boom', tasks[0]['description'])

    def test_endless_script_times_out(self):
        logs, tasks = self.run_js("while (true) {}", timeout=1)
        self.assertIn("timed out", logs[0])
        self.assertEqual('error', tasks[0]['type'])

    def test_parse_then_run_workflow(self):
        haba_content = """<content_layer>
Integration Test Document
</content_layer>
<presentation_layer>
    <containers>
        h1
    </containers>
    <styles>
        color: 'blue'
    </styles>
</presentation_layer>
<script_layer>
console.log('Integration test log');
function testFunction() { return 'success'; }
console.log(testFunction());
</script_layer>"""
        self.assertIn("console.log('Integration test log');", HabaParser().parse(haba_content).script)
        logs, tasks = ScriptRunner().run_script(haba_content)
        self.assertEqual(['Integration test log', 'success'], logs)
        self.assertEqual([], tasks)


class TestRunPythonScript(unittest.TestCase):
    """Unit tests for run_python_script function"""
    
    @patch('script_runner.subprocess.run')
    def test_run_python_script_success(self, mock_run):
        """Test running Python script successfully"""
        # Mock successful subprocess run
        mock_result = MagicMock()
        mock_result.stdout = "Hello World\nScript executed successfully"
        mock_result.stderr = ""
        mock_result.returncode = 0
        mock_run.return_value = mock_result
        
        script_content = "print('Hello World')\nprint('Script executed successfully')"
        
        logs, tasks = run_python_script(script_content)
        
        self.assertEqual(len(logs), 2)
        self.assertIn("Hello World", logs)
        self.assertIn("Script executed successfully", logs)
        self.assertEqual(len(tasks), 0)
        
    @patch('script_runner.subprocess.run')
    def test_run_python_script_with_error(self, mock_run):
        """Test running Python script with error"""
        # Mock subprocess run with error
        mock_result = MagicMock()
        mock_result.stdout = ""
        mock_result.stderr = "NameError: name 'undefined_var' is not defined"
        mock_result.returncode = 1
        mock_run.return_value = mock_result
        
        script_content = "print(undefined_var)"
        
        logs, tasks = run_python_script(script_content)
        
        self.assertEqual(len(logs), 1)
        self.assertIn("NameError", logs[0])
        self.assertEqual(len(tasks), 1)
        self.assertEqual(tasks[0]['type'], 'error')
        self.assertIn("NameError", tasks[0]['description'])
        
    @patch('script_runner.subprocess.run')
    def test_run_python_script_timeout(self, mock_run):
        """Test running Python script that times out"""
        # Mock subprocess timeout
        from subprocess import TimeoutExpired
        mock_run.side_effect = TimeoutExpired('python', 10)
        
        script_content = "import time\ntime.sleep(20)"
        
        logs, tasks = run_python_script(script_content)
        
        self.assertEqual(len(logs), 1)
        self.assertIn("timed out", logs[0])
        self.assertEqual(len(tasks), 1)
        self.assertEqual(tasks[0]['type'], 'error')
        self.assertIn("timed out", tasks[0]['description'])
        
    @patch('script_runner.subprocess.run')
    def test_run_python_script_exception(self, mock_run):
        """Test handling of unexpected exceptions"""
        # Mock subprocess to raise exception
        mock_run.side_effect = Exception("Unexpected error")
        
        script_content = "print('This should fail')"
        
        logs, tasks = run_python_script(script_content)
        
        self.assertEqual(len(logs), 1)
        self.assertIn("Failed to run python script", logs[0])
        self.assertEqual(len(tasks), 1)
        self.assertEqual(tasks[0]['type'], 'error')
        self.assertIn("Unexpected error", tasks[0]['description'])


class TestScriptRunnerBDD(unittest.TestCase):
    """BDD-style tests for ScriptRunner"""
    
    def setUp(self):
        self.script_runner = ScriptRunner()

    @patch('script_runner.subprocess.run')
    def test_given_python_script_when_run_then_executes_and_returns_output(self, mock_run):
        """
        Given: Python script content
        When: The script is run
        Then: Executes Python and returns output
        """
        # Given
        mock_result = MagicMock()
        mock_result.stdout = "Python script output\nSecond line"
        mock_result.stderr = ""
        mock_run.return_value = mock_result
        
        script_content = """
print('Python script output')
print('Second line')
"""
        
        # When
        logs, tasks = run_python_script(script_content)
        
        # Then
        self.assertEqual(len(logs), 2)
        self.assertIn('Python script output', logs)
        self.assertIn('Second line', logs)
        self.assertEqual(len(tasks), 0)
        
    @patch('script_runner.subprocess.run')
    def test_given_python_script_with_error_when_run_then_creates_error_task(self, mock_run):
        """
        Given: Python script with syntax/runtime error
        When: The script is run
        Then: Creates error task with error message
        """
        # Given
        mock_result = MagicMock()
        mock_result.stdout = ""
        mock_result.stderr = "SyntaxError: invalid syntax"
        mock_run.return_value = mock_result
        
        script_content = "print('Hello World'"  # Missing closing parenthesis
        
        # When
        logs, tasks = run_python_script(script_content)
        
        # Then
        self.assertEqual(len(logs), 1)
        self.assertIn('SyntaxError', logs[0])
        self.assertEqual(len(tasks), 1)
        self.assertEqual(tasks[0]['type'], 'error')
        self.assertIn('SyntaxError', tasks[0]['description'])


if __name__ == '__main__':
    unittest.main()
