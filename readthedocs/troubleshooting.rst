Troubleshooting
===============

Python discovery
----------------

Install a Python version that satisfies python_min_ver or set PYAPPEXEC_PYTHON to an absolute interpreter path. On Linux, PyAppExec can attempt to install Python with apt, dnf or pacman. If automatic installation is unavailable, consult the configured python_download_url.

Virtual environment failures
----------------------------

The launcher detects incomplete or incompatible managed environments and attempts to repair them. Close the application and use --reset-venv if you need to recreate the managed environment. A previous environment may be retained in a backup directory.

External tools
--------------

Check the configured URL, SHA-256 digest and version check command. Downloads are cached under <config_root>/distrib. An unsuccessful download or extraction is reported as a failed setup, and a previously installed tool is preserved when replacement fails.

Logs
----

The user-level rotating launcher log records provisioning progress. The GUI additionally saves its combined output to .pyappexec_gui.log next to the INI or in the application state directory.
