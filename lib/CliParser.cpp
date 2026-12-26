#include "CliParser.hpp"
#include "AppMetadata.hpp"
#include "AppPaths.hpp"

#include <iostream>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

CliParser::CliParser(int argc, char** argv)
{
#ifdef _WIN32
    int count = 0;
    wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (arguments) {
        for (int i = 0; i < count; ++i) {
            arguments_.push_back(AppPaths::toUtf8(std::filesystem::path(arguments[i])));
        }
        LocalFree(arguments);
        return;
    }
#endif
    for (int i = 0; i < argc; ++i) {
        arguments_.emplace_back(argv[i]);
    }
}

CliOptions CliParser::parse() const
{
    CliOptions options;
    for (std::size_t i = 1; i < arguments_.size(); ++i) {
        std::string_view arg(arguments_[i]);
        if (arg == "--") {
            for (++i; i < arguments_.size(); ++i) {
                options.forwardedArgs.push_back(arguments_[i]);
            }
            break;
        }
        if (arg == "--no-gui") {
            options.forceCli = true;
        } else if (arg == "--help" || arg == "-h") {
            options.showHelp = true;
        } else if (arg == "--version" || arg == "-v") {
            options.showVersion = true;
        } else if (arg == "--reset-gui") {
            options.resetGuiPreference = true;
        } else if (arg == "--reset-venv") {
            options.resetVirtualEnv = true;
            options.forceCli = true;
        } else if (arg == "--repair-venv" || arg == "--clear-cache") {
            if (options.recovery != RecoveryAction::None) {
                throw std::runtime_error("Choose one recovery action at a time.");
            }
            options.recovery = arg == "--repair-venv" ? RecoveryAction::RepairEnvironment : RecoveryAction::ClearCache;
            options.forceCli = true;
        } else if (arg == "--gui-worker" || arg == "--gui-worker-handoff") {
            options.closeAfterLaunch = arg == "--gui-worker-handoff";
            options.guiWorker = true;
            options.forceCli = true;
        } else if (arg == "--managed-python") {
            options.python.mode = PythonInstallMode::Managed;
        } else if (arg == "--no-python-install") {
            options.python.mode = PythonInstallMode::ExistingOnly;
        } else if (arg == "--python") {
            if (i + 1 >= arguments_.size() || arguments_[i + 1].starts_with("--") ||
                arguments_[i + 1].empty()) {
                throw std::runtime_error("--python requires an executable path.");
            }
            options.python.executable = arguments_[++i];
        } else if (arg.starts_with("--python=")) {
            if (arg.size() == 9) {
                throw std::runtime_error("--python requires an executable path.");
            }
            options.python.executable = std::string(arg.substr(9));
        } else if (arg == "--config") {
            if (i + 1 >= arguments_.size() || arguments_[i + 1].starts_with("--") ||
                arguments_[i + 1].empty()) {
                throw std::runtime_error("--config requires a path argument.");
            }
            options.configOverride = arguments_[++i];
        } else if (arg.starts_with("--config=")) {
            if (arg.size() == 9) {
                throw std::runtime_error("--config requires a path argument.");
            }
            options.configOverride = std::string(arg.substr(9));
        } else {
            options.forwardedArgs.emplace_back(arg);
        }
    }
    if (options.resetVirtualEnv && options.recovery != RecoveryAction::None) {
        throw std::runtime_error("Use --reset-venv separately from other recovery actions.");
    }
    if (options.python.executable && options.python.mode == PythonInstallMode::Managed) {
        throw std::runtime_error("Choose either --python or --managed-python.");
    }
    return options;
}

std::vector<std::string> guiWorkerArguments(const CliOptions& options, const std::filesystem::path& configPath)
{
    std::vector<std::string> args{options.closeAfterLaunch ? "--gui-worker-handoff" : "--gui-worker",
                                  "--no-gui", "--config", AppPaths::toUtf8(configPath)};
    if (options.recovery == RecoveryAction::RepairEnvironment) {
        args.push_back("--repair-venv");
    } else if (options.recovery == RecoveryAction::ClearCache) {
        args.push_back("--clear-cache");
    }
    if (options.python.executable) {
        args.push_back("--python");
        args.push_back(*options.python.executable);
    }
    if (options.python.mode == PythonInstallMode::Managed) {
        args.push_back("--managed-python");
    } else if (options.python.mode == PythonInstallMode::ExistingOnly) {
        args.push_back("--no-python-install");
    }
    args.push_back("--");
    args.insert(args.end(), options.forwardedArgs.begin(), options.forwardedArgs.end());
    return args;
}

void CliParser::printHelp() const
{
    std::cout << "PyAppExec - Cross-platform Python bootstrapper\n"
              << "Usage: " << (arguments_.empty() ? "pyappexec" : arguments_[0])
              << " [options] [-- application arguments]\n\n"
              << "Options:\n"
              << "  --config <path>     Use a specific pyappexec.ini\n"
              << "  --no-gui            Run in CLI mode\n"
              << "  --python <path>     Use a particular Python interpreter\n"
              << "  --managed-python    Use or download a managed Python interpreter\n"
              << "  --no-python-install Use existing Python installations only\n"
              << "  --reset-gui         Clear the saved hide-GUI preference\n"
              << "  --repair-venv       Rebuild the managed environment, install dependencies and run the app\n"
              << "  --clear-cache       Clear managed download archives and exit\n"
              << "  --reset-venv        Remove the configured managed virtual environment and exit\n"
              << "  --version, -v       Show version and exit\n"
              << "  --help, -h          Show this message and exit\n\n"
              << "Project: " << AppMetadata::kGithub << '\n';
}
