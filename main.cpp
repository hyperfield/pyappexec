#include "CliParser.hpp"
#include "ConfigLoader.hpp"
#include "Launcher.hpp"
#include "Logger.hpp"
#include "LoggerConfigurator.hpp"
#include "AppMetadata.hpp"

#include <iostream>

#ifdef _WIN32
#include "gui/win32/NativeWindow.hpp"
#include <windows.h>
#include <cstdio>
#endif

namespace {

bool attachConsole()
{
#ifdef _WIN32
    // Keep the handles provided by the GUI worker, a shell pipeline, or redirection.
    const auto hasOutput = [](DWORD stream) {
        const HANDLE handle = GetStdHandle(stream);
        return handle && handle != INVALID_HANDLE_VALUE && GetFileType(handle) != FILE_TYPE_UNKNOWN;
    };
    if (hasOutput(STD_OUTPUT_HANDLE) || hasOutput(STD_ERROR_HANDLE)) {
        return true;
    }
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) {
        return false;
    }
    FILE* stream = nullptr;
    freopen_s(&stream, "CONOUT$", "w", stdout);
    freopen_s(&stream, "CONOUT$", "w", stderr);
    freopen_s(&stream, "CONIN$", "r", stdin);
#endif
    return true;
}

} // namespace

static int launcherMain(int argc, char** argv)
{
    CliOptions options;
    try {
        CliParser parser(argc, argv);
        options = parser.parse();
        if (options.showHelp || options.showVersion || options.forceCli) {
            attachConsole();
        }
        if (options.showHelp) {
            parser.printHelp();
            return 0;
        }
        if (options.showVersion) {
            std::cout << AppMetadata::kAppName << " " << AppMetadata::kVersion << "\n"
                      << "Author: " << AppMetadata::kAuthor << "\n"
                      << "Years: " << AppMetadata::kYears << "\n"
                      << "Repo: " << AppMetadata::kGithub << "\n";
            return 0;
        }
        Logger::initialize();
        ConfigLoader loader(options, ConfigLoader::executableDirectory(argc > 0 ? argv[0] : nullptr));
        const auto config = loader.load();
        LoggerConfigurator(config).apply(options.guiWorker);
        return Launcher().run(options, config, loader, argc, argv);
    } catch (const std::exception& error) {
        [[maybe_unused]] const bool hasConsoleOutput = attachConsole();
        std::cerr << "PyAppExec: " << error.what() << '\n';
#ifdef _WIN32
        if (!options.forceCli && !hasConsoleOutput) {
            MessageBoxW(nullptr, win32ui::wide(error.what()).c_str(), L"PyAppExec error", MB_OK | MB_ICONERROR);
        }
#endif
        return 1;
    }
}

#ifdef _WIN32
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    // CliParser reads the Unicode Windows command line directly.
    return launcherMain(0, nullptr);
}
#else
int main(int argc, char** argv)
{
    return launcherMain(argc, argv);
}
#endif
