#ifndef INSTALLER_BINARYPACKAGER_HPP
#define INSTALLER_BINARYPACKAGER_HPP

#include "installer/SettingsModel.hpp"

#include <filesystem>
#include <string>

namespace installer {

class BinaryPackager
{
public:
    explicit BinaryPackager(std::filesystem::path executableDirectory);

    std::string installedLauncher(const std::string& projectPath) const;
    bool install(const SettingsModel& settings,
                 const std::string& iniContents,
                 std::string* createdIniPath,
                 std::string* errorMessage,
                 bool createBundle,
                 bool writeIni) const;
    bool uninstall(const SettingsModel& settings, std::string* errorMessage) const;

private:
    std::filesystem::path executableDirectory_;
};

} // namespace installer

#endif
