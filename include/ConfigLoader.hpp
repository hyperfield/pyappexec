#ifndef CONFIGLOADER_HPP
#define CONFIGLOADER_HPP

#include "CliParser.hpp"
#include "SpecConfig.hpp"
#include <filesystem>

class ConfigLoader
{
public:
    ConfigLoader(const CliOptions& options, const std::filesystem::path& binaryDir);

    SpecConfig load();
    const std::filesystem::path& configPath() const { return configPath_; }
    std::filesystem::path guiPreferenceFile(const SpecConfig& specConfig) const;
    std::string determineAppDisplayName(const SpecConfig& specConfig) const;
    static bool loadGuiPreference(const std::filesystem::path& file);
    static void writeGuiPreference(const std::filesystem::path& file, bool suppress);
    static std::filesystem::path executableDirectory(const char* argv0);

private:
    std::filesystem::path resolveConfigPath(const std::optional<std::string>& overridePath) const;

    CliOptions options_;
    std::filesystem::path binaryDir_;
    std::filesystem::path configPath_;
};

#endif
