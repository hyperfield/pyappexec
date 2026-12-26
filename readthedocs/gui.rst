GUI
===

Set GUI = true to display the bootstrap window. Windows uses native Win32 controls with system visual styles and DPI scaling. Linux and macOS use Qt Widgets. The window captures setup output and displays the launching application's status. The worker process receives the selected configuration and application arguments.

Automatic handoff
-----------------

Choose **Close setup when the application starts** in the installer or add these settings to your operating system's main section::

   GUI = true
   GUI_CLOSE_AFTER_LAUNCH = true

The launcher waits for setup and Python process creation. If the process exits with an error in the first 750 milliseconds, setup stays open for recovery. Otherwise the window closes and the application continues independently. The launcher reports the handoff result. To monitor the application's full lifetime and receive its final exit status, leave GUI_CLOSE_AFTER_LAUNCH at its default of false.

Setup output goes to ``.pyappexec_gui.log`` beside the INI, falling back to the application state directory. When automatic handoff is enabled, application output goes to ``<config_root>/.pyappexec_app.log``. Otherwise the GUI log also includes the application's output.

Troubleshooting
---------------

**Retry** reloads the configuration and runs setup again with the current Python selection and original arguments. **Open Logs** opens the current GUI log in the system viewer. If handoff is enabled and the application log exists, choose **Setup log** or **Application log**.

**Repair Environment** asks for confirmation, creates a replacement managed virtual environment, installs the configured dependencies and retries the application. Close the app first. Packages added by hand may need reinstalling. If creation or dependency installation fails, the launcher restores the previous environment. Repair refuses to replace an environment owned by another app or lacking this app's ownership marker.

**Clear Cache** asks for confirmation and removes the app's cached download archives and checksums. Python, the virtual environment, installed tools, bundled files and project data are preserved. Select **Retry** to continue. The next setup may download the archives again.

For interpreter issues select **Install Python**, **Choose Python** or **Python downloads**. Each attempt appends to the current setup log.

After a successful run, the hide-GUI checkbox saves a preference for that application. Use --reset-gui to clear that preference or --no-gui to run in a terminal.

Installer project detection
---------------------------

Select the directory containing pyproject.toml. PyAppExec looks for a script matching the project name or a single script in the console and GUI script tables. If several commands are available, the activity log lists the choices. Enter ``script:name`` in the entry field to select one. You can also enter a script path, ``-m demo.cli`` or ``demo.cli:main``. The dependencies field accepts requirements.txt and pyproject.toml.

Update or repair a launcher
---------------------------

Close the application and open the installer from the desired release. Select the directory with ``pyappexec.ini`` and choose **Update / Repair**. Confirm to refresh the launcher, runtime libraries and platform helpers. The installer keeps the project's INI, virtual environment, cache and application data. It can restore a missing launcher even when the entry script has moved.

The installation manifest supplies the launcher name and mode. For older installations, verify the launcher name and CLI preference. If the installer reports a conflicting file, review the named file and retry after resolving the conflict.

Choose **Install** to generate a new INI from the form. Replacing an existing INI requires confirmation.
