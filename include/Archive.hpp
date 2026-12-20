#ifndef PYAPPEXEC_ARCHIVE_HPP
#define PYAPPEXEC_ARCHIVE_HPP

#include <filesystem>

namespace Archive {
bool supported(const std::filesystem::path& file);
// The destination must be a new, empty staging directory.
void extract(const std::filesystem::path& file, const std::filesystem::path& destination);
}

#endif
