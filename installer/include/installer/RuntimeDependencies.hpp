#ifndef PYAPPEXEC_RUNTIME_DEPENDENCIES_HPP
#define PYAPPEXEC_RUNTIME_DEPENDENCIES_HPP

#include <filesystem>
#include <vector>

namespace installer {

std::vector<std::filesystem::path> windowsRuntimeDependencies(const std::filesystem::path& launcher);

} // namespace installer

#endif
