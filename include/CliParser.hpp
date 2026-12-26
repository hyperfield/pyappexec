#ifndef CLIPARSER_HPP
#define CLIPARSER_HPP

#include "PythonManager.hpp"
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

struct CliOptions
{
    bool forceCli{false};
    bool resetGuiPreference{false};
    bool resetVirtualEnv{false};
    bool showVersion{false};
    bool showHelp{false};
    bool guiWorker{false};
    bool closeAfterLaunch{false};
    PythonSelection python;
    std::optional<std::string> configOverride;
    std::vector<std::string> forwardedArgs;
};

std::vector<std::string> guiWorkerArguments(const CliOptions& options, const std::filesystem::path& configPath);

class CliParser
{
public:
    CliParser(int argc, char** argv);
    CliOptions parse() const;
    void printHelp() const;

private:
    std::vector<std::string> arguments_;
};

#endif
