#include "PythonProject.hpp"
#include "installer/IniTemplate.hpp"
#include "AppPaths.hpp"

#include <sstream>

namespace installer {

std::string IniTemplate::generate(const SettingsModel& settings, const InspectionResult& inspection) const
{
    const std::string candidateId = trimText(settings.appId);
    const std::string appId = isValidAppId(candidateId) ? candidateId : generateAppId();
    std::string appName = trimText(settings.appName);
    if (appName.empty()) {
        appName = AppPaths::toUtf8(AppPaths::fromUtf8(settings.projectPath).filename());
    }

    constexpr std::string_view requirementStub =
        "requirement_1 = \n"
        "requirement_1_url = \n"
        "requirement_1_file_name = \n"
        "requirement_1_sha256 = \n"
        "requirement_1_cmd_params = \n"
        "requirement_1_version_check_command = \n"
        "requirement_1_version_regex = \n"
        "requirement_1_min_version = \n"
        "requirement_1_launch_file = \n"
        "requirement_1_capture_stderr = \n"
        "requirement_1_install_command = \n"
        "requirement_1_append_to_path = \n"
        "requirement_1_standalone = \n"
        "requirement_1_install_dir = \n";

    const auto entry = PythonEntry::fromField(inspection.suggestedExecPath);
    std::ostringstream ini;
    for (const char* os : {"Linux", "Windows", "MacOS"}) {
        ini << '[' << os << ":main]\n"
            << "python_download_url = https://www.python.org/downloads/\n"
            << "python_min_ver = 3.10\n"
            << "; python_version overrides python_min_ver. Examples: 3.11.9, 3.10-3.12, >=3.10,<3.13\n"
            << "python_version = \n"
            << "python_auto_install = true\n"
            << "python_executable = \n"
            << "python_install_url = \n"
            << "python_install_sha256 = \n"
            << "app_id = " << appId << '\n'
            << "app_name = " << appName << '\n'
            << "config_root = \n"
            << "python_app_dir = .\n"
            << "exec_app_path = " << entry.path << '\n'
            << "exec_module = " << entry.module << '\n'
            << "exec_entry_point = " << entry.entryPoint << '\n'
            << "requirements_file = " << inspection.suggestedRequirementsPath << '\n'
            << "virtual_env_dir = \n"
            << "GUI = " << (settings.copyCliOnly ? "false" : "true") << '\n'
            << "GUI_CLOSE_AFTER_LAUNCH = " << (settings.closeAfterLaunch ? "true" : "false") << '\n'
            << "GUI_CLI_HIDE_AFTER_SUCCESS = " << (settings.hideGuiAfterSuccess ? "true" : "false") << '\n'
            << "log_console = true\n"
            << "log_level = info\n\n"
            << '[' << os << ":requirements]\n" << requirementStub << '\n';
    }
    return ini.str();
}

} // namespace installer
