#include "LauncherCli.hpp"
#include "AppBootstrapper.hpp"
#include "AppMetadata.hpp"
#include "AppPaths.hpp"
#include "Utils.hpp"
#include <cstdlib>
#include <iostream>
#include <spdlog/spdlog.h>

void LauncherCli::prepareEnvironment()
{
#ifdef __APPLE__
    // Finder launches with a minimal PATH. Preserve the caller's environment,
    // adding conventional locations for package-manager installations.
    const char* existing = std::getenv("PATH");
    std::string path = existing ? existing : "";
    for (const char* directory : {"/opt/homebrew/bin", "/usr/local/bin", "/usr/bin", "/bin"}) {
        if (path.find(directory) == std::string::npos) {
            if (!path.empty()) {
                path += ':';
            }
            path += directory;
        }
    }
    setenv("PATH", path.c_str(), 1);
#endif
}

int LauncherCli::run(const CliOptions& options, const SpecConfig& config, const ConfigLoader& loader) const
{
    prepareEnvironment();
    const auto state = AppPaths::stateFromConfig(config);
    const auto preference = loader.guiPreferenceFile(config);
    if (options.resetGuiPreference) {
        ConfigLoader::writeGuiPreference(preference, false);
    }
    if (options.recovery == RecoveryAction::ClearCache) {
        AppPaths::StateLocks locks(state);
        const auto count = AppPaths::clearDownloadCache(state);
        spdlog::info("Download cache cleared ({} cached downloads).", count);
        return 0;
    }
    if (options.resetVirtualEnv) {
        AppPaths::StateLocks locks(state);
        AppPaths::resetVenv(state);
        ConfigLoader::writeGuiPreference(preference, false);
        spdlog::info("Managed virtual environment reset: {}", AppPaths::toUtf8(state.venv));
        return 0;
    }

    const std::string section = AppPaths::osPrefix() + ":main";
    std::string hide = config.get_value(section, "GUI_CLI_HIDE_AFTER_SUCCESS");
    if (hide.empty()) {
        hide = config.get_value(section, "GUI_HIDE_AFTER_SUCCESS");
    }
    const bool autoSuppress = AppBootstrapper::parseBool(hide, false);
    // The console launcher has a separate, Windows-only hide-console policy.
    bool detach = options.closeAfterLaunch;
#ifdef _WIN32
    detach = detach || (options.forceCli && !options.guiWorker && autoSuppress);
#endif

    try {
        AppBootstrapper bootstrapper(config, options.python);
        const int result = bootstrapper.run(options.forwardedArgs, options.guiWorker || options.closeAfterLaunch, detach,
                                            options.recovery == RecoveryAction::RepairEnvironment);
        if (result != 0) {
            ConfigLoader::writeGuiPreference(preference, false);
        } else if (!options.guiWorker && autoSuppress && !options.resetGuiPreference) {
            ConfigLoader::writeGuiPreference(preference, true);
        }
        return result;
    } catch (...) {
        ConfigLoader::writeGuiPreference(preference, false);
        throw;
    }
}
