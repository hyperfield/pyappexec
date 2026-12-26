#ifndef PYAPPEXEC_MANAGED_PYTHON_HPP
#define PYAPPEXEC_MANAGED_PYTHON_HPP

#include "AppPaths.hpp"
#include "PythonVersionConstraint.hpp"
#include <filesystem>
#include <string>
#include <vector>

namespace ManagedPython {

std::vector<std::filesystem::path> candidates(const AppPaths::State& state);

// Installs a verified, relocatable runtime into this application's state.
// A configured archive overrides the default standalone CPython release feed.
std::filesystem::path install(const AppPaths::State& state, const PythonVersionConstraint& required,
                              const std::string& archiveUrl = {}, const std::string& archiveSha256 = {});

} // namespace ManagedPython

#endif
