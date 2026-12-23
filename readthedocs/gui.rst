GUI
===

Set GUI = true to display the bootstrap window. Windows uses native Win32 controls with system visual styles and DPI scaling. Linux and macOS use Qt Widgets. The window captures setup output and displays the launching application's status. The worker process receives the selected configuration and application arguments.

Combined output is saved to .pyappexec_gui.log alongside the selected configuration. If the project directory is read-only, the launcher uses the application state directory instead. Setup output is captured even when console logging is disabled.

After a successful run, the hide-GUI checkbox saves a preference for that application. Use --reset-gui to clear that preference or --no-gui to run in a terminal.
