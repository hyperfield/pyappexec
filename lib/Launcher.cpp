#include "Launcher.hpp"
#include "AppBootstrapper.hpp"
#include "AppPaths.hpp"
#include "LauncherCli.hpp"
#include "gui/GuiRunner.hpp"

int Launcher::run(CliOptions options, const SpecConfig& config,
                  const ConfigLoader& loader, int argc, char** argv) const
{
    LauncherCli::prepareEnvironment();
    const auto preference = loader.guiPreferenceFile(config);
    if (options.resetGuiPreference) {
        ConfigLoader::writeGuiPreference(preference, false);
    }
    const std::string section = AppPaths::osPrefix() + ":main";
    bool showGui = !options.forceCli && !options.resetVirtualEnv &&
                   AppBootstrapper::parseBool(config.get_value(section, "GUI"), false);
    if (showGui) {
        // Also pass the handoff policy to launches hidden by a saved preference.
        options.closeAfterLaunch = AppBootstrapper::parseBool(
            config.get_value(section, "GUI_CLOSE_AFTER_LAUNCH"), false);
    }
    if (showGui && ConfigLoader::loadGuiPreference(preference)) {
        try {
            AppBootstrapper bootstrapper(config, options.python);
            showGui = bootstrapper.requiresProvisioning();
        } catch (const std::exception&) {
            // The GUI worker displays configuration and provisioning errors.
            showGui = true;
        }
    }
    if (!showGui) {
        return LauncherCli().run(options, config, loader);
    }

    std::string hide = config.get_value(section, "GUI_CLI_HIDE_AFTER_SUCCESS");
    if (hide.empty()) {
        hide = config.get_value(section, "GUI_HIDE_AFTER_SUCCESS");
    }
    auto downloadUrl = config.get_value(section, "python_download_url");
    if (downloadUrl.empty()) {
        downloadUrl = "https://www.python.org/downloads/";
    }
    return runGuiApplication(argc, argv, options, loader.configPath(),
                             preference, loader.determineAppDisplayName(config), downloadUrl,
                             AppBootstrapper::parseBool(hide, false));
}
