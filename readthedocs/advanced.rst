Advanced
========

Managed environments
--------------------

The default virtual environment resides at <config_root>/venv. An explicitly configured virtual_env_dir is relative to the Python project directory unless absolute. The launcher checks the interpreter and environment before reuse and repairs incomplete or incompatible managed environments.

Use --reset-venv or the generated reset helper after closing the Python application. The reset operation resolves the same paths as provisioning and checks directory ownership.

Managed Python runtimes are installed in <config_root>/python-runtime with checksum verification and staging before publication. Resetting the virtual environment retains these runtimes for reuse. Uninstalling PyAppExec removes its owned Python runtime directories along with the other managed app state.

Dependency caching
------------------

After successful pip installation, PyAppExec records a signature incorporating the requirements file, included requirements and constraints, the Python version and installed package versions. Changes invalidate the cache.

External download caches reside under <config_root>/distrib. You may also ship archives in a distrib directory beside the INI. Configure requirement_n_sha256 with a trusted SHA-256 digest for verification. Previously verified archives are reusable offline.

Modern Python projects
----------------------

For projects using Poetry, uv, Pipenv or another package manager, export a compatible requirements file or point the launcher at a project bootstrap script. The script runs in the configured virtual environment.
