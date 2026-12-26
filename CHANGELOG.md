# Changelog

## [Unreleased]

- Add Open Logs, Repair Environment and Clear Cache alongside Retry in the Windows and Qt launchers. Preserve the previous environment if dependency setup fails.

- Let the bootstrap window close after application startup using `GUI_CLOSE_AFTER_LAUNCH`, with separate application output logging and recovery on immediate failure.

- Add Update / Repair to restore launchers and runtime files while preserving the existing pyappexec.ini and application state.

- Detect pyproject.toml dependencies and package scripts in the installer. Launch modules and named or direct Python callables from the managed environment.

- Support exact Python versions and inclusive ranges such as `python_version = 3.10-3.12` during interpreter selection, installation and virtual environment reuse.
- Run package entry points such as `demo_pkg/__main__.py` and `src/demo_pkg/__main__.py` with `python -m` so relative imports work in installer-generated projects.
- Automatically download a checksum-verified, application-managed Python interpreter when no compatible interpreter exists on Windows or macOS. Linux can also use a managed interpreter when package-manager installation is unavailable. The GUI provides interpreter selection, managed installation and retry actions, and the CLI supports explicit interpreter selection.
- Use native Win32 controls for the Windows launcher and installer. The Windows builds use native executable resources and system cryptography APIs for embedded scripts and checksums. Windows distributions contain the runtime dependencies used by the selected launcher, and upgrades remove previously managed Qt and GLib files.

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
