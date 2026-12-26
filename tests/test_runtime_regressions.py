#!/usr/bin/env python3
"""Exercise the actual launcher and local artifacts without contacting package repositories."""

from __future__ import annotations

import hashlib
import os
import pathlib
import platform
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest
import zipfile

from support import OS_PREFIX, SUFFIX, binary, environment, project, run, assert_ok

Path = pathlib.Path


class RuntimeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cli = binary("pyappexec_cli")
        cls.gui = binary("pyappexec", required=False)
        cls.workspace = tempfile.TemporaryDirectory(prefix="pyappexec-runtime-")
        cls.root = Path(cls.workspace.name)
        cls.env = environment(cls.root)
        cls.shared_venv = cls.root / "shared-venv"
        subprocess.run([sys.executable, "-m", "venv", str(cls.shared_venv)],
                       env=cls.env, check=True, timeout=90)

    @classmethod
    def tearDownClass(cls):
        cls.workspace.cleanup()

    def case(self, name, *, options=None, script='print("APP_RAN")\n',
             requirements="", new_venv=False, config_name="pyappexec.ini"):
        folder = self.root / name
        values = {} if new_venv else {"virtual_env_dir": str(self.shared_venv)}
        values.update(options or {})
        ini = project(folder, options=values, requirements=requirements,
                      script=script, config_name=config_name)
        return folder, ini

    def launch(self, folder, ini, *args, env=None, launcher=None, input_text=None):
        return run([launcher or self.cli, "--config", ini, *args], cwd=folder,
                   env=env or self.env, input_text=input_text)

    def tool_archive(self, folder, name="fixture.zip", version=2, unsafe=False):
        tool = binary(f"pyappexec_fixture_tool_v{version}")
        executable = "fixture_tool" + SUFFIX
        archive = folder / name
        with zipfile.ZipFile(archive, "w") as output:
            entry = zipfile.ZipInfo(f"tool/bin/{executable}")
            entry.create_system = 3
            entry.external_attr = 0o100755 << 16
            output.writestr(entry, tool.read_bytes())
            if unsafe:
                output.writestr("../outside.txt", "unsafe")
        return archive, executable, hashlib.sha256(archive.read_bytes()).hexdigest()

    def req(self, archive, executable, digest="", extra=""):
        return ("requirement_1 = FixtureTool\n"
                f"requirement_1_url = {archive.as_uri()}\n"
                f"requirement_1_sha256 = {digest}\n"
                f"requirement_1_version_check_command = {executable} --version\n"
                "requirement_1_version_regex = FixtureTool ([0-9.]+)\n"
                "requirement_1_min_version = 2.0.0\n"
                "requirement_1_append_to_path = true\n" + extra)

    def test_help_bad_config_and_patch_version(self):
        for executable in filter(None, [self.cli, self.gui]):
            result = run([executable, "--help"], cwd=self.root, env=self.env)
            assert_ok(result)
            self.assertIn("--no-gui", result.stdout)
            self.assertIn("--reset-venv", result.stdout)
            failed = run([executable, "--no-gui", "--config"], cwd=self.root, env=self.env)
            self.assertEqual(failed.returncode, 1, failed.stdout)
        minimum = ".".join(map(str, sys.version_info[:3]))
        folder, ini = self.case("patch-version", options={"python_min_ver": minimum}, new_venv=True)
        assert_ok(self.launch(folder, ini))

    def test_environment_arguments_bom_stdin_and_exit_code(self):
        folder, ini = self.case("arguments", options={
            "exec_env": 'FIRST=alpha; SECOND="beta;gamma"',
            "exec_app_args": r'"" "C:\My Folder\settings.json" "A#B"',
        }, script="import os,sys,json\n"
                  "print(json.dumps([os.getenv('FIRST'),os.getenv('SECOND'),sys.argv[1:],input()]))\n"
                  "sys.exit(7)\n")
        ini.write_bytes(b"\xef\xbb\xbf" + ini.read_bytes())
        result = self.launch(folder, ini, "--", "--version", "last arg", input_text="input text\n")
        self.assertEqual(result.returncode, 7, result.stdout)
        self.assertIn('["alpha", "beta;gamma", ["", "C:\\\\My Folder\\\\settings.json", "A#B", "--version", "last arg"], "input text"]',
                      result.stdout)

    def test_src_package_preserves_working_directory_search_path_and_arguments(self):
        folder, ini = self.case("src layout", options={
            "exec_app_path": "src/outer/demo_pkg/__main__.py",
            "exec_app_args": '"configured arg"',
            "exec_env": "PYTHONPATH=extra",
        })
        package = folder / "src" / "outer" / "demo_pkg"
        package.mkdir(parents=True)
        (package.parent / "__init__.py").touch()
        (package / "__init__.py").touch()
        (package.parent / "message.py").write_text("text = 'RELATIVE_IMPORT'\n")
        (folder / "extra").mkdir()
        (folder / "extra" / "helper.py").write_text("text = 'EXTRA_PATH'\n")
        (package / "__main__.py").write_text(
            "import sys, helper\n"
            "from pathlib import Path\n"
            "from ..message import text\n"
            "assert Path.cwd() == Path(__file__).parents[3]\n"
            "print(__package__, text, helper.text, sys.argv[1:])\n"
        )
        result = self.launch(folder, ini, "--", "--version", "forwarded arg")
        assert_ok(result)
        self.assertIn("outer.demo_pkg RELATIVE_IMPORT EXTRA_PATH ['configured arg', '--version', 'forwarded arg']",
                      result.stdout)

    def test_standalone_main_file_still_runs_as_a_script(self):
        folder, ini = self.case("standalone", options={"exec_app_path": "__main__.py"})
        (folder / "__main__.py").write_text("print('STANDALONE', __spec__)\n")
        result = self.launch(folder, ini)
        assert_ok(result)
        self.assertIn("STANDALONE None", result.stdout)

    def test_config_resolution_and_gui_reset(self):
        folder, ini = self.case("relative-config", options={"GUI_CLI_HIDE_AFTER_SUCCESS": "true"})
        for executable in filter(None, [self.cli, self.gui]):
            result = run([executable, "--no-gui", "--config", ini.name], cwd=folder, env=self.env)
            assert_ok(result)
        pref = folder / "state" / ".pyappexec_gui_pref"
        self.assertTrue(pref.is_file())
        assert_ok(self.launch(folder, ini, "--reset-gui"))
        self.assertFalse(pref.exists())

    def test_unavailable_log_directory(self):
        folder, ini = self.case("logging")
        invalid = folder / "log-is-file"
        invalid.write_text("fixture")
        env = dict(self.env, XDG_STATE_HOME=str(invalid), LOCALAPPDATA=str(invalid))
        if platform.system() == "Darwin":
            env["HOME"] = str(invalid)
        result = self.launch(folder, ini, env=env)
        assert_ok(result)
        self.assertIn("APP_RAN", result.stdout)

    def test_repair_incomplete_venv_and_reset(self):
        folder, ini = self.case("broken-venv", new_venv=True)
        venv = folder / "state" / "venv"
        venv.mkdir(parents=True)
        (venv / "pyvenv.cfg").write_text("home = /missing\n")
        development = folder / ".venv"
        development.mkdir()
        (development / "keep").write_text("unrelated")
        result = self.launch(folder, ini)
        assert_ok(result)
        self.assertTrue((venv / ("Scripts/python.exe" if os.name == "nt" else "bin/python")).exists())
        assert_ok(self.launch(folder, ini, "--reset-venv"))
        self.assertFalse(venv.exists())
        self.assertTrue((development / "keep").exists())

    def test_explicit_module_and_callable_launch(self):
        for index, entry in enumerate(({"exec_module": "demo.command"},
                                       {"exec_entry_point": "demo.command:Commands.start"})):
            folder, ini = self.case(f"module-{index}", options={
                "exec_app_path": "", "exec_app_args": '"configured arg"', **entry,
            })
            package = folder / "src" / "demo"
            package.mkdir(parents=True)
            (package / "__init__.py").touch()
            (package / "message.py").write_text("value = 'SOURCE_RAN'\n")
            (package / "command.py").write_text(
                "import sys\nfrom .message import value\n"
                "class Commands:\n"
                "    @staticmethod\n"
                "    def start():\n"
                "        print(value, __package__, sys.argv[1:])\n"
                "        return 7\n"
                "if __name__ == '__main__': raise SystemExit(Commands.start())\n"
            )
            result = self.launch(folder, ini, "--", "--version", "last arg")
            self.assertEqual(result.returncode, 7, result.stdout)
            self.assertIn("SOURCE_RAN demo ['configured arg', '--version', 'last arg']", result.stdout)

    def test_pyproject_dependencies_and_cache(self):
        folder, ini = self.case("project dependencies", new_venv=True, options={
            "requirements_file": "pyproject.toml",
        })
        manifest = folder / "pyproject.toml"
        manifest.write_text("[project]\nname = 'hello'\nversion = '1.0'\n"
                            "dependencies = [\n  'pip>=1', # already present\n"
                            "  \"missing-demo-package; python_version < '2'\",\n]\n")
        assert_ok(self.launch(folder, ini))
        second = self.launch(folder, ini)
        assert_ok(second)
        self.assertIn("already installed", second.stdout)
        manifest.write_text(manifest.read_text().replace("pip>=1", "missing-demo-package==0.0.0"))
        failed = self.launch(folder, ini)
        self.assertNotEqual(failed.returncode, 0, failed.stdout)
        self.assertIn("missing-demo-package", failed.stdout)
        self.assertNotIn("APP_RAN", failed.stdout)
        self.assertFalse((folder / "state" / "venv" / ".pyappexec_requirements_state").exists())

    def test_pyproject_installs_build_backend_package_offline(self):
        folder, ini = self.case("editable package", new_venv=True, options={
            "requirements_file": "pyproject.toml", "exec_app_path": "", "exec_module": "local_fixture",
        })
        # An in-tree backend exercises real pip build isolation without an index or setuptools.
        (folder / "pyproject.toml").write_text(
            "[build-system]\nrequires = []\nbuild-backend = 'backend'\nbackend-path = ['.']\n"
            "[project]\nname = 'local-fixture'\nversion = '1.0'\n"
        )
        (folder / "backend.py").write_text(
            "from pathlib import Path\n"
            "from zipfile import ZipFile\n"
            "def build_editable(wheel_directory, config_settings=None, metadata_directory=None):\n"
            "    wheel = 'local_fixture-1.0-py3-none-any.whl'\n"
            "    info = 'local_fixture-1.0.dist-info/'\n"
            "    with ZipFile(Path(wheel_directory) / wheel, 'w') as archive:\n"
            "        archive.writestr('local_fixture.pth', str(Path.cwd() / 'sources') + '\\n')\n"
            "        archive.writestr(info + 'METADATA', 'Metadata-Version: 2.1\\nName: local-fixture\\nVersion: 1.0\\n')\n"
            "        archive.writestr(info + 'WHEEL', 'Wheel-Version: 1.0\\nRoot-Is-Purelib: true\\nTag: py3-none-any\\n')\n"
            "        archive.writestr(info + 'RECORD', '')\n"
            "    return wheel\n"
        )
        (folder / "sources").mkdir()
        module = folder / "sources" / "local_fixture.py"
        module.write_text("print('BACKEND_INSTALLED')\n")
        result = self.launch(folder, ini)
        assert_ok(result)
        self.assertIn("BACKEND_INSTALLED", result.stdout)
        module.write_text("print('EDITABLE_SOURCE_UPDATED')\n")
        again = self.launch(folder, ini)
        assert_ok(again)
        self.assertIn("EDITABLE_SOURCE_UPDATED", again.stdout)
        self.assertIn("already installed", again.stdout)

    def test_invalid_project_and_entry_points_stop_before_setup(self):
        for index, (options, content, message) in enumerate((
            ({"exec_module": "also_a_module"}, "", "exactly one"),
            ({"exec_app_path": "", "exec_module": "-c"}, "", "exec_module"),
            ({"exec_app_path": "", "exec_entry_point": "missing"}, "[project]\n", "missing"),
            ({}, "[project\n", "Invalid pyproject.toml"),
            ({}, "[project]\ndependencies = 'pip'\n", "dependencies"),
            ({"python_version": "3.10-3.12"}, "[project]\nrequires-python = '>=3.13'\n", "requires-python"),
        )):
            with self.subTest(case=index):
                folder, ini = self.case(f"invalid-project-{index}", new_venv=True,
                                        options={"requirements_file": "pyproject.toml", **options})
                (folder / "pyproject.toml").write_text(content or "[project]\n")
                failed = self.launch(folder, ini, "--no-python-install")
                self.assertNotEqual(failed.returncode, 0, failed.stdout)
                self.assertIn(message, failed.stdout)
                self.assertFalse((folder / "state" / "venv").exists())

    def test_python_version_pins_and_ranges(self):
        major, minor, patch = sys.version_info[:3]
        series = f"{major}.{minor}"
        exact = f"{series}.{patch}"
        next_series = f"{major}.{minor + 1}"
        for index, expression in enumerate((exact, "==" + exact, series, f"{major}.8 - {series}",
                                           f">= {series}, < {next_series}", f">=3.8,<={exact}")):
            with self.subTest(expression=expression):
                folder, ini = self.case(f"version-match-{index}", options={"python_version": expression})
                if index == 0:
                    ini.write_text(ini.read_text().replace("python_min_ver = 3.8\n", ""))
                result = self.launch(folder, ini, "--no-python-install")
                assert_ok(result)
                self.assertIn("APP_RAN", result.stdout)

    def test_python_version_rejects_incompatible_venv_and_selected_interpreter(self):
        major, minor, patch = sys.version_info[:3]
        series = f"{major}.{minor}"
        exact = f"{series}.{patch}"
        for index, expression in enumerate((f"{series}.{patch + 1}", f"<{series}", f">{exact}",
                                           f"3.8-{major}.{minor - 1}", f">={major}.{minor + 1}")):
            with self.subTest(expression=expression):
                folder, ini = self.case(f"version-mismatch-{index}", options={"python_version": expression})
                result = self.launch(folder, ini, "--python", sys.executable, "--no-python-install")
                self.assertNotEqual(result.returncode, 0, result.stdout)
                self.assertIn(expression, result.stdout)
                self.assertNotIn("APP_RAN", result.stdout)
                self.assertTrue((self.shared_venv / "pyvenv.cfg").exists())

    def test_invalid_python_constraints_fail_before_provisioning(self):
        for index, expression in enumerate(("3.12-3.10", ">=3.12,<3.12", "3.10.1-3.10.0",
                                           "3.10rc1", "=>3.10", "3.10.1.2", ">=3.10,", "3..10")):
            with self.subTest(expression=expression):
                folder, ini = self.case(f"bad-version-{index}", new_venv=True,
                                        options={"python_version": expression})
                result = self.launch(folder, ini, "--no-python-install")
                self.assertNotEqual(result.returncode, 0, result.stdout)
                self.assertIn("python_version", result.stdout)
                self.assertFalse((folder / "state" / "venv").exists())

    def test_explicit_python_selection_is_used_and_can_be_retried(self):
        folder, ini = self.case("explicit-python", new_venv=True)
        invalid = folder / ("missing interpreter" + SUFFIX)
        failed = self.launch(folder, ini, "--python", str(invalid))
        self.assertNotEqual(failed.returncode, 0, failed.stdout)
        self.assertIn("selected interpreter", failed.stdout)
        self.assertFalse((folder / "state" / "python-runtime").exists())
        self.assertFalse((folder / "state" / "venv").exists())

        result = self.launch(folder, ini, "--python", sys.executable, "--no-python-install")
        assert_ok(result)
        self.assertIn("APP_RAN", result.stdout)
        # An explicit selection must still be honored when an existing
        # compatible virtual environment is present.
        failed = self.launch(folder, ini, "--python=" + str(invalid))
        self.assertNotEqual(failed.returncode, 0, failed.stdout)
        self.assertTrue((folder / "state" / "venv" / "pyvenv.cfg").is_file())

    def test_managed_python_requires_a_verified_runtime_archive(self):
        folder = self.root / "invalid-managed-python"
        folder.mkdir()
        archive = folder / "runtime.zip"
        with zipfile.ZipFile(archive, "w") as output:
            output.writestr("python/placeholder.txt", "no interpreter here")
        ini = project(folder, options={
            "python_auto_install": "false",
            "python_install_url": archive.as_uri(),
            "python_install_sha256": "0" * 64,
        })
        failed = self.launch(folder, ini, "--managed-python")
        self.assertNotEqual(failed.returncode, 0, failed.stdout)
        self.assertIn("SHA-256 checksum does not match", failed.stdout)
        runtime = folder / "state" / "python-runtime"
        self.assertFalse(list(runtime.glob("python-*")))
        self.assertFalse(list(runtime.glob(".stage*")))
        ini.write_text(ini.read_text().replace("0" * 64, hashlib.sha256(archive.read_bytes()).hexdigest()))
        failed = self.launch(folder, ini, "--managed-python")
        self.assertNotEqual(failed.returncode, 0, failed.stdout)
        self.assertIn("expected Python executable", failed.stdout)
        self.assertFalse(list(runtime.glob("python-*")))
        self.assertFalse(list(runtime.glob(".stage*")))
        self.assertFalse((folder / "state" / "venv").exists())

    @unittest.skipUnless(os.environ.get("PYAPPEXEC_TEST_MANAGED_PYTHON_ARCHIVE"),
                         "Requires a local portable CPython archive for this architecture")
    def test_managed_python_installation_and_offline_reuse(self):
        archive = Path(os.environ["PYAPPEXEC_TEST_MANAGED_PYTHON_ARCHIVE"]).resolve()
        folder, ini = self.case("managed-runtime", new_venv=True, options={
            "python_auto_install": "false",
            "python_version": ">=3.8,<4.0",
            "python_install_url": archive.as_uri(),
            "python_install_sha256": hashlib.sha256(archive.read_bytes()).hexdigest(),
            "requirements_file": "requirements.txt",
        }, script="import sys\nprint('APP_RAN', sys.base_prefix)\n")
        (folder / "requirements.txt").write_text("# no network dependencies\n", encoding="utf-8")
        result = self.launch(folder, ini, "--managed-python")
        assert_ok(result)
        self.assertIn("Managed Python", result.stdout)
        self.assertIn("APP_RAN", result.stdout)
        self.assertIn("python-runtime", result.stdout)
        runtime = folder / "state" / "python-runtime"
        self.assertEqual(len(list(runtime.glob("python-*"))), 1)
        assert_ok(self.launch(folder, ini, "--reset-venv"))
        # The installed interpreter must remain usable after resetting the venv,
        # without accessing the original download or creating another runtime.
        ini.write_text(ini.read_text().replace(archive.as_uri(), (folder / "unavailable.zip").as_uri()))
        result = self.launch(folder, ini, "--managed-python")
        assert_ok(result)
        self.assertIn("APP_RAN", result.stdout)
        self.assertNotIn("Downloading", result.stdout)
        self.assertEqual(len(list(runtime.glob("python-*"))), 1)

        # Tightening the constraint must reject both the cached runtime and
        # the same interpreter freshly extracted from a verified archive.
        ini.write_text(ini.read_text().replace(">=3.8,<4.0", "<3.8")
                       .replace((folder / "unavailable.zip").as_uri(), archive.as_uri()))
        failed = self.launch(folder, ini, "--managed-python")
        self.assertNotEqual(failed.returncode, 0, failed.stdout)
        self.assertIn("does not satisfy <3.8", failed.stdout)
        self.assertNotIn("APP_RAN", failed.stdout)
        self.assertEqual(len(list(runtime.glob("python-*"))), 1)
        self.assertFalse(list(runtime.glob(".stage*")))
        self.assertTrue((folder / "state" / "venv" / "pyvenv.cfg").exists())

    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux package-manager simulation")
    def test_missing_python_is_installed_and_cache_is_refreshed(self):
        folder, ini = self.case("missing-python", new_venv=True)
        tools = folder / "tools"
        tools.mkdir()
        actual = Path(sys.executable).resolve()
        minimum = ".".join(map(str, sys.version_info[:3]))
        ini.write_text(ini.read_text().replace("python_min_ver = 3.8", f"python_min_ver = {minimum}"))
        for name, content in {
            "apt-cache": f"printf 'Candidate: {minimum}\\n'\n",
            "apt-get": f"if [ \"$1\" = install ]; then /bin/ln -s '{actual}' '{tools / 'python3'}'; fi\n",
            "sudo": 'exec "$@"\n'
        }.items():
            path = tools / name
            path.write_text("#!/bin/sh\n" + content)
            path.chmod(0o755)
        env = dict(self.env, PATH=str(tools))
        env.pop("PYAPPEXEC_PYTHON")
        assert_ok(self.launch(folder, ini, env=env))
        self.assertTrue((tools / "python3").exists())

    @unittest.skipIf(os.name == "nt", "POSIX interpreter shim")
    def test_compatible_alternative_and_space_in_interpreter_path(self):
        folder, ini = self.case("python-selection", new_venv=True)
        paths = folder / "Python Interpreters"
        paths.mkdir()
        old = paths / "python3"
        old.write_text('#!/bin/sh\nprintf "3.7.0\\n%s\\n" "$0"\n')
        old.chmod(0o755)
        (paths / "python").symlink_to(Path(sys.executable).resolve())
        env = dict(self.env, PATH=str(paths))
        env.pop("PYAPPEXEC_PYTHON")
        assert_ok(self.launch(folder, ini, env=env))

    def test_nested_requirements_changes(self):
        folder, ini = self.case("nested-requirements", new_venv=True,
                                options={"requirements_file": "requirements.txt"})
        (folder / "requirements.txt").write_text("-r nested.txt\n")
        (folder / "nested.txt").write_text("# empty\n")
        assert_ok(self.launch(folder, ini))
        (folder / "nested.txt").write_text("pyappexec-regression-unavailable-fixture==0.0.0\n")
        failed = self.launch(folder, ini)
        self.assertNotEqual(failed.returncode, 0, failed.stdout)
        self.assertNotIn("requirements file unchanged", failed.stdout)

    def test_concurrent_first_launches(self):
        folder, ini = self.case("concurrent", new_venv=True)
        processes = [subprocess.Popen([str(self.cli), "--config", str(ini)],
                                      cwd=folder, env=self.env, stdout=subprocess.PIPE,
                                      stderr=subprocess.STDOUT, text=True) for _ in range(2)]
        try:
            output = [process.communicate(timeout=90)[0] for process in processes]
            for process, text in zip(processes, output):
                self.assertEqual(process.returncode, 0, text)
                self.assertIn("APP_RAN", text)
            self.assertEqual(sum(text.count("Creating virtual environment") for text in output), 1)
        finally:
            for process in processes:
                if process.poll() is None:
                    process.kill()
                    process.wait()

    def test_archive_verification_path_priority_and_offline_cache(self):
        folder = self.root / "tool-install"
        folder.mkdir()
        archive, executable, digest = self.tool_archive(folder)
        inherited = folder / "old-bin"
        inherited.mkdir()
        shutil.copy2(binary("pyappexec_fixture_tool_v1"), inherited / executable)
        ini = project(folder, options={"virtual_env_dir": str(self.shared_venv)},
                      requirements=self.req(archive, executable, digest),
                      script=f"import subprocess; print(subprocess.check_output([{executable!r}], text=True))\n")
        env = dict(self.env, PATH=str(inherited) + os.pathsep + self.env.get("PATH", ""))
        result = self.launch(folder, ini, env=env)
        assert_ok(result)
        self.assertIn("FixtureTool 2.0.0", result.stdout)
        # Remove the installed tree so a cached archive must provision it again.
        data = folder / "state" / "distrib"
        shutil.rmtree(data / archive.stem)
        archive.unlink()
        result = self.launch(folder, ini, env=env)
        assert_ok(result)
        self.assertIn("FixtureTool 2.0.0", result.stdout)

    def test_checksum_and_archive_traversal(self):
        for case, unsafe in (("bad-checksum", False), ("unsafe-archive", True)):
            folder = self.root / case
            folder.mkdir()
            archive, executable, digest = self.tool_archive(folder, unsafe=unsafe)
            if not unsafe:
                digest = "0" * 64
            ini = project(folder, options={"virtual_env_dir": str(self.shared_venv)},
                          requirements=self.req(archive, executable, digest))
            result = self.launch(folder, ini)
            self.assertNotEqual(result.returncode, 0, result.stdout)
            self.assertNotIn("APP_RAN", result.stdout)
            self.assertFalse(list(folder.rglob("outside.txt")))

    def test_missing_required_tool_fails(self):
        folder, ini = self.case("missing-tool", requirements=
            "requirement_1 = RequiredTool\n"
            "requirement_1_version_check_command = unreal_pyappexec_fixture --version\n")
        result = self.launch(folder, ini)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertNotIn("APP_RAN", result.stdout)

    def gui_fixture(self, folder):
        launcher = folder / ("launcher" + SUFFIX)
        shutil.copy2(self.gui, launcher)
        env = dict(self.env)
        if os.name == "nt":
            for dll in self.gui.parent.glob("*.dll"):
                shutil.copy2(dll, folder / dll.name)
        else:
            env["QT_QPA_PLATFORM"] = "offscreen"
            runtime = self.root / "qt-runtime"
            runtime.mkdir(mode=0o700, exist_ok=True)
            env["XDG_RUNTIME_DIR"] = str(runtime)
        return launcher, env

    def test_recovery_clear_cache_is_scoped_and_never_launches(self):
        folder, ini = self.case("clear cache", new_venv=True,
                                script="from pathlib import Path\nPath('unexpected').touch()\n")
        state = folder / "state"
        cache = state / "distrib"
        cache.mkdir(parents=True)
        (cache / ".pyappexec-owner").write_text("REVIEW0001\n")
        tool = cache / "tool" / "bin"
        tool.mkdir(parents=True)
        keep = [tool / "installed", cache / "manual.zip", cache / "tool.pyappexec.lock",
                state / ".pyappexec_app.log", state / "venv" / "custom",
                state / "python-runtime" / "keep", folder / "distrib" / "tool.zip"]
        for path in keep:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("keep")
        file = cache / "tool.zip"
        file.write_bytes(b"corrupt download")
        receipt = cache / "tool.zip.pyappexec-sha256"
        receipt.write_bytes(b"https://example.invalid/tool.zip\n" + b"0" * 64 + b"\n")
        second = cache / "second.zip"
        second.write_bytes(b"fixture")
        second_receipt = cache / ("second.zip" + ".pyappexec-sha256")
        second_receipt.write_bytes(b"invalid\r\n" + b"1" * 64 + b"\r\n")
        unrelated = cache / "manual.zip.pyappexec-sha256"
        unrelated.write_text("unrelated metadata\n")
        original = ini.read_bytes()
        for _ in range(2):
            assert_ok(self.launch(folder, ini, "--clear-cache"))
            self.assertFalse(file.exists())
            self.assertFalse(receipt.exists())
            self.assertFalse(second.exists())
            self.assertFalse(second_receipt.exists())
            self.assertFalse((folder / "unexpected").exists())
            self.assertEqual(ini.read_bytes(), original)
            self.assertEqual(unrelated.read_text(), "unrelated metadata\n")
            for path in keep:
                self.assertEqual(path.read_text(), "keep")

        file.write_bytes(b"other app")
        receipt.write_bytes(b"invalid\n" + b"0" * 64)
        (cache / ".pyappexec-owner").write_text("OTHER99999\n")
        failed = self.launch(folder, ini, "--clear-cache")
        self.assertNotEqual(failed.returncode, 0, failed.stdout)
        self.assertEqual(file.read_bytes(), b"other app")
        self.assertTrue(receipt.exists())

    def test_recovery_repair_rebuilds_and_restores_after_failed_dependencies(self):
        folder, ini = self.case("repair environment", new_venv=True, options={
            "requirements_file": "requirements.txt", "exec_app_args": '"configured arg"',
        }, script="import sys\nfrom pathlib import Path\n"
                  "print('VENV_OK', sys.argv[1:])\nPath('started').touch()\n")
        requirements = folder / "requirements.txt"
        requirements.write_text("# local fixture\n")
        assert_ok(self.launch(folder, ini))
        venv = folder / "state" / "venv"
        original = ini.read_bytes()
        sentinel = venv / "old environment"
        sentinel.write_text("original")
        (folder / "started").unlink()
        requirements.write_text("pyappexec-regression-unavailable-fixture==0.0.0\n")
        failed = self.launch(folder, ini, "--repair-venv", "--no-python-install")
        self.assertNotEqual(failed.returncode, 0, failed.stdout)
        self.assertEqual(sentinel.read_text(), "original")
        self.assertFalse((folder / "started").exists())
        requirements.write_text("# repaired\n")
        repaired = self.launch(folder, ini, "--repair-venv", "--no-python-install", "--", "original arg")
        assert_ok(repaired)
        self.assertIn("VENV_OK ['configured arg', 'original arg']", repaired.stdout)
        self.assertTrue((folder / "started").exists())
        self.assertFalse(sentinel.exists())
        self.assertTrue((venv / "pyvenv.cfg").exists())
        self.assertEqual(ini.read_bytes(), original)

    def test_recovery_rejects_unmanaged_virtual_environment(self):
        folder, ini = self.case("unmanaged environment")
        marker = self.shared_venv / "pyvenv.cfg"
        initial = marker.read_bytes()
        failed = self.launch(folder, ini, "--repair-venv", "--no-python-install")
        self.assertNotEqual(failed.returncode, 0, failed.stdout)
        self.assertEqual(marker.read_bytes(), initial)

    def test_gui_handoff_keeps_the_application_running_after_the_launcher_exits(self):
        if self.gui is None or (os.name != "nt" and not sys.platform.startswith("linux")):
            self.skipTest("Requires the Windows or Linux GUI build")
        folder, ini = self.case("gui handoff", options={
            "GUI": "true", "GUI_CLOSE_AFTER_LAUNCH": "true",
            "GUI_CLI_HIDE_AFTER_SUCCESS": "false", "exec_app_args": '"configured arg"',
        }, script="import os, sys, time\n"
                  "from pathlib import Path\n"
                  "print('APP_STDOUT')\nprint('APP_STDERR', file=sys.stderr)\n"
                  "Path('started').write_text(repr(sys.argv[1:]))\n"
                  "deadline = time.monotonic() + 45\n"
                  "while not Path('release').exists() and time.monotonic() < deadline:\n"
                  "    time.sleep(0.05)\n"
                  "print('AFTER_HANDOFF')\nPath('finished').write_text('ok')\n")
        launcher, env = self.gui_fixture(folder)
        args = ["--version", "", "argument with spaces"]
        process = subprocess.Popen([str(launcher), "--config", str(ini), "--", *args],
                                   cwd=folder, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                   start_new_session=os.name != "nt")
        try:
            output, _ = process.communicate(timeout=35)
            self.assertEqual(process.returncode, 0, output)
            self.assertEqual((folder / "started").read_text(), repr(["configured arg", *args]))
            self.assertFalse((folder / "finished").exists())
            self.assertFalse((folder / "state" / ".pyappexec_gui_pref").exists())
        finally:
            (folder / "release").touch()
            if process.poll() is None:
                if os.name == "nt":
                    process.terminate()
                else:
                    os.killpg(process.pid, signal.SIGTERM)
                process.wait(timeout=10)
        deadline = time.monotonic() + 10
        app_log = folder / "state" / ".pyappexec_app.log"
        output = ""
        while time.monotonic() < deadline:
            output = app_log.read_text()
            if (folder / "finished").exists() and "AFTER_HANDOFF" in output:
                break
            time.sleep(0.1)
        self.assertTrue((folder / "finished").exists())
        for marker in ("APP_STDOUT", "APP_STDERR", "AFTER_HANDOFF"):
            self.assertIn(marker, output)

    def test_gui_handoff_keeps_recovery_available_on_startup_failure(self):
        if self.gui is None or (os.name != "nt" and not sys.platform.startswith("linux")):
            self.skipTest("Requires the Windows or Linux GUI build")
        folder, ini = self.case("gui failure", options={
            "GUI": "true", "GUI_CLOSE_AFTER_LAUNCH": "true",
            "GUI_CLI_HIDE_AFTER_SUCCESS": "true",
        }, script="import sys\nprint('EARLY_FAILURE', file=sys.stderr)\nsys.exit(23)\n")
        launcher, env = self.gui_fixture(folder)
        process = subprocess.Popen([str(launcher), "--config", str(ini)], cwd=folder, env=env,
                                   stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT,
                                   start_new_session=os.name != "nt")
        try:
            log = folder / ".pyappexec_gui.log"
            deadline = time.monotonic() + 30
            while time.monotonic() < deadline and process.poll() is None:
                if log.exists() and "startup failed" in log.read_text(errors="replace"):
                    break
                time.sleep(0.1)
            self.assertIsNone(process.poll())
            self.assertIn("startup failed", log.read_text(errors="replace"))
            self.assertIn("EARLY_FAILURE", (folder / "state" / ".pyappexec_app.log").read_text())
            self.assertFalse((folder / "state" / ".pyappexec_gui_pref").exists())
            if os.name == "nt":
                self.wait_for_native_recovery(process)
                self.close_native_window(process)
                self.assertEqual(process.wait(timeout=10), 23)
        finally:
            if process.poll() is None:
                if os.name == "nt":
                    process.terminate()
                else:
                    os.killpg(process.pid, signal.SIGTERM)
                process.wait(timeout=10)

    def test_gui_uses_requested_configuration_and_captures_log(self):
        if self.gui is None:
            self.skipTest("Headless build")
        # Linux uses Qt's offscreen plugin; Windows uses the native desktop.
        if os.name != "nt" and not sys.platform.startswith("linux"):
            self.skipTest("Requires the Linux or Windows GUI test environment")
        default, _ = self.case("gui-default", script=
            "from pathlib import Path; Path('default-ran').write_text('yes')\n")
        requested, ini = self.case("gui-requested", options={
            "GUI": "true", "log_console": "false", "log_level": "off",
            "GUI_CLI_HIDE_AFTER_SUCCESS": "true",
        }, script="from pathlib import Path\nimport sys\n"
                  "Path('requested-ran').write_text(repr(sys.argv[1:]), encoding='utf-8')\n"
                  "print('REQUESTED_APP_RAN')\n"
                  "print('STDERR_MARK', file=sys.stderr)\n", config_name="custom.ini")
        launcher, env = self.gui_fixture(default)
        forwarded = ["--version", "", "argument with spaces", 'quote"slash\\', "føø"]
        with (requested / "launcher-output.txt").open("w") as output:
            process = subprocess.Popen([str(launcher), "--config", str(ini), "--python", sys.executable, "--", *forwarded],
                                       cwd=requested, env=env, stdout=output, stderr=subprocess.STDOUT,
                                       start_new_session=os.name != "nt")
            try:
                deadline = time.monotonic() + 30
                log = requested / ".pyappexec_gui.log"
                while time.monotonic() < deadline and process.poll() is None:
                    if log.exists():
                        contents = log.read_text(encoding="utf-8", errors="replace")
                        if "REQUESTED_APP_RAN" in contents and "STDERR_MARK" in contents:
                            break
                    time.sleep(0.1)
                self.assertFalse((default / "default-ran").exists())
                self.assertEqual((requested / "requested-ran").read_text(encoding="utf-8"), repr(forwarded))
                contents = log.read_text(encoding="utf-8")
                self.assertIn("REQUESTED_APP_RAN", contents)
                self.assertIn("STDERR_MARK", contents)
                if os.name == "nt":
                    self.close_native_window(process)
                    self.assertEqual(process.wait(timeout=10), 0)
                    preference = requested / "state" / ".pyappexec_gui_pref"
                    self.assertEqual(preference.read_text(), "suppress_gui=1\n")
            finally:
                if process.poll() is None:
                    if os.name == "nt":
                        process.terminate()
                    else:
                        os.killpg(process.pid, signal.SIGTERM)
                    process.wait(timeout=10)

    @unittest.skipUnless(os.name == "nt", "Windows recovery buttons and confirmation dialogs")
    def test_gui_cache_cleanup_stays_open_then_repair_launches(self):
        if self.gui is None:
            self.skipTest("Headless build")
        import ctypes
        from ctypes import wintypes

        folder, ini = self.case("gui-repair", new_venv=True, options={
            "GUI": "true", "GUI_CLOSE_AFTER_LAUNCH": "true", "GUI_CLI_HIDE_AFTER_SUCCESS": "true",
            "python_auto_install": "false", "python_executable": str(self.root / "missing.exe"),
        }, script="from pathlib import Path\nPath('ran').touch()\n")
        state = folder / "state"
        cache = state / "distrib"
        cache.mkdir(parents=True)
        (cache / ".pyappexec-owner").write_text("REVIEW0001")
        archive = cache / "fixture.zip"
        archive.write_bytes(b"old")
        (cache / "fixture.zip.pyappexec-sha256").write_bytes(b"invalid\n" + b"1" * 64)
        venv = state / "venv"
        venv.mkdir()
        (venv / ".pyappexec-owner").write_text("REVIEW0001")
        old = venv / "broken"
        old.touch()
        process = subprocess.Popen([self.gui, "--config", ini], cwd=folder, env=self.env,
                                   stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        user32 = ctypes.windll.user32
        user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
        user32.GetLastActivePopup.argtypes = [wintypes.HWND]
        user32.GetLastActivePopup.restype = wintypes.HWND

        def confirm_action(control):
            user32.PostMessageW(window, 0x0111, control, 0)
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                dialog = user32.GetLastActivePopup(window)
                if dialog and dialog != window and user32.IsWindowVisible(dialog):
                    # TaskDialog and its MessageBox fallback both use IDYES.
                    user32.PostMessageW(dialog, 0x0400 + 102, 6, 0)
                    user32.PostMessageW(dialog, 0x0111, 6, 0)
                    return
                time.sleep(0.1)
            self.fail("Recovery confirmation was not shown")

        try:
            window = self.wait_for_native_recovery(process)
            for control in (101, 105, 106, 107):
                button = user32.GetDlgItem(window, control)
                self.assertTrue(button and user32.IsWindowVisible(button) and user32.IsWindowEnabled(button))
            confirm_action(107)  # Clear Cache
            deadline = time.monotonic() + 30
            while archive.exists() and time.monotonic() < deadline:
                time.sleep(0.1)
            self.assertFalse(archive.exists(), (folder / ".pyappexec_gui.log").read_text(errors="replace"))
            self.wait_for_native_recovery(process)
            self.assertTrue(old.exists())
            self.assertFalse((folder / "ran").exists())
            self.assertFalse((state / ".pyappexec_gui_pref").exists())
            ini.write_text(ini.read_text().replace(str(self.root / "missing.exe"), sys.executable))
            confirm_action(106)  # Repair Environment
            self.assertEqual(process.wait(timeout=90), 0)
            self.assertFalse(old.exists())
            self.assertTrue((venv / "pyvenv.cfg").is_file())
            self.assertTrue((folder / "ran").exists())
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=10)

    @unittest.skipUnless(os.name == "nt", "Native Windows recovery controls")
    def test_gui_retries_after_python_selection_is_corrected(self):
        if self.gui is None:
            self.skipTest("Headless build")
        invalid = self.root / ("missing Python" + SUFFIX)
        folder, ini = self.case("gui-retry", options={
            "GUI": "true", "python_auto_install": "false", "python_executable": str(invalid),
        })
        with (folder / "launcher-output.txt").open("w") as output:
            process = subprocess.Popen([str(self.gui), "--config", str(ini)], cwd=folder, env=self.env,
                                       stdout=output, stderr=subprocess.STDOUT)
            try:
                window = self.wait_for_native_recovery(process)
                log = folder / ".pyappexec_gui.log"
                self.assertIn("selected interpreter", log.read_text(encoding="utf-8"))
                ini.write_text(ini.read_text().replace(str(invalid), sys.executable), encoding="utf-8")
                import ctypes
                from ctypes import wintypes
                user32 = ctypes.windll.user32
                user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
                user32.PostMessageW(window, 0x0111, 101, 0)  # Retry
                deadline = time.monotonic() + 40
                while time.monotonic() < deadline and process.poll() is None:
                    if "APP_RAN" in log.read_text(encoding="utf-8", errors="replace"):
                        break
                    time.sleep(0.1)
                self.assertIn("APP_RAN", log.read_text(encoding="utf-8"))
                self.close_native_window(process)
                self.assertEqual(process.wait(timeout=10), 0)
            finally:
                if process.poll() is None:
                    process.terminate()
                    process.wait(timeout=10)

    def wait_for_native_recovery(self, process):
        import ctypes
        from ctypes import wintypes

        user32 = ctypes.windll.user32
        user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
        user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
        user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
        user32.GetDlgItem.restype = wintypes.HWND
        user32.IsWindowVisible.argtypes = [wintypes.HWND]
        user32.IsWindowEnabled.argtypes = [wintypes.HWND]
        enum_callback = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline and process.poll() is None:
            launcher = None

            @enum_callback
            def visit(window, _):
                nonlocal launcher
                pid = wintypes.DWORD()
                user32.GetWindowThreadProcessId(window, ctypes.byref(pid))
                if pid.value == process.pid:
                    name = ctypes.create_unicode_buffer(64)
                    user32.GetClassNameW(window, name, len(name))
                    if name.value == "PyAppExec.Launcher":
                        launcher = window
                return True

            user32.EnumWindows(visit, 0)
            if launcher:
                retry = user32.GetDlgItem(launcher, 101)
                if retry and user32.IsWindowEnabled(launcher) and user32.IsWindowVisible(retry) and user32.IsWindowEnabled(retry):
                    return launcher
            time.sleep(0.1)
        self.fail("The native GUI did not offer a Retry action after the failed Python selection")

    def close_native_window(self, process):
        import ctypes
        from ctypes import wintypes

        user32 = ctypes.windll.user32
        user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
        user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
        user32.GetDlgItem.restype = wintypes.HWND
        user32.IsWindowEnabled.argtypes = [wintypes.HWND]
        user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
        enum_callback = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

        deadline = time.monotonic() + 10
        while time.monotonic() < deadline and process.poll() is None:
            windows = []

            @enum_callback
            def visit(window, _):
                pid = wintypes.DWORD()
                user32.GetWindowThreadProcessId(window, ctypes.byref(pid))
                if pid.value == process.pid:
                    close = user32.GetDlgItem(window, 1)  # IDOK
                    if close and user32.IsWindowEnabled(close):
                        windows.append(window)
                return True

            user32.EnumWindows(visit, 0)
            if windows:
                user32.PostMessageW(windows[0], 0x0010, 0, 0)  # WM_CLOSE
                return
            time.sleep(0.1)
        self.fail("The native GUI did not enable its Close button after the worker completed")


if __name__ == "__main__":
    unittest.main(verbosity=2)
