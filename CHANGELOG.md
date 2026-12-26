# Changelog

## [0.6.0] - 2026-12-26

### Launcher and installer

- Use native Win32 controls for the Windows launcher and installer. Windows builds embed helper scripts in executable resources and use Windows APIs for checksums. Upgrades remove previously managed Qt and GLib files.
- Choose **Update / Repair** to restore the launcher and runtime files while keeping the existing `pyappexec.ini`, application data and Python environment.
- Set `GUI_CLOSE_AFTER_LAUNCH = true` to close the setup window once the application starts. Immediate startup failures keep recovery actions available. Application output goes to `.pyappexec_app.log` after handoff.
- Use **Retry**, **Open Logs**, **Repair Environment** and **Clear Cache** after a failed launch. The CLI also supports `--repair-venv` and `--clear-cache`. If dependency installation fails during repair, PyAppExec restores the previous environment.

### Python setup and project support

- Automatically download and verify an app-managed Python interpreter on Windows and macOS when a compatible interpreter is missing. Linux can fall back to a managed runtime on supported architectures. Choose an interpreter in the GUI or pass `--python` on the command line.
- Set `python_version` to an exact patch, a minor series or a range such as `3.10-3.12`. Existing configurations can keep `python_min_ver`.
- Detect dependencies and scripts in `pyproject.toml`, check `requires-python` and launch modules or Python callables with `exec_module` or `exec_entry_point`.
- Run package entry points such as `demo_pkg/__main__.py` and `src/demo_pkg/__main__.py` with `python -m` so relative imports work.

## [0.5.0] - 2026-12-20

- Find a compatible Python interpreter more reliably, including when several versions are installed. Improved minimum-version checks and automatic Python installation on Linux.
- Repair incomplete or incompatible virtual environments and detect changes to included requirements and constraints files when installing Python packages.
- Protect existing project files during installation, updates, and uninstallation. Interrupted installations can be recovered, and the reset helper now removes the correct managed virtual environment.
- Choose the Python entry script and an optional requirements file in the installer. Projects without Python package dependencies can now be installed without creating an empty requirements file.
- Distribute the smaller **CLI-only** launcher on Windows, macOS, and Linux. The CLI can also be built without Qt.
- Launch the requested application reliably when selecting a configuration file in either GUI or CLI mode. Pass application arguments after `--`, use interactive terminal input, and receive the application's exit code.
- Improved handling of quoted configuration values, paths with spaces, and multiple environment variables. Setup can continue when the usual log directory is unavailable, and the GUI saves its combined output.
- Reuse cached downloads offline and configure SHA-256 checksums to verify downloaded tools. Archives are extracted and checked before replacing existing installations.
- Improved external tool detection, version checks, and executable search paths, with clearer errors when a required tool is unavailable.
- Create macOS installer and application bundles with deployed runtime libraries, improved signing checks, and a helper for creating DMG files.
- Updated documentation and automated build and regression tests for Linux, macOS, and Windows.
