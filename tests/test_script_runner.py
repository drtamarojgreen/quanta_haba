import json
import unittest
from unittest.mock import MagicMock, patch
import sys
import os

# Add the root directory to the path to allow imports from src
sys.path.insert(0, os.path.abspath(os.path.join(os.path.dirname(__file__), '..')))

from src.p import script_runner
from src.p.script_runner import ScriptRunner


class TestScriptRunner(unittest.TestCase):

    @patch('src.p.script_runner.subprocess.run')
    def test_run_script_and_parse_tasks(self, mock_run):
        # Arrange: the JavaScript runtime prints its marked result line.
        result = {"logs": ['Hello, World!', 'TODO: Finish this feature'],
                  "error": {'name': 'TypeError', 'message': 'x is not a function', 'stack': '...'}}
        mock_run.return_value = MagicMock(stdout=script_runner._RESULT_MARK + json.dumps(result) + "\n", stderr="", returncode=0)

        haba_content = """
        <content_layer>
            <div>Test</div>
        </content_layer>
        <script_layer>
            console.log("Hello, World!");
            console.log("TODO: Finish this feature");
            x(); // This will cause a TypeError
        </script_layer>
        """

        # Act
        logs, tasks = ScriptRunner(runtime="node").run_script(haba_content)

        # Assert
        mock_run.assert_called_once()
        program = mock_run.call_args[0][0][1]
        self.assertFalse(os.path.exists(program))  # the temporary program was removed
        self.assertEqual(logs, ['Hello, World!', 'TODO: Finish this feature'])
        self.assertEqual(len(tasks), 2)
        self.assertEqual(tasks[0]['type'], 'error')
        self.assertEqual(tasks[0]['description'], 'TypeError: x is not a function')
        self.assertEqual(tasks[1]['type'], 'todo')
        self.assertEqual(tasks[1]['description'], 'TODO: Finish this feature')


if __name__ == '__main__':
    unittest.main()
