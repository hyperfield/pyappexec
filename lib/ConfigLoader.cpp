#include "ConfigLoader.hpp"
#include "AppPaths.hpp"
#include "Utils.hpp"

#include <spdlog/spdlog.h>
#include <filesystem>
#include <fstream>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace fs = std::filesystem;

ConfigLoader::ConfigLoader(const CliOptions& options, const fs::path& binaryDir)
    : options_(options), binaryDir_(binaryDir) {}

SpecConfig ConfigLoader::load()
{
    configPath_ = resolveConfigPath(options_.configOverride);
    spdlog::info("Using configuration file: {}", AppPaths::toUtf8(configPath_));
    return SpecConfig(configPath_);
}

fs::path ConfigLoader::resolveConfigPath(const std::optional<std::string>& overridePath) const
{
    const fs::path invocationDir = fs::current_path();
    if (overridePath) {
        const auto path = AppPaths::resolve(*overridePath, invocationDir);
        if (!fs::is_regular_file(path)) {
            throw std::runtime_error("Specified config file not found: " + AppPaths::toUtf8(path));
        }
        return AppPaths::normalize(path);
    }

    // A distributed launcher uses the config shipped alongside it. A launcher
    // in a shared build/install directory can also be used from a project root.
    if (!binaryDir_.empty() && fs::is_regular_file(binaryDir_ / "pyappexec.ini")) {
        return AppPaths::normalize(binaryDir_ / "pyappexec.ini");
    }
#ifdef __APPLE__
    const auto bundle = binaryDir_.parent_path().parent_path();
    if (binaryDir_.filename() == "MacOS" && binaryDir_.parent_path().filename() == "Contents" &&
        bundle.extension() == ".app" && fs::is_regular_file(bundle.parent_path() / "pyappexec.ini")) {
        return AppPaths::normalize(bundle.parent_path() / "pyappexec.ini");
    }
#endif
    if (fs::is_regular_file(invocationDir / "pyappexec.ini")) {
        return AppPaths::normalize(invocationDir / "pyappexec.ini");
    }
    throw std::runtime_error("Unable to locate pyappexec.ini next to the launcher or in the current directory. "
                             "Use --config to choose a file explicitly.");
}

fs::path ConfigLoader::executableDirectory(const char* argv0)
{
    std::error_code ec;
#ifdef _WIN32
    std::wstring buffer(32768, L'\0');
    const DWORD size = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (size > 0 && size < buffer.size()) {
        buffer.resize(size);
        return fs::path(buffer).parent_path();
    }
#elif defined(__APPLE__)
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string buffer(size, '\0');
    if (size && _NSGetExecutablePath(buffer.data(), &size) == 0) {
        return AppPaths::normalize(fs::path(buffer.c_str())).parent_path();
    }
#elif defined(__linux__)
    auto path = fs::read_symlink("/proc/self/exe", ec);
    if (!ec) {
        return path.parent_path();
    }
#endif
    auto executable = Utils::findExecutable(argv0 ? argv0 : "");
    if (!executable.empty()) {
        return AppPaths::normalize(executable).parent_path();
    }
    return fs::current_path();
}

fs::path ConfigLoader::guiPreferenceFile(const SpecConfig& config) const
{
    return AppPaths::guiPreference(AppPaths::stateFromConfig(config));
}

std::string ConfigLoader::determineAppDisplayName(const SpecConfig& config) const
{
    const std::string name = config.get_value(AppPaths::osPrefix() + ":main", "app_name");
    if (!name.empty()) {
        return name;
    }
    const auto appDir = AppPaths::normalize(AppPaths::stateFromConfig(config).appDir);
    return appDir.filename().empty() ? "PyAppExec" : AppPaths::toUtf8(appDir.filename());
}

bool ConfigLoader::loadGuiPreference(const fs::path& file)
{
    std::ifstream input(file);
    std::string value;
    std::getline(input, value);
    return value == "suppress_gui=1" || value == "suppress_gui=true" || value == "1";
}

void ConfigLoader::writeGuiPreference(const fs::path& file, bool suppress)
{
    try {
        if (suppress) {
            Utils::atomicWrite(file, "suppress_gui=1\n");
        } else {
            fs::remove(file);
        }
    } catch (const std::exception& error) {
        spdlog::warn("Unable to save GUI preference: {}", error.what());
    }
}
