Introduction
============

PyAppExec is a native launcher for Python applications on Linux, Windows and macOS. It prepares a compatible interpreter, an isolated virtual environment and any configured external tools on the end user's machine.

Developers distribute their Python sources with a launcher and a pyappexec.ini file. The launcher selects the section for the active operating system. The optional graphical installer creates a starting configuration, copies launcher dependencies and can create a portable macOS application bundle. Windows uses native Win32 controls, while Linux and macOS use Qt Widgets.
