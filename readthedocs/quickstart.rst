Quickstart
==========

Create a project directory containing main.py and pyappexec.ini. A minimal Linux configuration is::

   [Linux:main]
   python_min_ver = 3.10
   app_id = ExampleApp01
   python_app_dir = .
   exec_app_path = main.py
   GUI = false

Use Windows:main or MacOS:main on the corresponding platform. For package projects, replace exec_app_path with ``exec_module = demo`` or ``exec_entry_point = demo.cli:main``. Set ``requirements_file = pyproject.toml`` to use project metadata or point it at requirements.txt.

Run the CLI launcher::

   pyappexec_cli --config /path/to/pyappexec.ini

The launcher searches for a compatible Python, provisions a managed interpreter if necessary, creates a virtual environment and starts the script from the configured project directory. Managed runtimes are downloaded only when needed and are reusable offline. Arguments after -- are passed to the Python application.

For the graphical installer, run pyappexec_installer, select the project, verify the entry point and dependency manifest, then choose a launcher filename.
