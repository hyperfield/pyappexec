"""Helpers for running freshly built binaries against isolated projects."""

from __future__ import annotations

import os
import platform
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SUFFIX = ".exe" if os.name == "nt" else ""
OS_PREFIX = {"Windows": "Windows", "Darwin": "MacOS"}.get(platform.system(), "Linux")


def binary(name: str, required: bool = True) -> Path | None:
    configured = os.environ.get("PYAPPEXEC_BUILD_DIR")
    candidates = [Path(configured)] if configured else [ROOT / "build" / "Release", ROOT / "build"]
    for folder in candidates:
        candidate = folder / (name + SUFFIX)
        if candidate.is_file():
            return candidate.resolve()
    if required:
        raise RuntimeError(f"Freshly built {name} is required. Set PYAPPEXEC_BUILD_DIR.")
    return None


def environment(root: Path) -> dict[str, str]:
    env = os.environ.copy()
    for key in ("PYTHONHOME", "PYTHONPATH", "VIRTUAL_ENV", "PYAPPEXEC_PYTHON"):
        env.pop(key, None)
    env.update(
        XDG_STATE_HOME=str(root / "logs"),
        XDG_DATA_HOME=str(root / "data"),
        XDG_CACHE_HOME=str(root / "cache"),
        LOCALAPPDATA=str(root / "localappdata"),
        APPDATA=str(root / "appdata"),
        PIP_NO_INDEX="1",
        PIP_DISABLE_PIP_VERSION_CHECK="1",
        PIP_CONFIG_FILE=os.devnull,
        PYAPPEXEC_PYTHON=sys.executable,
    )
    if platform.system() == "Darwin":
        # Isolate the child process's user Library directories.
        env["HOME"] = str(root / "test-home")
    return env


def project(root: Path, *, script: str = 'print("APP_RAN")\n',
            options: dict[str, str] | None = None, requirements: str = "",
            config_name: str = "pyappexec.ini") -> Path:
    root.mkdir(parents=True, exist_ok=True)
    (root / "main.py").write_text(script, encoding="utf-8")
    values = {
        "python_min_ver": "3.8",
        "app_id": "REVIEW0001",
        "python_app_dir": ".",
        "exec_app_path": "main.py",
        "config_root": "state",
        "GUI": "false",
        "log_console": "true",
        "log_level": "info",
    }
    values.update(options or {})
    ini = root / config_name
    ini.write_text(f"[{OS_PREFIX}:main]\n" +
                   "".join(f"{key} = {value}\n" for key, value in values.items()) +
                   f"\n[{OS_PREFIX}:requirements]\n{requirements}", encoding="utf-8")
    return ini


def run(args, *, cwd: Path, env: dict[str, str], input_text: str | None = None,
        timeout: int = 90) -> subprocess.CompletedProcess:
    return subprocess.run([str(arg) for arg in args], cwd=cwd, env=env,
                          input=input_text, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, encoding="utf-8",
                          errors="replace", timeout=timeout)


def assert_ok(result: subprocess.CompletedProcess):
    assert result.returncode == 0, result.stdout
