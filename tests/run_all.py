#!/usr/bin/env python3
"""Run structure checks and native regression tests against a selected build."""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, help="Directory containing the freshly built executables")
    options = parser.parse_args()
    environment = os.environ.copy()
    if options.build_dir:
        environment["PYAPPEXEC_BUILD_DIR"] = str(options.build_dir.resolve())

    scripts = [
        "test_config_structure.py",
        "test_readthedocs_structure.py",
        "test_build_config.py",
        "test_runtime_regressions.py",
        "test_installer_regressions.py",
    ]
    failures = 0
    for script in scripts:
        print(f"\n=== Running {script} ===", flush=True)
        result = subprocess.run([sys.executable, str(ROOT / "tests" / script)],
                                cwd=ROOT, env=environment)
        failures += result.returncode != 0
    if failures:
        print(f"\n{failures} test group(s) failed.")
        return 1
    print("\nAll tests passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
