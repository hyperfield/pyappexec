#include "CliParser.hpp"
#include "ConfigLoader.hpp"
#include "LauncherCli.hpp"
#include "Logger.hpp"
#include "LoggerConfigurator.hpp"
#include "AppMetadata.hpp"

#include <spdlog/spdlog.h>
#include <iostream>

int main(int argc, char** argv)
{
    try {
        CliParser parser(argc, argv);
        CliOptions options = parser.parse();
        options.forceCli = true;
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
        return LauncherCli().run(options, config, loader);
    } catch (const std::exception& error) {
        std::cerr << "PyAppExec: " << error.what() << '\n';
        return 1;
    }
}
