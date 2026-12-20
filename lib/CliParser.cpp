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
        } else if (arg == "--gui-worker") {
            options.guiWorker = true;
            options.forceCli = true;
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
    return options;
}

void CliParser::printHelp() const
{
    std::cout << "PyAppExec - Cross-platform Python bootstrapper\n"
              << "Usage: " << (arguments_.empty() ? "pyappexec" : arguments_[0])
              << " [options] [-- application arguments]\n\n"
              << "Options:\n"
              << "  --config <path>     Use a specific pyappexec.ini\n"
              << "  --no-gui            Run in CLI mode\n"
              << "  --reset-gui         Clear the saved hide-GUI preference\n"
              << "  --reset-venv        Remove the configured managed virtual environment and exit\n"
              << "  --version, -v       Show version and exit\n"
              << "  --help, -h          Show this message and exit\n\n"
              << "Project: " << AppMetadata::kGithub << '\n';
}
