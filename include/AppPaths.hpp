#ifndef PYAPPEXEC_APP_PATHS_HPP
#define PYAPPEXEC_APP_PATHS_HPP

#include "SpecConfig.hpp"
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace AppPaths {

std::string osPrefix();
std::string sanitizeAppId(const std::string& appId);
std::filesystem::path defaultConfigRoot(const std::string& appId);
std::string expandEnvironmentVariables(const std::string& value);
std::filesystem::path fromUtf8(const std::string& value);
std::string toUtf8(const std::filesystem::path& value);
std::filesystem::path resolve(const std::string& value, const std::filesystem::path& base);
std::filesystem::path normalize(const std::filesystem::path& path);
std::filesystem::path filesystemPath(const std::filesystem::path& path);
bool isLink(const std::filesystem::path& path);
bool safeFilename(const std::string& name);
bool contains(const std::filesystem::path& parent, const std::filesystem::path& path);

struct State {
    std::string appId;
    std::filesystem::path configDir;
    std::filesystem::path appDir;
    std::filesystem::path configRoot;
    std::filesystem::path venv;
};

State stateFromConfig(const SpecConfig& config);
std::filesystem::path venvPython(const State& state);
std::filesystem::path managedPythonDirectory(const State& state);
std::filesystem::path guiPreference(const State& state);
bool safeManagedDirectory(const State& state, const std::filesystem::path& directory);
std::string directoryOwner(const std::filesystem::path& directory);
bool ownsDirectory(const std::filesystem::path& directory, const std::string& appId);
void markDirectory(const std::filesystem::path& directory, const std::string& appId);
bool hasVenvMarker(const State& state);
void removeTree(const std::filesystem::path& directory);

// Persistent lock files allow separate launcher, installer and reset processes
// to coordinate even if an earlier process was interrupted.
class Lock {
public:
    explicit Lock(const std::filesystem::path& file);
    ~Lock();
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;

private:
    struct Handle;
    std::unique_ptr<Handle> handle_;
};

class StateLocks {
public:
    explicit StateLocks(const State& state);

private:
    std::vector<std::unique_ptr<Lock>> locks_;
};

// Call with StateLocks held.
void resetVenv(const State& state);
std::size_t clearDownloadCache(const State& state);
void removeManagedState(const State& state);

} // namespace AppPaths

#endif
