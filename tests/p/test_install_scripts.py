"""Tests for the cross-platform installers (scripts/install.sh, scripts/install.ps1).

Fast checks only: syntax, --help, dry runs and uninstall safety. The PowerShell tests
need `pwsh` and are skipped without it. Full installs are exercised manually (see README).
"""
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
SH = os.path.join(ROOT, "scripts", "install.sh")
PS1 = os.path.join(ROOT, "scripts", "install.ps1")
CMD = os.path.join(ROOT, "scripts", "install.cmd")
BASH = shutil.which("bash")
PWSH = shutil.which("pwsh")


def run(args, **kw):
    return subprocess.run(args, capture_output=True, text=True, timeout=120, **kw)


@unittest.skipUnless(BASH and os.name != "nt", "needs bash on Linux/macOS")
class TestInstallSh(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.env = dict(os.environ, HOME=self.tmp)  # never touch the real ~/.local

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def test_syntax_and_help(self):
        self.assertEqual(run([BASH, "-n", SH]).returncode, 0)
        r = run([BASH, SH, "--help"])
        self.assertEqual(r.returncode, 0)
        self.assertIn("--uninstall", r.stdout)

    def test_dry_run_defaults_to_the_cpp_editor(self):
        prefix = os.path.join(self.tmp, "prefix")
        r = run([BASH, SH, "--prefix", prefix, "--dry-run"], env=self.env, cwd=self.tmp)
        self.assertEqual(r.returncode, 0, r.stderr)
        for step in ("Building the C++ editor", "--target gui_editor", "Installing files", "gui_editor",
                     "locales", "haba-editor launcher (C++ editor)"):
            self.assertIn(step, r.stdout)
        # The Python editor is opt-in.
        for py in ("Creating the Python environment", "requests-oauthlib", "haba-editor-py", "habagfx"):
            self.assertNotIn(py, r.stdout)
        self.assertNotIn("wine", r.stdout.lower())
        self.assertFalse(os.path.exists(prefix))

    def test_dry_run_with_python_adds_the_python_editor(self):
        prefix = os.path.join(self.tmp, "prefix")
        r = run([BASH, SH, "--prefix", prefix, "--dry-run", "--with-python"], env=self.env, cwd=self.tmp)
        self.assertEqual(r.returncode, 0, r.stderr)
        for step in ("haba-editor launcher (C++ editor)", "Installing the Python editor", "habagfx",
                     "haba-editor-py launcher (Python editor)"):
            self.assertIn(step, r.stdout)
        self.assertFalse(os.path.exists(prefix))

    def test_tissdb_is_optional(self):
        prefix = os.path.join(self.tmp, "prefix")
        plain = run([BASH, SH, "--prefix", prefix, "--dry-run"], env=self.env, cwd=self.tmp)
        self.assertNotIn("--install-tissdb", plain.stdout)
        r = run([BASH, SH, "--prefix", prefix, "--dry-run", "--with-tissdb"], env=self.env, cwd=self.tmp)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("gui_editor --install-tissdb", r.stdout)

    def test_path_warning_follows_symbolic_links(self):
        prefix = os.path.join(self.tmp, "prefix")
        os.makedirs(os.path.join(prefix, "bin"))
        os.symlink(prefix, os.path.join(self.tmp, "other name"))
        for entry, warned in (("", True), (os.path.join(prefix, "bin"), False), (os.path.join(self.tmp, "other name", "bin"), False)):
            env = dict(self.env, PATH=os.environ["PATH"] + (":" + entry if entry else ""))
            r = run([BASH, SH, "--prefix", prefix, "--dry-run"], env=env, cwd=self.tmp)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual("not on your PATH" in r.stdout + r.stderr, warned, entry)

    def test_help_documents_the_python_flag(self):
        r = run([BASH, SH, "--help"])
        self.assertIn("--with-python", r.stdout)
        self.assertIn("haba-editor-py", r.stdout)

    def test_uninstall_without_installation_fails_safely(self):
        prefix = os.path.join(self.tmp, "prefix")
        os.makedirs(os.path.join(prefix, "bin"))
        keep = os.path.join(prefix, "bin", "other-tool")
        open(keep, "w").close()
        r = run([BASH, SH, "--prefix", prefix, "--uninstall", "-y"], env=self.env)
        self.assertNotEqual(r.returncode, 0)
        self.assertTrue(os.path.exists(keep))

    def test_unknown_option_is_rejected(self):
        r = run([BASH, SH, "--frobnicate"], env=self.env)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("unknown option", r.stderr)


@unittest.skipUnless(PWSH, "needs PowerShell (pwsh)")
class TestInstallPs1(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def pwsh(self, script):
        return run([PWSH, "-NoProfile", "-NonInteractive", "-Command", script], cwd=ROOT)

    def test_parses_without_errors(self):
        r = self.pwsh("$t=$null; $e=$null; [System.Management.Automation.Language.Parser]::ParseFile("
                      f"'{PS1}', [ref]$t, [ref]$e) | Out-Null; $e.Count")
        self.assertEqual(r.stdout.strip(), "0", r.stdout + r.stderr)

    def test_cmd_wrapper_bypasses_execution_policy(self):
        with open(CMD, encoding="ascii") as f:
            text = f.read()
        self.assertIn("-ExecutionPolicy Bypass", text)
        self.assertIn("install.ps1", text)

    def test_dry_run_and_non_windows_guard(self):
        prefix = os.path.join(self.tmp, "prefix")
        r = run([PWSH, "-NoProfile", "-File", PS1, "-DryRun", "-Prefix", prefix, "-NoBuild"], cwd=ROOT)
        if "No built Windows binaries" in r.stdout:
            self.skipTest("no Windows build present (run `make build-win`)")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        for step in ("gui_editor.exe", "locales", "shortcut", ".habab -> QuantaHaba.Graphics"):
            self.assertIn(step, r.stdout)
        self.assertFalse(os.path.exists(prefix))
        if os.name != "nt":
            r = run([PWSH, "-NoProfile", "-File", PS1, "-Prefix", prefix], cwd=ROOT)
            self.assertNotEqual(r.returncode, 0)
            self.assertIn("install.sh", r.stdout)

    def test_functions_install_files_and_refuse_foreign_uninstall(self):
        prefix = os.path.join(self.tmp, "prefix")
        foreign = os.path.join(self.tmp, "foreign")
        os.makedirs(foreign)
        open(os.path.join(foreign, "keep.txt"), "w").close()
        script = (f". '{PS1}'; $script:DryRunMode = $false; "
                  "$p = Find-Payload ''; if (-not $p) { 'NOPAYLOAD'; exit 0 }; "
                  f"Install-Files $p '{prefix}'; "
                  f"try {{ Uninstall-QuantaHaba '{foreign}' }} catch {{ 'REFUSED' }}; "
                  "'LAUNCHER:' + (Get-PythonLauncher).Contains('%~f1')")
        r = self.pwsh(script)
        if "NOPAYLOAD" in r.stdout:
            self.skipTest("no Windows build present (run `make build-win`)")
        self.assertIn("REFUSED", r.stdout, r.stdout + r.stderr)
        self.assertIn("LAUNCHER:True", r.stdout)
        for f in ("bin/gui_editor.exe", "bin/habab-tool.exe", "bin/locales/ja.json", "quanta-haba-install.json"):
            self.assertTrue(os.path.exists(os.path.join(prefix, f)), f)
        self.assertTrue(os.path.exists(os.path.join(foreign, "keep.txt")))


if __name__ == "__main__":
    unittest.main()
