#ifndef INSTALLER_SETTINGSMODEL_HPP
#define INSTALLER_SETTINGSMODEL_HPP

#include <string>
#include <string_view>

namespace installer {

std::string trimText(std::string_view value);
std::string lowerAscii(std::string value);
std::string generateAppId();
bool isValidAppId(std::string_view id);

struct SettingsModel
{
    std::string projectPath;
    std::string appName;
    std::string executableName;
    std::string iconPath;
    std::string appId;
    bool closeAfterLaunch{false};
    bool hideGuiAfterSuccess{false};
    bool copyCliOnly{false};
    bool bundleProject{false};

    std::string executableFileName() const;
    std::string launcherArtifactName() const;
    bool hasSafeExecutableName() const;
#ifdef __APPLE__
    std::string bundleName() const;
#endif

private:
    std::string normalizedExecutableStem() const;
};

} // namespace installer

#endif
