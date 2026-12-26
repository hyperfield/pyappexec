Configuration
=============

Configuration discovery
-----------------------

The launcher looks for pyappexec.ini next to its executable or in the current directory. macOS project launcher bundles can also locate the INI alongside the bundle. An explicit --config path takes precedence and resolves relative to the invocation directory.

Main section
------------

Each OS has a [<OS>:main] section. Set python_version or python_min_ver, a stable app_id and one application entry point. Use python_app_dir to change the project directory. The requirements_file setting is optional. The launcher resolves config_root relative to the INI and virtual_env_dir relative to the Python application directory.

Use ``python_version = 3.10-3.12`` for all Python 3.10, 3.11 and 3.12 releases. This is equivalent to ``>=3.10,<3.13``. A nonempty python_version overrides python_min_ver. If python_version is blank or absent, python_min_ver supplies the required minimum.

* ``3.11`` selects the 3.11 series. ``3.11.9`` and ``==3.11.9`` select one exact patch.
* ``3.10.4-3.12.2`` includes both endpoints.
* Comma-separated comparisons must all hold. Use ``>=``, ``>``, ``<=`` or ``<``. A minor version covers the entire series, so ``<=3.12`` includes all 3.12 patches.

The launcher checks local interpreters, explicit selections, existing virtual environments and downloaded runtimes. Invalid or contradictory constraints stop setup before installation. If the current managed release feed lacks a pinned patch, select an installed interpreter with ``--python`` or configure a matching archive and checksum.

Set ``exec_app_path = demo_pkg/__main__.py`` to run ``python -m demo_pkg`` so that relative imports work. For ``src/demo_pkg/__main__.py``, PyAppExec adds the source directory to the front of the application's ``PYTHONPATH`` and keeps the project directory as the working directory. A top-level ``__main__.py`` runs as a standalone script.

Choose one entry point per OS. Leave the other two settings blank.

* ``exec_app_path = main.py`` runs a script.
* ``exec_module = demo.cli`` runs ``python -m demo.cli``.
* ``exec_entry_point = demo.cli:main`` invokes a callable. Use ``exec_entry_point = demo`` to resolve a command declared in the project's scripts or GUI scripts table.

For explicit modules and callables the launcher adds the project's ``src`` directory to the import path when present. The project directory remains the working directory. Configured arguments are followed by arguments supplied after ``--``.

Set ``requirements_file = pyproject.toml`` to read project metadata. Static project dependencies go to pip as separate arguments, including environment markers. Projects with a build system, dynamic dependencies or Poetry metadata use an editable install through the declared backend. Build backends can execute code and may download build dependencies. Use trusted projects with editable build support. PyAppExec checks ``requires-python`` against the INI version constraint. A manifest change invalidates cached dependency state.

Use ``requirements_file = requirements.txt`` to install a pip export. The installer prefers this file when both manifests exist. Leave the field blank to skip dependency setup.

Python installation is enabled by default (python_auto_install = true). The launcher can acquire a compatible standalone CPython runtime and store it under <config_root>/python-runtime. On Linux, supported system package managers are tried first. Set python_auto_install = false to use existing interpreters without installing Python. Set python_executable to a specific interpreter path, relative to the INI or absolute. A command-line --python path overrides that setting.

By default, managed downloads use the checksum list published by the python-build-standalone project and select a compatible stable release for the launcher's architecture. To specify your own portable Python archive, set python_install_url and python_install_sha256 together. The archive must contain python/python.exe on Windows or python/bin/python3 on Unix, along with the standard library, venv and ensurepip. The python_download_url setting supplies the manual download link in troubleshooting and in the GUI.

Use exec_app_args for configured application arguments. Quote values with spaces. Additional arguments can be supplied after --. Use exec_env for semicolon-separated environment assignments, for example APP_ENV=production;LOG_LEVEL=info.

External requirements
---------------------

External requirements use sequential numbered blocks in [<OS>:requirements]. Set a name, a version check command and a version regex/minimum as appropriate. Configure an installation command or download URL for tools that may be missing. Files are cached under <config_root>/distrib. Set requirement_n_sha256 to an expected 64-character SHA-256 digest.

Supported archives are extracted into a staging directory and verified before replacing a managed installation. The requirement_n_standalone and requirement_n_install_dir settings control the target directory. With requirement_n_append_to_path = true, the verified executable's directory takes precedence in the child process's PATH.

CLI and GUI
-----------

The GUI launcher is pyappexec and the CLI launcher is pyappexec_cli. Both support --config, --no-gui, --python, --managed-python, --no-python-install, --reset-gui, --reset-venv, --help and --version. Use --managed-python to select a managed interpreter and install one if necessary. Use --no-python-install to disable Python installation for the current run. Use ``GUI_CLOSE_AFTER_LAUNCH = true`` to close setup once the Python app starts and allow it to run independently. This setting defaults to false. Use GUI_CLI_HIDE_AFTER_SUCCESS = true to save a hide-GUI preference after a successful run. On Windows, the console launcher can detach the application when this option is enabled.

For recovery in a terminal, use ``--repair-venv`` to rebuild the app-owned environment and retry the launch, or ``--clear-cache`` to remove only this app's downloaded archives and checksums and exit. The existing ``--reset-venv`` option removes the configured environment and exits without recreating it.
