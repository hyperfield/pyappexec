Troubleshooting
===============

Python discovery
----------------

The launcher can provision a compatible standalone CPython runtime automatically on supported Windows, macOS and Linux architectures. On Linux, existing package-manager installation remains available. If automatic installation fails, use the GUI's Install Python, Choose Python or Retry actions. From the command line, use --python with an existing interpreter path or --managed-python to try a managed runtime. The configured python_download_url provides a manual installation link.

Virtual environment failures
----------------------------

Choose **Repair Environment** to rebuild the managed virtual environment, install configured dependencies and try again. If a downloaded archive is damaged, use **Clear Cache** and then **Retry**. Close the application and use --reset-venv if you need to recreate the managed environment. A previous environment may be retained in a backup directory.

External tools
--------------

Check the configured URL, SHA-256 digest and version check command. Downloads are cached under <config_root>/distrib. An unsuccessful download or extraction is reported as a failed setup, and a previously installed tool is preserved when replacement fails.

Logs
----

Choose **Open Logs** in the bootstrap window to open the active log file. The user-level rotating launcher log records provisioning progress. The GUI additionally saves its combined output to .pyappexec_gui.log next to the INI or in the application state directory.
