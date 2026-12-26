#!/usr/bin/env python3
"""Validate safe installer, reset and uninstall operations in disposable projects."""

import os
import hashlib
import json
import shutil
import tempfile
import unittest
from pathlib import Path

from support import OS_PREFIX, SUFFIX, binary, environment, project, run, assert_ok


class InstallerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.driver = binary("pyappexec_installer_test_driver")
        cls.cli = binary("pyappexec_cli")
        cls.launcher = binary("pyappexec", required=False)
        if cls.launcher is None:
            raise unittest.SkipTest("GUI installer build is required")

    def setUp(self):
        self.workspace = tempfile.TemporaryDirectory(prefix="pyappexec-installer-")
        self.root = Path(self.workspace.name)
        self.env = environment(self.root)

    def tearDown(self):
        self.workspace.cleanup()

    def install(self, folder, name="launcher", driver=None, cli_only=False):
        operation = "install-cli" if cli_only else "install"
        return run([driver or self.driver, operation, folder, name], cwd=folder, env=self.env)

    def test_cli_only_installs_the_command_line_launcher(self):
        folder = self.root / "cli-project"
        folder.mkdir()
        (folder / "main.py").write_text("print('APP_RAN')\n")
        assert_ok(self.install(folder, cli_only=True))
        ini = folder / "pyappexec.ini"
        self.assertIn("GUI = false\n", ini.read_text())
        self.assertEqual(ini.read_text().count("GUI_CLOSE_AFTER_LAUNCH = false"), 3)
        self.assertEqual(ini.read_text().count("python_version = "), 3)
        if OS_PREFIX == "MacOS":
            launcher = folder / "launcher.app" / "Contents" / "MacOS" / "launcher"
        else:
            launcher = folder / ("launcher" + SUFFIX)
            self.assertEqual(launcher.read_bytes(), self.cli.read_bytes())
        result = run([launcher, "--config", ini], cwd=folder, env=self.env)
        assert_ok(result)
        self.assertIn("APP_RAN", result.stdout)

    def update(self, folder, driver=None):
        return run([driver or self.driver, "update", folder, "ignored-edit"], cwd=folder, env=self.env)

    def test_update_restores_missing_cli_and_preserves_custom_config_and_state(self):
        folder = self.root / "repair project"
        folder.mkdir()
        (folder / "main.py").write_text("print('ORIGINAL')\n")
        assert_ok(self.install(folder, name="custom-name", cli_only=True))
        ini = folder / "pyappexec.ini"
        manifest = folder / ".pyappexec-install.json"
        initial = json.loads(manifest.read_text())
        custom = b"; preserve my comments\r\n" + ini.read_bytes().replace(b"GUI = false", b"GUI = true")
        custom += b"\r\n[Extra:settings]\r\ncustom = keep=all\r\n"
        ini.write_bytes(custom)
        stamp = ini.stat().st_mtime_ns
        (folder / "main.py").unlink()  # Updating binaries must not need a rediscovered script.
        state = folder / "state"
        state.mkdir()
        (state / "user-file").write_bytes(b"keep")
        launcher = folder / initial["launcher"]
        if launcher.is_dir():
            shutil.rmtree(launcher)
        else:
            launcher.unlink()
        missing = None
        if os.name == "nt":
            missing = next((folder / name for name in initial["files"] if name.endswith(".dll")), None)
        else:
            missing = next(folder / name for name in initial["files"] if name.startswith("reset_"))
        if missing:
            missing.unlink()

        for attempt in range(2):
            assert_ok(self.update(folder))
            self.assertEqual(ini.read_bytes(), custom)
            self.assertEqual(ini.stat().st_mtime_ns, stamp)
            self.assertEqual((state / "user-file").read_bytes(), b"keep")
            self.assertEqual(json.loads(manifest.read_text()), initial)
            self.assertFalse((folder / ("ignored-edit" + SUFFIX)).exists())
            self.assertTrue(launcher.exists())
            if OS_PREFIX != "MacOS":
                self.assertEqual(launcher.read_bytes(), self.cli.read_bytes())
            if missing:
                self.assertTrue(missing.is_file())

    @unittest.skipUnless(os.name == "nt", "Windows file sharing locks")
    def test_update_rolls_back_if_manifest_is_locked(self):
        import ctypes
        from ctypes import wintypes

        folder = self.root / "locked-repair"
        folder.mkdir()
        (folder / "main.py").write_text("print('fixture')\n")
        assert_ok(self.install(folder, cli_only=True))
        ini = folder / "pyappexec.ini"
        manifest = folder / ".pyappexec-install.json"
        before = manifest.read_bytes()
        custom = ini.read_bytes() + b"\r\n; customized before the failed repair\r\n"
        ini.write_bytes(custom)
        launcher = folder / json.loads(before)["launcher"]
        launcher.unlink()
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
                                       wintypes.LPVOID, wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
        kernel.CreateFileW.restype = wintypes.HANDLE
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        # Permit reads but block the final manifest rename after the launcher has been staged.
        handle = kernel.CreateFileW(str(manifest), 0x80000000, 1, None, 3, 0, None)
        self.assertNotEqual(handle, wintypes.HANDLE(-1).value)
        try:
            failed = self.update(folder)
            self.assertNotEqual(failed.returncode, 0, failed.stdout)
        finally:
            kernel.CloseHandle(handle)
        self.assertFalse(launcher.exists())
        self.assertEqual(ini.read_bytes(), custom)
        self.assertEqual(manifest.read_bytes(), before)
        assert_ok(self.update(folder))
        self.assertTrue(launcher.is_file())
        self.assertEqual(ini.read_bytes(), custom)

    def test_update_rejects_missing_ini_and_unrelated_launcher(self):
        folder = self.root / "repair protections"
        folder.mkdir()
        (folder / "main.py").write_text("print('ORIGINAL')\n")
        assert_ok(self.install(folder, cli_only=True))
        ini = folder / "pyappexec.ini"
        manifest = folder / ".pyappexec-install.json"
        original = manifest.read_bytes()
        ini.unlink()
        missing = self.update(folder)
        self.assertNotEqual(missing.returncode, 0, missing.stdout)
        self.assertFalse(ini.exists())
        self.assertEqual(manifest.read_bytes(), original)
        ini.write_bytes(b"; custom configuration\r\n[Extra]\r\nx = 5\r\n")
        before = ini.read_bytes()
        launcher = folder / json.loads(original)["launcher"]
        if launcher.is_dir():
            shutil.rmtree(launcher)
        launcher.write_bytes(b"unrelated application file")
        failed = self.update(folder)
        self.assertNotEqual(failed.returncode, 0, failed.stdout)
        self.assertEqual(launcher.read_bytes(), b"unrelated application file")
        self.assertEqual(ini.read_bytes(), before)
        self.assertEqual(manifest.read_bytes(), original)

    def test_update_legacy_manifest_keeps_cli_selection_and_preserves_ini(self):
        folder = self.root / "legacy-manifest"
        folder.mkdir()
        (folder / "main.py").write_text("print('ORIGINAL')\n")
        assert_ok(self.install(folder, name="custom", cli_only=True))
        path = folder / ".pyappexec-install.json"
        data = json.loads(path.read_text())
        data.pop("cli_only")
        data.pop("self_contained")
        path.write_text(json.dumps(data))
        ini = folder / "pyappexec.ini"
        edited = ini.read_bytes() + b"\n; legacy app customization\n"
        ini.write_bytes(edited)
        assert_ok(self.update(folder))
        self.assertEqual(ini.read_bytes(), edited)
        refreshed = json.loads(path.read_text())
        self.assertTrue(refreshed["cli_only"])
        self.assertEqual(refreshed["launcher"], data["launcher"])


    def test_gui_script_with_exported_requirements(self):
        folder = self.root / "gui-project"
        folder.mkdir()
        (folder / "main.py").write_text("raise RuntimeError('wrong entry')\n")
        (folder / "requirements.txt").write_text("# exported lock\n")
        (folder / "pyproject.toml").write_text(
            "[project]\nname = 'desktop'\nversion = '1.0'\n"
            "[project.gui-scripts]\nrun-desktop = 'desktop.ui:start'\n"
        )
        assert_ok(self.install(folder, cli_only=True))
        text = (folder / "pyappexec.ini").read_text()
        self.assertIn("exec_entry_point = run-desktop\n", text)
        self.assertIn("requirements_file = requirements.txt\n", text)
        self.assertNotIn("exec_app_path = main.py", text)

    def test_pyproject_script_installation(self):
        folder = self.root / "modern project"
        package = folder / "src" / "demo"
        package.mkdir(parents=True)
        (package / "__init__.py").touch()
        (package / "message.py").write_text("text = 'SCRIPT_RAN'\n")
        (package / "cli.py").write_text(
            "import sys\nfrom .message import text\n"
            "def start():\n"
            "    print(text, sys.argv)\n"
        )
        (folder / "pyproject.toml").write_text(
            "[project]\nname = 'demo-tool'\nversion = '1.0'\n"
            "requires-python = '>=3.10,<4.0'\ndependencies = []\n"
            "[project.scripts]\nother = 'demo.cli:other'\n'demo-tool' = 'demo.cli:start'\n"
        )
        assert_ok(self.install(folder, cli_only=True))
        ini = folder / "pyappexec.ini"
        self.assertIn("exec_entry_point = demo-tool\n", ini.read_text())
        self.assertIn("requirements_file = pyproject.toml\n", ini.read_text())
        if OS_PREFIX == "MacOS":
            launcher = folder / "launcher.app" / "Contents" / "MacOS" / "launcher"
        else:
            launcher = folder / ("launcher" + SUFFIX)
        result = run([launcher, "--config", ini, "--", "first arg", "--help"], cwd=self.root, env=self.env)
        assert_ok(result)
        self.assertIn("SCRIPT_RAN ['demo-tool', 'first arg', '--help']", result.stdout)

    def test_installed_package_supports_relative_imports(self):
        folder = self.root / "demo-pkg"
        package = folder / "demo_pkg"
        package.mkdir(parents=True)
        (package / "__init__.py").touch()
        (package / "message.py").write_text("text = 'PACKAGE_RAN'\n")
        (package / "__main__.py").write_text("from .message import text\nprint(text, __package__)\n")
        assert_ok(self.install(folder, cli_only=True))
        ini = folder / "pyappexec.ini"
        self.assertIn("exec_app_path = demo_pkg/__main__.py", ini.read_text())
        if OS_PREFIX == "MacOS":
            launcher = folder / "launcher.app" / "Contents" / "MacOS" / "launcher"
        else:
            launcher = folder / ("launcher" + SUFFIX)
        result = run([launcher, "--config", ini], cwd=self.root, env=self.env)
        assert_ok(result)
        self.assertIn("PACKAGE_RAN demo_pkg", result.stdout)

    @unittest.skipUnless(os.name == "nt", "Windows runtime deployment")
    def test_native_windows_launcher_excludes_and_upgrades_qt_and_glib_files(self):
        folder = self.root / "native-project"
        folder.mkdir()
        (folder / "main.py").write_text("print('APP_RAN')\n")
        source = self.root / "native-build"
        source.mkdir()
        driver = source / self.driver.name
        shutil.copy2(self.driver, driver)
        shutil.copy2(self.launcher, source / self.launcher.name)
        for dll in self.driver.parent.glob("*.dll"):
            shutil.copy2(dll, source / dll.name)
        (source / "Qt6Unused.dll").write_bytes(b"left over from an older build")
        (source / "gio-2.0-0.dll").write_bytes(b"left over from an older build")
        (source / "glib-2.0-0.dll").write_bytes(b"left over from an older build")
        (source / "platforms").mkdir()
        (source / "platforms" / "qwindows.dll").write_bytes(b"old platform plugin")

        assert_ok(self.install(folder, driver=driver))
        self.assertFalse(list(folder.glob("Qt6*.dll")))
        self.assertFalse((folder / "gio-2.0-0.dll").exists())
        self.assertFalse((folder / "glib-2.0-0.dll").exists())
        self.assertFalse((folder / "platforms").exists())
        manifest_path = folder / ".pyappexec-install.json"
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        old_runtime = ("Qt6Core.dll", "platforms/qwindows.dll", "styles/qmodernwindowsstyle.dll",
                       "gio-2.0-0.dll", "glib-2.0-0.dll")
        for relative in old_runtime:
            target = folder / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(b"previously installed runtime component")
            manifest["files"][relative] = hashlib.sha256(target.read_bytes()).hexdigest()
        manifest_path.write_text(json.dumps(manifest), encoding="utf-8")
        unrelated = folder / "unrelated.dll"
        unrelated.write_bytes(b"unrelated application file")

        assert_ok(self.update(folder, driver=driver))
        for relative in old_runtime:
            self.assertFalse((folder / relative).exists())
        self.assertEqual(unrelated.read_bytes(), b"unrelated application file")
        result = run([folder / "launcher.exe", "--no-gui", "--config", folder / "pyappexec.ini"],
                     cwd=folder, env=self.env)
        assert_ok(result)
        self.assertIn("APP_RAN", result.stdout)

    def test_installer_preserves_existing_files(self):
        folder = self.root / "project"
        folder.mkdir()
        entry = folder / "main.py"
        entry.write_text("print('keep this source')\n")
        original = entry.read_bytes()
        name = "main.py" + SUFFIX
        collision = folder / name
        if collision != entry:
            collision.write_bytes(original)
        result = self.install(folder, "main.py")
        # On macOS the launcher is a separate .app bundle; on other platforms
        # the existing executable filename is a collision.
        if OS_PREFIX != "MacOS":
            self.assertNotEqual(result.returncode, 0, result.stdout)
            self.assertEqual(collision.read_bytes(), original)
            self.assertFalse((folder / "pyappexec.ini").exists())
        self.assertEqual(entry.read_bytes(), original)

        outside = self.root / ("outside" + SUFFIX)
        outside.write_text("unrelated")
        result = self.install(folder, "../outside")
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertEqual(outside.read_text(), "unrelated")

    @unittest.skipIf(OS_PREFIX == "MacOS", "Isolated native installer executable test")
    def test_failed_install_preserves_ini(self):
        folder = self.root / "project"
        ini = project(folder)
        previous = ini.read_bytes()
        isolated = self.root / "isolated"
        isolated.mkdir()
        driver = isolated / self.driver.name
        shutil.copy2(self.driver, driver)
        result = self.install(folder, driver=driver)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertEqual(ini.read_bytes(), previous)

    @unittest.skipIf(OS_PREFIX == "MacOS", "Isolated native installer executable test")
    def test_interrupted_install_is_rolled_back(self):
        folder = self.root / "interrupted-project"
        ini = project(folder)
        previous = ini.read_bytes()
        stage = folder / ".pyappexec-stage-interrupted"
        backups = stage / ".backups"
        backups.mkdir(parents=True)
        ini.rename(backups / "0")
        replacement = b"replacement config from interrupted update"
        ini.write_bytes(replacement)
        (stage / ".transaction.json").write_text(json.dumps({
            "root": str(folder.resolve()), "committed": False,
            "changes": [{"path": "pyappexec.ini", "original": True, "install": True,
                         "digest": hashlib.sha256(replacement).hexdigest()}],
        }))
        isolated = self.root / "isolated"
        isolated.mkdir()
        driver = isolated / self.driver.name
        shutil.copy2(self.driver, driver)
        # Recovery happens under the installer lock, before the next install
        # checks that the launcher source exists.
        result = self.install(folder, driver=driver)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertEqual(ini.read_bytes(), previous)
        self.assertFalse(stage.exists())

    @unittest.skipIf(OS_PREFIX == "MacOS", "macOS bundle deployment is tested on its native packaging runner")
    def test_dependency_free_project_and_safe_reset(self):
        folder = self.root / "project"
        folder.mkdir()
        (folder / "main.py").write_text("print('APP_RAN')\n")
        assert_ok(self.install(folder))
        ini = folder / "pyappexec.ini"
        self.assertIn("requirements_file = \n", ini.read_text())
        launcher = folder / ("launcher" + SUFFIX)
        assert_ok(run([launcher, "--no-gui"], cwd=folder, env=self.env))
        state = (Path(self.env["LOCALAPPDATA"]) / "PyAppExec" if os.name == "nt"
                 else Path(self.env["XDG_DATA_HOME"]) / "pyappexec") / "REVIEW0001"
        self.assertTrue((state / "venv").exists())
        dev = folder / ".venv"
        dev.mkdir()
        (dev / "keep").write_text("unrelated")
        command = [launcher, "--no-gui", "--reset-venv"] if os.name == "nt" else [folder / "reset_pyappexec.sh"]
        assert_ok(run(command, cwd=folder, env=self.env))
        self.assertFalse((state / "venv").exists())
        self.assertTrue((dev / "keep").exists())
        assert_ok(self.install(folder))
        assert_ok(run([self.driver, "uninstall", folder, "launcher"], cwd=folder, env=self.env))
        self.assertFalse(launcher.exists())
        self.assertFalse(ini.exists())
        self.assertTrue((folder / "main.py").exists())
        self.assertTrue((dev / "keep").exists())

    def test_uninstall_uses_custom_root_and_preserves_unrelated_data(self):
        folder = self.root / "project"
        ini = project(folder, options={"config_root": "custom-root"})
        custom = folder / "custom-root"
        venv = custom / "venv"
        venv.mkdir(parents=True)
        (venv / "pyvenv.cfg").write_text("home = /fixture\n")
        runtime = custom / "python-runtime"
        runtime.mkdir()
        (runtime / ".pyappexec-owner").write_text("REVIEW0001\n")
        (runtime / "managed-fixture").write_text("managed Python")
        (custom / "keep").write_text("not managed")
        if os.name == "nt":
            default = Path(self.env["LOCALAPPDATA"]) / "PyAppExec" / "REVIEW0001"
        elif OS_PREFIX == "MacOS":
            default = Path(self.env["HOME"]) / "Library/Application Support/PyAppExec/REVIEW0001"
        else:
            default = Path(self.env["XDG_DATA_HOME"]) / "pyappexec" / "REVIEW0001"
        default.mkdir(parents=True)
        (default / "keep").write_text("separate app state")
        result = run([self.driver, "uninstall", folder, "launcher"], cwd=folder, env=self.env)
        assert_ok(result)
        self.assertFalse(ini.exists())
        self.assertFalse(venv.exists())
        self.assertFalse(runtime.exists())
        self.assertTrue((custom / "keep").exists())
        self.assertTrue((default / "keep").exists())


if __name__ == "__main__":
    unittest.main(verbosity=2)
