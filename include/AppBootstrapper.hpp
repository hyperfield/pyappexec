#ifndef APPBOOTSTRAPPER_HPP
#define APPBOOTSTRAPPER_HPP

#include "AppPaths.hpp"
#include "PythonManager.hpp"
#include "PythonProject.hpp"
#include "SpecConfig.hpp"
#include "Utils.hpp"
#include <filesystem>
#include <optional>
#include <vector>

struct Requirement {
    std::string name;
    std::string url;
    std::string file_name;
    std::string sha256;
    std::string cmd_params;
    std::string version_check_command;
    std::string version_regex;
    std::string min_version;
    std::string launch_file;
    bool capture_stderr{false};
    bool append_to_path{false};
    bool standalone{false};
    std::string install_dir;
    std::string install_command;
    std::filesystem::path resolvedExecutable;
};

struct PythonSetupStatus {
    enum class Status { SUCCESS, NOT_FOUND, UPDATE_REQUIRED };
    Status status;
    std::string message;
};

class AppBootstrapper
{
public:
    explicit AppBootstrapper(const SpecConfig& specConfig, const PythonSelection& selection = {});
    int run(const std::vector<std::string>& forwardedArgs, bool captureOutput, bool detachAfterLaunch,
            bool repairEnvironment = false);
    bool setupVirtualEnv();
    bool installPythonDependencies();
    PythonSetupStatus checkPythonSetup();
    PythonSetupStatus::Status getPythonSetupStatus();
    bool installRequirements();
    bool downloadRequirements();
    int launchPythonApp(const std::vector<std::string>& forwardedArgs,
                        bool captureOutput, bool detachAfterLaunch);
    bool tryInstallPythonFromCommonPackageManagers();
    bool requiresProvisioning();
    bool verifyRequirementInstalled(Requirement& req);
    static std::string getOSPrefix() { return AppPaths::osPrefix(); }
    static bool parseBool(const std::string& value, bool fallback);
    static std::filesystem::path defaultConfigRoot(const std::string& appId)
        { return AppPaths::defaultConfigRoot(appId); }
    static std::string sanitizeIdForPath(const std::string& id) { return AppPaths::sanitizeAppId(id); }
    const AppPaths::State& state() const { return state_; }

    std::string getPythonDownloadUrl() const { return python_download_url; }
    std::vector<Requirement> getRequirements() const { return requirements; }
    bool isRequirementAlreadyInstalled(Requirement& req);
    std::filesystem::path getDistribDir() const { return state_.configRoot / "distrib"; }

private:
    PythonManager python;
    SpecConfig specConfig;
    AppPaths::State state_;
    std::string python_download_url;
    PythonVersionConstraint pythonVersion_;
    std::string python_install_url;
    std::string python_install_sha256;
    std::filesystem::path requestedPython_;
    PythonInstallMode pythonMode_;
    bool autoInstallPython_{true};
    PythonEntry entry_;
    std::string entryName_;
    std::optional<PythonProject> project_;
    std::filesystem::path exec_app_path;
    std::filesystem::path requirements_file;
    std::vector<std::string> exec_app_args;
    Utils::Environment exec_app_env;
    std::vector<std::filesystem::path> requirement_bin_paths_;
    std::vector<Requirement> requirements;
    bool captureOutput_{true};
    bool repairEnvironment_{false};

    void parseConfig();
    void parseRequirementsSection(const std::string& section);
    bool ensurePythonReady();
    bool venvMeetsVersion() const;
    bool venvHasPip() const;
    std::filesystem::path getRequirementsStateFile() const;
    std::string computeRequirementsSignature() const;
    bool isRequirementsStateCurrent(const std::string& signature) const;
    Utils::Environment processEnvironment(bool application = false) const;
    std::filesystem::path artifactPath(const Requirement& req) const;
    std::filesystem::path installDirectory(const Requirement& req) const;
    bool cacheArtifact(const Requirement& req);
    bool checkRequirement(Requirement& req, const std::filesystem::path& directory,
                          bool onlyDirectory = false);
    bool installArchive(Requirement& req, const std::filesystem::path& archive);
    void addRequirementPath(const Requirement& req);
};

#endif
