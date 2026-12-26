#!/usr/bin/env python3
"""Validate the tracked sample configuration without depending on local projects."""

import configparser
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main() -> int:
    parser = configparser.ConfigParser(interpolation=None)
    parser.read(ROOT / "pyappexec.ini", encoding="utf-8")
    for system in ("Linux", "Windows", "MacOS"):
        main_section = parser[f"{system}:main"]
        assert main_section.get("python_version") or main_section.get("python_min_ver"), system
        assert main_section.get("app_id"), system
        assert sum(bool(main_section.get(key)) for key in ("exec_app_path", "exec_module", "exec_entry_point")) == 1, system
        for key in ("gui", "log_console", "gui_cli_hide_after_success", "gui_close_after_launch"):
            if main_section.get(key):
                main_section.getboolean(key)
        requirements = parser[f"{system}:requirements"]
        indices = sorted(int(key.split("_")[1]) for key in requirements
                         if key.startswith("requirement_") and key.count("_") == 1)
        assert indices == list(range(1, len(indices) + 1)), system
    print("[ OK ] Tracked configuration structure is valid")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
