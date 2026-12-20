#include "CliParser.hpp"
#include "ConfigLoader.hpp"
#include "Launcher.hpp"
#include "Logger.hpp"
#include "LoggerConfigurator.hpp"
#include "AppMetadata.hpp"

#include <iostream>

#ifdef _WIN32
#include <windows.h>
#include <cstdio>
#endif

namespace {

void attachConsole()
{
#ifdef _WIN32
    // Keep the handles provided by QProcess, a shell pipeline, or redirection.
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE && GetFileType(out) != FILE_TYPE_UNKNOWN) {
        return;
    }
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* stream = nullptr;
        freopen_s(&stream, "CONOUT$", "w", stdout);
        freopen_s(&stream, "CONOUT$", "w", stderr);
        freopen_s(&stream, "CONIN$", "r", stdin);
    }
#endif
}

} // namespace

int main(int argc, char** argv)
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
        ConfigLoader loader(options, ConfigLoader::executableDirectory(argv[0]));
        const auto config = loader.load();
        LoggerConfigurator(config).apply(options.guiWorker);
        return Launcher().run(options, config, loader, argc, argv);
    } catch (const std::exception& error) {
        attachConsole();
        std::cerr << "PyAppExec: " << error.what() << '\n';
#ifdef _WIN32
        if (!options.forceCli) {
            MessageBoxA(nullptr, error.what(), "PyAppExec error", MB_OK | MB_ICONERROR);
        }
#endif
        return 1;
    }
}
