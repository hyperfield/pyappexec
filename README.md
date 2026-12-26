# PyAppExec ![Version](https://img.shields.io/badge/version-0.5.0-blue)

<div align="center">
  <img src="docs/logo-256.png" alt="PyAppExec logo" width="128" height="128">
</div>

PyAppExec is a cross-platform bootstrapper that prepares a Python application for end users. It locates (or installs) a suitable Python interpreter, provisions an isolated virtual environment, downloads any third-party tooling you bundle, installs Python dependencies, and finally launches your target script - all driven by a simple `.ini` file specification. For a friendlier setup flow, PyAppExec ships a companion installer with a graphical interface that auto-detects your project layout, copies the launcher into place, generates a tailored `.ini` you can fine-tune, and produces ready-to-ship launcher folders for Windows/Linux or a branded `.app` bundle with your icon on macOS.

<div align="center">
  <img src="resources/screenshots/pyappexec.gif" alt="PyAppExec launcher screencast" width="720">
</div>

- [Overview](#overview)
- [Key Features](#key-features)
- [How It Works](#how-it-works)
- [Repository Layout](#repository-layout)
- [Getting Started](#getting-started)
  - [Prerequisites](#prerequisites)
  - [Build](#build)
  - [Run](#run)
- [Configuration](#configuration)
  - [Main section](#main-section)
  - [Requirements section](#requirements-section)
  - [Example](#example)
- [Bundling External Artifacts](#bundling-external-artifacts)
- [Sample Application](#sample-application)
- [Development Notes](#development-notes)
- [Troubleshooting](#troubleshooting)
- [Changelog](CHANGELOG.md)
- [Contributing](#contributing)
- [License](#license)
- [Acknowledgements](#acknowledgements)

## Overview

Many Python applications require users to install Python, set up virtual environments, download extra outside dependencies, and install Python packages before they can run the app. PyAppExec automates those steps so you can distribute a native binary launcher alongside your Python project. Ship the PyAppExec binary, ship an `.ini` configuration that describes what the launcher should do, and PyAppExec takes care of the rest.

While PyInstaller, cx_Freeze and similar tools are excellent when you need a completely self-contained binary, PyAppExec deliberately lightens the shipped package, relegating the heavier dependency downloads to the end user’s machine during the first run. Unlike these “freezer” tools that bundle an entire Python runtime and all dependencies into a monolithic executable, PyAppExec keeps your Python project intact and simply orchestrates interpreter provisioning, virtual environments, and external tooling on the user’s machine. That makes updates faster (swap out your Python sources without rebuilding a frozen binary), reduces download size, and keeps the runtime transparent for power users who still want to inspect or modify the Python code.

## Key Features

- Detects the highest priority Python interpreter on the PATH and validates its version.
- Allows per-platform `.ini` sections so Windows, macOS, and Linux can point at platform-specific scripts, download URLs, and tooling.
- Automatically provisions a checksum-verified, application-managed Python runtime when a suitable interpreter is missing on Windows or macOS. Linux uses its supported package managers first and can fall back to a managed runtime on supported architectures.
- Creates or reuses a per-project virtual environment and keeps a lightweight state file to avoid redundant `pip install` runs.
- Installs dependencies from `requirements.txt` or `pyproject.toml` inside the application virtual environment.
- Downloads and, when possible, installs external tools, using integrity checks to avoid re-downloading unchanged files.
- Launches the target Python entry point after the environment is ready, with stdout/stderr feedback in the terminal.
- Accepts optional command-line arguments and environment overrides from the `.ini`.
- Ships with an optional GUI front-end that surfaces progress, embedded terminal output, and error dialogs.
- Includes a GUI installer plus packaging script that auto-detects project structure, generates a starter `.ini` for you to customize, and produces ready-to-share artifacts (launcher folders for Windows/Linux and a branded `.app` on macOS).
- Emits structured logs via `spdlog` so you can tail progress or integrate with external log collectors.
- Embeds helper Python scripts in native Windows resources or GLib resources on Linux and macOS.

## How It Works

1. PyAppExec reads `pyappexec.ini` and selects the `[<OS>:main]` and `[<OS>:requirements]` sections that match the current platform (`Linux`, `MacOS`, `Windows`).
2. It resolves relative paths against the directory that contains the `.ini` file.
3. If no suitable Python interpreter is found, PyAppExec downloads and verifies a compatible standalone CPython runtime from [python-build-standalone](https://github.com/astral-sh/python-build-standalone). It stores the runtime under the app's configuration root. Linux can use its supported system package managers first. Existing managed runtimes are reusable offline.
4. A virtual environment is created (or reused) at the configured location.
5. PyAppExec installs the selected Python dependencies. It checks the manifest, interpreter and installed packages on subsequent launches to skip redundant installation.
6. For each external requirement defined in the `.ini` file, PyAppExec checks whether it is already present and satisfies the minimum version. Missing dependencies are downloaded to the `distrib/` directory or installed via a custom command.
7. Finally, the target Python script is invoked using the virtual environment's interpreter.

## Repository Layout

```
.
├── CMakeLists.txt          # CMake build configuration for the C++ launcher
├── main.cpp                # Entry point that drives the CLI/GUI bootstrapper
├── include/                # Public headers shared between the CLI and GUI layers
├── lib/                    # Core launcher implementation (AppBootstrapper, utils, etc.)
├── gui/                    # Native Win32 and Qt Widgets front-ends
├── resources/              # Native Windows and GLib resource definitions
├── scripts/                # Source copies of the embedded helper scripts
├── LICENSE / README.md     # Project metadata and documentation
```

## Getting Started

### Prerequisites

To build the launcher you need:

- A C++20 toolchain (GCC 11+, Clang 13+, or MSVC 19.30+).
- CMake 3.16 or newer. Install `tomlplusplus` 3.4 locally for offline builds. Otherwise CMake fetches the checksum-pinned 3.4.0 header-only parser during configuration.
- `pkg-config` and the development headers for `gio-2.0` (GLib) on Linux and macOS. These provide `glib-compile-resources` and the GIO runtime. On macOS install them with `brew install glib libffi zlib`.
- Qt 6 (Widgets module) headers and libraries for GUI builds on Linux and macOS. Windows uses the native controls supplied by the Windows SDK.
- nlohmann/json headers for the installer (a header-only dependency).
- [spdlog](https://github.com/gabime/spdlog) (header-only logging library) for structured logging output.
- Boost with the Process headers **and** the Filesystem/System libraries (Boost.Process depends on the compiled `boost_filesystem` + `boost_system` pair on Linux).
- libcurl and libarchive development libraries for downloads and staged archive extraction.

### Build

#### Linux

Install the toolchain and development headers via your package manager before running CMake. Example commands:

- **Debian-based (Ubuntu, Mint, Pop!\_OS):**

  ```bash
  sudo apt update
  sudo apt install build-essential cmake pkg-config libglib2.0-dev qt6-base-dev libspdlog-dev libboost-dev libboost-filesystem-dev libboost-system-dev libcurl4-openssl-dev libarchive-dev nlohmann-json3-dev
  ```
  > If `cmake` reports `Could not find a package configuration file provided by "boost_filesystem"`, it means the `libboost-filesystem-dev` package is missing; install it alongside `libboost-dev` so Boost.Process can link against the filesystem/system libraries.

- **Fedora-based (Fedora, RHEL, CentOS Stream):**

  ```bash
  sudo dnf install @development-tools cmake pkgconf-pkg-config glib2-devel qt6-qtbase-devel spdlog-devel boost-devel libcurl-devel libarchive-devel json-devel
  ```

- **Arch-based (Arch, Manjaro, EndeavourOS):**

  ```bash
  sudo pacman -S --needed base-devel cmake pkgconf glib2 qt6-base spdlog boost curl libarchive nlohmann-json
  ```

After installing the dependencies, build with:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

#### macOS (Homebrew)

1. Install the dependencies:
   ```bash
   brew install glib libffi zlib boost qt spdlog curl libarchive nlohmann-json
   ```
   Homebrew's `pkg-config` should expose `gio-2.0` after those installs; if it does not, export `PKG_CONFIG_PATH="/opt/homebrew/opt/libffi/lib/pkgconfig:/opt/homebrew/lib/pkgconfig:/opt/homebrew/share/pkgconfig:$PKG_CONFIG_PATH"` (adjust the prefixes if needed) and rerun `pkg-config --modversion gio-2.0` to confirm it resolves to the Homebrew install.
2. Build:
   ```bash
   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
   cmake --build build --parallel
   ```
   Or run `scripts/build_macos.sh` to apply the `PKG_CONFIG_PATH` tweak automatically and build in one step.

#### Windows (MSVC + vcpkg)

1. Install [Visual Studio 2022](https://visualstudio.microsoft.com/downloads/) (Desktop development with C++) or the standalone Build Tools so `cl.exe`, the Windows SDK, and CMake integration are available.
2. Bootstrap [vcpkg](https://github.com/microsoft/vcpkg) and install the dependencies:
   ```powershell
   git clone https://github.com/microsoft/vcpkg.git C:\dev\vcpkg
   C:\dev\vcpkg\bootstrap-vcpkg.bat
   C:\dev\vcpkg\vcpkg.exe install spdlog boost-filesystem boost-process curl libarchive nlohmann-json --triplet x64-windows
   ```
3. Configure the project from a “x64 Native Tools Command Prompt for VS” (or Developer PowerShell) so MSVC is on `PATH`:
   ```powershell
   cmake -S . -B build `
         -DCMAKE_BUILD_TYPE=Release `
         -DCMAKE_TOOLCHAIN_FILE=C:/dev/vcpkg/scripts/buildsystems/vcpkg.cmake `
         -DVCPKG_TARGET_TRIPLET=x64-windows
   cmake --build build --parallel
   ```
   > Windows GUI builds use Win32 common controls and the C++ workload's Windows SDK. The Windows installer-only build requires the nlohmann/json headers and Windows SDK. Use a fresh build directory when upgrading from a Qt-based Windows build to avoid stale runtime files. The installer copies the DLLs actually imported by the selected launcher.
   > If you run the PowerShell helper (`scripts/build_windows.ps1`) from the Developer shell, first relax the session policy with `Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass` so the script can execute.

Windows builds embed the Python helper in an executable resource. On Linux and macOS, the build generates `resources.c` from `resources/resources.xml` using `glib-compile-resources`. Ensure that tool is discoverable on your `PATH`.

Use `-DBUILD_LAUNCHER=OFF` or `-DBUILD_INSTALLER=OFF` to selectively build the launchers or installer. To build just the CLI without Qt, configure with:

```bash
cmake -S . -B build-cli -DBUILD_GUI_LAUNCHER=OFF -DBUILD_INSTALLER=OFF
cmake --build build-cli --parallel
```

### Run

After building, run the launcher from the project root:

```bash
./build/pyappexec
```

PyAppExec first looks for `pyappexec.ini` alongside the executable, then alongside a non-bundled macOS project launcher, then in the current directory. Pass `--config /path/to/pyappexec.ini` to select a different file explicitly. Relative overrides resolve against the directory from which you invoked the launcher.

On macOS, if you distribute PyAppExec inside an `.app` bundle, launch flags (for example `--reset-gui`) only work when you either run the embedded binary directly (`Your.app/Contents/MacOS/YourBinary --reset-gui`) or insert `--args` when using Finder/`open` (`open Your.app --args --reset-gui`). Anything after the `.app` path without `--args` is treated as a document, so PyAppExec never sees the flag.

**Useful flags**

- `--config /path/to/pyappexec.ini` - override the config discovery logic described above.
- `--reset-gui` - clear the persisted hide-GUI preference.
- `--repair-venv` - rebuild the app-owned virtual environment, reinstall configured dependencies and run the application.
- `--clear-cache` - remove the app's cached download archives and their checksums, then exit.
- `--reset-venv` - remove the configured managed virtual environment and exit. Close the running Python application before resetting it.
- `--no-gui` - run in the terminal.
- `--python /path/to/python` - use a particular interpreter when creating or repairing the virtual environment.
- `--managed-python` - use or download an interpreter managed by PyAppExec for this run.
- `--no-python-install` - use existing interpreters and virtual environments without attempting a Python installation.
- `--` - pass subsequent arguments directly to the Python application, including its own `--help` or `--version` options.
- `--help` - print a brief overview of PyAppExec and the available flags.
- `--version` - print version/author/years/repo.

**CLI vs GUI binaries**

- GUI binaries: `pyappexec` and `pyappexec_installer` (Win32 subsystem on Windows). Use these for normal double-click/Start Menu usage; CLI flags are only visible when launched from a console.
- CLI binary: `pyappexec_cli` (console subsystem). Use this for terminal/automation; it supports `--help`, `--version`, and the launcher flags above. GUI output is suppressed for `--help`/`--version` on the CLI build.

### PyAppExec Installer

PyAppExec ships with an optional graphical installer that can scaffold a launcher/INI for an existing Python project. Build it via `cmake --build build --parallel --target pyappexec_installer` (or leave `-DBUILD_INSTALLER=ON`, which is the default). The installer stages changes, tracks installed artifacts and checks for filename conflicts. It allows you to:

- Browse to a Python project root to detect scripts, package commands and dependency files.
- Pick an application name and the name of the copied launcher binary (the PyAppExec executable is copied and renamed accordingly).
- Choose the CLI-only launcher on Linux, Windows or macOS to distribute the command-line bootstrapper.
- On macOS, optionally provide a high-resolution PNG/ICNS icon (otherwise the default PyAppExec icon is used) and the installer will bake it into the generated `.app` bundle.
- Generate a starter `pyappexec.ini` for Linux/Windows/macOS with the common defaults (including the “hide GUI after successful runs” flag).
- Open the generated INI in your default editor so you can tweak paths before shipping (the installer simply provides a solid baseline).

#### Updating or repairing an existing installation

Close the running application. Open the new installer, select the project directory containing `pyappexec.ini`, then choose **Update / Repair**. You can use the same action to restore a missing launcher or runtime file.

The installer keeps the original INI byte for byte, including comments, custom sections and platform-specific settings. It preserves application state, the Python environment and project files. With a current installation manifest it restores the recorded launcher name and GUI or CLI mode. For older installations, check the launcher name and CLI preference before continuing. The installer refuses to replace conflicting unrelated files.

Use **Install** to regenerate the INI from the form. This requires confirmation when a configuration already exists. If the INI is missing, restore a backup or use **Install** to create a new one.

**Packaging the installer as a macOS `.app`**

- Run `./scripts/package_installer_app.sh` to produce `dist/PyAppExec_Installer.<version>.<arch>.app`. The script builds the installer and reusable GUI and CLI launcher bundles, deploys their runtime dependencies with `macdeployqt`, and verifies the resulting code signature. Set `CODESIGN_IDENTITY` to use your signing certificate. macOS distribution may additionally require notarization.
- Distribute `PyAppExec_Installer…app` directly to customers. When they launch it, they can browse to their Python project, (optionally) supply an icon, and the installer will drop the PyAppExec launcher + `pyappexec.ini` alongside the project, ready for redistribution on Linux, Windows, or macOS.
- On macOS/Linux, the installer drops a `reset_pyappexec.command`/`reset_pyappexec.sh` helper next to the INI/launcher. It invokes the launcher’s `--reset-venv` option, which uses the same path resolution and ownership checks as provisioning.
- On macOS, you can opt to create a self-contained `.app` that embeds your Python project under `Contents/Resources/app`, the launcher, and `pyappexec.ini` (rewritten to point at the bundled sources). The installer attempts an ad-hoc codesign; set `CODESIGN_IDENTITY` to sign with your certificate.

### Quick start (bundling your Python app)

1. Copy your built `pyappexec` binary and a tailored `pyappexec.ini` into the root of the Python application you plan to ship (the repo’s `pyappexec.ini` shows the recommended layout where every path is relative to the INI). Rename the binary to match your product if you like.
2. Run the launcher once from that directory to ensure the virtual environment, `distrib/` downloads, and GUI suppression preference behave as expected. Remove any temporary `distrib/` artifacts you don’t plan to prebundle.
3. Include a short README/release note in your distribution that states the app is bootstrapped by PyAppExec and links to https://github.com/quicknode-labs/PyAppExec for attribution and support.

### GUI mode

Set `GUI = true` in the main section for your OS. Windows uses native Win32 controls. Linux and macOS use Qt Widgets. The window displays setup progress, output and recovery actions.

For a desktop app, select **Close setup when the application starts** in the installer, or set the following in the INI.

```ini
GUI = true
GUI_CLOSE_AFTER_LAUNCH = true
```

The bootstrap window closes after setup and process creation succeed. PyAppExec watches for immediate startup errors for 750 ms. A nonzero exit during that interval leaves the recovery window open. A long-running application continues independently. Exit code zero from the launcher reports a successful handoff. Later crashes and exit codes belong to the application. Use `GUI_CLOSE_AFTER_LAUNCH = false` (the default) to monitor the entire run, or `--no-gui` for a terminal launch.

The **Hide setup on future runs** checkbox and `GUI_CLI_HIDE_AFTER_SUCCESS` control the saved preference separately. Use `--reset-gui` to display setup again. Use `--config /path/to/pyappexec.ini` to select a different INI.

#### Troubleshooting a failed launch

| Action | What happens |
| --- | --- |
| **Retry** | Reload the INI and try again with the selected interpreter and original app arguments. |
| **Open Logs** | Open the current setup log in your default viewer. In handoff mode, choose the setup or application log when both are available. |
| **Repair Environment** | After confirmation, rebuild this app's managed virtual environment, reinstall configured dependencies and retry the launch. Close the app first. Manually installed packages may need reinstalling. If dependency installation fails, PyAppExec restores the previous environment. |
| **Clear Cache** | After confirmation, delete this app's cached downloads and checksum files. The window stays open. Select **Retry** to run setup again. Downloads may require network access. |

Clear Cache keeps extracted tools, bundled downloads, Python installations, virtual environments, logs and project files. It leaves shared and unowned caches alone. The recovery actions keep your INI and earlier output from this session.

If Python itself is missing or incompatible, use **Install Python**, **Choose Python** or **Python downloads**.

**Logging**
- `log_console` and `log_level` in `[<OS>:main]` control console output; the GUI captures the setup worker output.
- The launcher also writes rotating logs (5 MB x 3 files) under the user's log directory: `%LOCALAPPDATA%\PyAppExec\logs\pyappexec.log` on Windows, `~/Library/Logs/PyAppExec/pyappexec.log` on macOS, and `$XDG_STATE_HOME/pyappexec/pyappexec.log` or `~/.local/state/pyappexec/pyappexec.log` on Linux.
- The GUI writes setup and monitored application output to `.pyappexec_gui.log` next to the selected INI, with a fallback to the app state directory if the project is read-only. GUI setup output is captured even when console logging is disabled. With automatic handoff, application stdout and stderr append to `<config_root>/.pyappexec_app.log` so the app can write after the window closes. In CLI mode the Python application inherits terminal input, stdout and stderr, and its exit code is returned to the caller.

## Configuration

PyAppExec is driven by `pyappexec.ini`. Each operating system gets its own pair of sections: `[Linux:main]` and `[Linux:requirements]`, `[Windows:main]` and `[Windows:requirements]`, and so on. Keep the INI alongside your Python application (like the sample `pyappexec.ini`) so relative paths resolve naturally; PyAppExec discovers it beside the launcher or from the project root.

### Main section

| Key | Required | Description |
| --- | --- | --- |
| `python_download_url` | no | Manual Python installer or download page. Defaults to the official Python downloads page and is available from the GUI after a setup failure. |
| `python_version` | either | Python version or range. A nonempty value takes precedence over `python_min_ver`. |
| `python_min_ver` | fallback | Minimum acceptable Python version when `python_version` is blank or omitted. Existing projects can keep `python_min_ver = 3.10`. |
| `python_auto_install` | no | `true` (default) to provision Python when needed, or `false` to require an existing interpreter. |
| `python_executable` | no | Explicit Python executable path, absolute or relative to the INI. A CLI `--python` path takes precedence. |
| `python_install_url` | no | Optional URL for a specific portable Python archive (the `python-build-standalone` `install_only` layout, or a compatible archive). Configure `python_install_sha256` alongside it. |
| `python_install_sha256` | no | Expected SHA-256 digest (64 hexadecimal characters) of the configured Python archive. |
| `app_id` | yes | Stable identifier (6–20 alphanumeric characters) used to scope per-app caches/virtualenvs. Keep this consistent across platforms. |
| `config_root` | no | Root directory for cached state/venv. Defaults per-OS to a user data path (`~/Library/Application Support/PyAppExec/<app_id>` on macOS, `$XDG_DATA_HOME/pyappexec/<app_id>` or `~/.local/share/pyappexec/<app_id>` on Linux, `%LOCALAPPDATA%\\PyAppExec\\<app_id>` on Windows). |
| `python_app_dir` | no | Directory that contains your Python project. Defaults to the INI file's directory. |
| `exec_app_path` | one entry | Script path relative to `python_app_dir`, such as `main.py` or `demo_pkg/__main__.py`. |
| `exec_module` | one entry | Dotted package or module to run with `python -m`, such as `demo_pkg.cli`. |
| `exec_entry_point` | one entry | Script name from `pyproject.toml` or a callable such as `demo_pkg.cli:main`. |
| `exec_app_args` | no | Extra arguments after the entry script. Quote individual values containing spaces. Empty quoted arguments and backslashes in Windows paths are preserved. Arguments after the launcher’s `--` are appended. |
| `exec_env` | no | Semicolon-separated list of `KEY=VALUE` pairs that override environment variables for the launched app. Quote values containing semicolons. |
| `requirements_file` | no | Path to `pyproject.toml` or a pip requirements file relative to `python_app_dir`. Leave blank to skip dependency installation. |
| `virtual_env_dir` | no | Directory to create the virtual environment in. If empty, defaults to `<config_root>/venv`. If relative, it is resolved against `python_app_dir`. |
| `GUI` | no | `true` to open the graphical launcher, or `false` to use CLI mode. Users can also pass `--no-gui` at runtime to force CLI regardless of config. |
| `GUI_CLOSE_AFTER_LAUNCH` | no | Set `true` for desktop apps to close the bootstrap window when Python starts. The default `false` waits for the application exit code. |
| `GUI_CLI_HIDE_AFTER_SUCCESS` | no | `true` to automatically set the “hide GUI/CLI after successful runs” preference once a run succeeds; on Windows CLI builds it also closes the launcher console after the target app starts. |
| `log_console` | no | `true` (default) to emit logs to stdout/stderr, `false` to silence console output (the GUI still captures logs internally). |
| `log_level` | no | Minimum severity for console logs. Supports `trace`, `debug`, `info`, `warn`, `error`, `critical`, `off`. |

The GUI installer auto-generates a valid `app_id` for you; override it if you want a specific identifier shared across platforms or releases.

For a project with `exec_app_path = src/demo_pkg/__main__.py`, PyAppExec prepends `src` to the application's `PYTHONPATH` and runs `python -m demo_pkg` from the project directory. A top-level `__main__.py` runs as a standalone script.

Example: `exec_env = APP_ENV=production;LOG_LEVEL="info"` injects two variables, while `exec_app_args = --profile default --no-telemetry` adds both flags after the entry script.

### Python versions

To support Python 3.10 through 3.12, set `python_version = 3.10-3.12` in the main section for each target OS. This includes every patch in 3.12 and excludes 3.13.

| `python_version` | Accepted interpreters |
| --- | --- |
| `3.11.9` or `==3.11.9` | Exactly Python 3.11.9 |
| `3.11` | Any 3.11 patch |
| `3.10.4-3.12.2` | Both endpoints and every release between them |
| `>=3.10,<3.13` | The 3.10, 3.11 and 3.12 series |
| `>=3.11.5` | Python 3.11.5 or later |

Use numeric versions with two or three components. Each comma-separated comparison must hold. Two-component bounds refer to the whole series, so `<=3.12` includes every 3.12 patch and `>3.12` starts at 3.13.0.

PyAppExec checks the virtual environment, local interpreters, explicit selections and installation candidates against the same constraint. An exact patch may be absent from the current download feed. In that case use `--python` with a compatible interpreter or supply a matching archive and checksum with `python_install_url` and `python_install_sha256`.

### Requirements section

Define any number of `requirement_<n>` blocks (numbered sequentially from 1). Each configured requirement must have a detection or installation method. Each block supports:

| Key | Description |
| --- | --- |
| `requirement_<n>` | Human-friendly name, e.g. `FFmpeg`. |
| `requirement_<n>_url` | Download URL for an installer or archive. The file is stored under `distrib/`. |
| `requirement_<n>_file_name` | Override for the downloaded filename. Defaults to the basename of the URL. Use a plain filename. |
| `requirement_<n>_sha256` | Optional expected SHA-256 digest of the complete artifact (64 hexadecimal characters). Supply a trusted digest for installer and archive downloads. |
| `requirement_<n>_version_check_command` | Command used to detect the installed version, such as `ffmpeg -version`. |
| `requirement_<n>_version_regex` | Regular expression with a capture group that extracts the version number. |
| `requirement_<n>_min_version` | Minimum acceptable version; omit to accept any detected version. |
| `requirement_<n>_launch_file` | Name of the executable you expect after extraction (used primarily for logging). |
| `requirement_<n>_capture_stderr` | When `true`, merges stderr into stdout during version detection. |
| `requirement_<n>_cmd_params` | Extra parameters appended when running a Windows installer executable. |
| `requirement_<n>_install_command` | Shell command to run for installing the requirement. If provided, PyAppExec skips the built-in download/extract logic and just runs this command (even when `requirement_<n>_url` is empty). |
| `requirement_<n>_append_to_path` | `true` to prepend the requirement’s bin directory to `PATH` when launching your app (inferred from the version check command or extract location). |
| `requirement_<n>_standalone` | `true` to install/extract to a standalone location instead of `distrib/` (Windows zip auto-extract uses `%ProgramFiles%/<name>` when no `install_dir` is given). |
| `requirement_<n>_install_dir` | Explicit install/extract directory used when `standalone` is `true`. |

PyAppExec checks each required tool before provisioning and verifies it again after installation. Tool binary directories are prepended to the launched application’s PATH.

**Archive/installer handling**

- Archives in supported ZIP, TAR, compressed TAR, 7z and RAR formats are extracted with libarchive when both `install_command` and `cmd_params` are empty.
- Extraction and version verification take place in a staging directory. Unsafe archive paths and unrelated installation directories are rejected. A working previous installation remains available if extraction fails.
- On Windows, executable installers can receive `cmd_params`. Supply an explicit `install_command` for other installer formats and custom installation flows.
- With `append_to_path = true`, the verified tool’s binary directory is prepended to the child process’s PATH. The setting is scoped to the application.
- Provide an installation command or URL for required tools that might be missing. The launcher reports a failed requirement when no compatible installation is available.

### Example

The following examples show configurations you can adapt to your own Python project:

```ini
[Linux:main]
python_download_url = https://www.python.org/ftp/python/3.13.1/Python-3.13.1.tgz
python_min_ver = 3.10
python_app_dir = test
exec_app_path = src/your_package/__main__.py
requirements_file = requirements.txt
virtual_env_dir = .pyappexec-venv
GUI = true
log_console = true
log_level = info
; exec_app_args = --profile default
; exec_env = APP_ENV=production

[Linux:requirements]
requirement_1 = FFmpeg
requirement_1_url = https://johnvansickle.com/ffmpeg/releases/ffmpeg-release-amd64-static.tar.xz
requirement_1_file_name = ffmpeg-release-amd64-static.tar.xz
requirement_1_version_check_command = ffmpeg -version
requirement_1_version_regex = ^ffmpeg version ([0-9.]+)
requirement_1_min_version = 4.4.2
requirement_1_launch_file = ffmpeg
requirement_1_capture_stderr = false
requirement_1_install_command = sudo apt-get update && sudo apt-get install -y ffmpeg

[Windows:main]
python_download_url = https://www.python.org/ftp/python/3.13.1/python-3.13.1-amd64.exe
python_min_ver = 3.10
python_app_dir = test
exec_app_path = src/your_package/__main__.py
requirements_file = requirements.txt
virtual_env_dir = .pyappexec-venv
GUI = true
log_console = true
log_level = info

[Windows:requirements]
requirement_1 = FFmpeg
requirement_1_url = https://www.gyan.dev/ffmpeg/builds/ffmpeg-release-essentials.7z
requirement_1_file_name = ffmpeg-release-essentials.7z
requirement_1_version_check_command = ffmpeg -version
requirement_1_version_regex = ^ffmpeg version ([0-9.]+)
requirement_1_min_version = 7.0
requirement_1_capture_stderr = false
requirement_1_cmd_params = /S /quiet
```

On Windows, optional `cmd_params` can be supplied to run silent installers.

A macOS profile follows the same pattern with `[MacOS:main]` and `[MacOS:requirements]` sections; the sample `pyappexec.ini` shows how to point those entries at the same application while using a platform-appropriate Python installer URL and Homebrew-based FFmpeg installation command.

### Running a Python project

For a project with `src/demo/cli.py` and this `pyproject.toml`, the installer selects the `demo` command.

```toml
[project]
name = "demo"
version = "1.0"
requires-python = ">=3.10,<3.13"
dependencies = ["click>=8"]

[project.scripts]
demo = "demo.cli:main"
```

The generated main section includes these settings.

```ini
python_app_dir = .
requirements_file = pyproject.toml
exec_entry_point = demo
```

Set **exactly one** of `exec_app_path`, `exec_module` and `exec_entry_point`. Use `exec_module = demo.cli` to run `python -m demo.cli`. Use `exec_entry_point = demo.cli:main` to call a function directly. PyAppExec forwards configured arguments and arguments after `--` and propagates the exit code. For a `src/` layout it adds the source directory to `PYTHONPATH` and keeps the project as the working directory.

In the installer's entry field, enter a file path, `-m demo.cli`, `script:demo` or `demo.cli:main`. The installer prefers the command matching the project name, then a sole declared command. If several commands remain, select one by typing its `script:name` in the field. Projects with both manifests default to `requirements.txt`. You can change the dependency field to `pyproject.toml`.

- **Static dependencies** come from `[project].dependencies`. Pip evaluates version constraints, environment markers and direct references in the virtual environment.
- **Packaged projects** with `[build-system]`, dynamic dependencies or Poetry metadata use `pip install --editable <project-directory>`. The build backend must support editable installs. Pip may need network access for build requirements. Use this option only for trusted projects, because installation can run backend code.
- **Interpreter compatibility** combines `[project].requires-python` with the INI constraint when `pyproject.toml` supplies dependencies. Use the numeric comparisons described under Python versions.
- **Lock files** can be exported to `requirements.txt` when your workflow requires a particular locked dependency set. PyAppExec consumes the selected manifest and leaves lock resolution to your packaging tool.

## Bundling External Artifacts

Downloads are cached under `<config_root>/distrib`. You can place prebundled installers and archives in a `distrib/` directory alongside your INI. PyAppExec verifies an expected SHA-256 digest when configured and records the digest of accepted cache files. Previously verified downloads are reusable offline. A legacy or deliberately prebundled file without a configured digest is trusted from the local distribution, with a size check when available.

## Sample Application

The checked-in INI illustrates a YT Channel Downloader project layout and external FFmpeg requirements. Customize the paths for your own application. To try the launcher with a minimal dependency-free project:

```ini
[Linux:main]
python_min_ver = 3.10
app_id = HelloApp01
python_app_dir = .
exec_app_path = main.py
GUI = false
```

Use the appropriate OS prefix on Windows or macOS. Put a Python script named `main.py` alongside the INI, then run `pyappexec_cli --config /path/to/pyappexec.ini`.

## Read the Docs site

All content from this README plus additional deep dives is mirrored under `readthedocs/` so it can be published on [Read the Docs](https://readthedocs.com/). To preview the site locally:

```bash
python -m venv .docs-venv
source .docs-venv/bin/activate
pip install sphinx sphinx-rtd-theme
(cd readthedocs && sphinx-build -b html . _build/html)
```

Open `_build/html/index.html` in your browser to inspect the generated documentation.

## Development Notes

- The launcher automatically embeds `scripts/get_python_version.py`. On Windows, register additional helpers in `include/WindowsResources.h`, `resources/win/launcher_resources.rc.in` and `Utils::extractResource()`. On Linux and macOS, declare them in `resources/resources.xml`.
- The launcher writes `.pyappexec_requirements_state` after successful dependency installation. The signature includes requirements and constraint file contents, the interpreter version and installed package versions.
- CMake now emits `compile_commands.json` in your build directory (thanks to `CMAKE_EXPORT_COMPILE_COMMANDS=ON`). Point Codacy/Cppcheck at that file (or copy it to the repo root) so they analyze the real translation units instead of header-only snapshots.
- Boost.Process handles subprocesses, libcurl handles downloads, and libarchive extracts supported archives. Provisioning is serialized with persistent per-app and per-environment locks.

## Testing

The regression tests run compiled launchers and the installer against temporary projects and local archives. Enable them when configuring the build:

```bash
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
python tests/run_all.py --build-dir build
```

On a multi-configuration build, pass `-C Release` to CTest and use `build/Release` as the test runner’s binary directory.

The test scripts live under `tests/` and can be extended as the project grows.

## Troubleshooting

- **Python not detected or installation failed**: Use the GUI's Choose Python or Install Python actions, or run with `--python /absolute/path/to/python`. Check the configured version constraint and the launcher log. Use Retry after installing Python manually, or configure a verified portable archive if the default release feed is unavailable.
- **`glib-compile-resources` missing on Linux or macOS**: Install the GLib development tools package (`libglib2.0-dev-bin` on Debian/Ubuntu, `glib2` on Arch, `brew install glib` on macOS).
- **External requirement download fails**: Verify the URL, ensure HTTPS certificates are trusted, and check that the host is reachable in your deployment environment.
- **Virtual environment issues**: Close the app and choose **Repair Environment** to rebuild and retry. Use `--reset-venv` to remove the managed environment and exit.

## Contributing

Issues and pull requests are welcome. Please include reproduction steps and platform details when reporting bugs. If you plan to contribute substantial changes, open a discussion first so we can align on direction.

## License

This project is released under the [MIT License](LICENSE).

## Acknowledgements

PyAppExec builds on the excellent work of the open-source community:

- [Qt 6](https://www.qt.io/) for the launcher and installer UIs on Linux and macOS.
- [nlohmann/json](https://github.com/nlohmann/json) for installer manifests and recovery journals.
- [Boost.Process](https://www.boost.org/doc/libs/release/doc/html/process.html) for portable process management.
- [GLib/GIO](https://docs.gtk.org/gio/) for resource embedding and file utilities on Linux and macOS.
- [spdlog](https://github.com/gabime/spdlog) for fast structured logging.
- [ImageMagick](https://imagemagick.org/) for automating icon generation.

Thank you to the maintainers and contributors of these projects for making PyAppExec possible.
