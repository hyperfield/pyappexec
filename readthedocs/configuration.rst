Configuration
=============

Configuration discovery
-----------------------

The launcher looks for pyappexec.ini next to its executable or in the current directory. macOS project launcher bundles can also locate the INI alongside the bundle. An explicit --config path takes precedence and resolves relative to the invocation directory.

Main section
------------

Each OS has a [<OS>:main] section. Set python_min_ver, a stable app_id and exec_app_path. Use python_app_dir to change the project directory. The requirements_file setting is optional. The launcher resolves config_root relative to the INI and virtual_env_dir relative to the Python application directory.

Use exec_app_args for configured application arguments. Quote values with spaces. Additional arguments can be supplied after --. Use exec_env for semicolon-separated environment assignments, for example APP_ENV=production;LOG_LEVEL=info.

External requirements
---------------------

External requirements use sequential numbered blocks in [<OS>:requirements]. Set a name, a version check command and a version regex/minimum as appropriate. Configure an installation command or download URL for tools that may be missing. Files are cached under <config_root>/distrib. Set requirement_n_sha256 to an expected 64-character SHA-256 digest.

Supported archives are extracted into a staging directory and verified before replacing a managed installation. The requirement_n_standalone and requirement_n_install_dir settings control the target directory. With requirement_n_append_to_path = true, the verified executable's directory takes precedence in the child process's PATH.

CLI and GUI
-----------

The GUI launcher is pyappexec and the CLI launcher is pyappexec_cli. Both support --config, --no-gui, --reset-gui, --reset-venv, --help and --version. Use GUI_CLI_HIDE_AFTER_SUCCESS = true to save a hide-GUI preference after a successful run. On Windows, the console launcher can detach the application when this option is enabled.
