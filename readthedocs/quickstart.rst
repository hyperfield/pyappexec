Quickstart
==========

Create a project directory containing main.py and pyappexec.ini. A minimal Linux configuration is::

   [Linux:main]
   python_min_ver = 3.10
   app_id = ExampleApp01
   python_app_dir = .
   exec_app_path = main.py
   GUI = false

Use Windows:main or MacOS:main on the corresponding platform. Add requirements_file only if the project has a dependency file.

Run the CLI launcher::

   pyappexec_cli --config /path/to/pyappexec.ini

The launcher searches for a compatible Python, provisions a managed interpreter if necessary, creates a virtual environment and starts the script from the configured project directory. Managed runtimes are downloaded only when needed and are reusable offline. Arguments after -- are passed to the Python application.

For the graphical installer, run pyappexec_installer, select the project, verify the detected script and requirements file, then choose a launcher filename.
