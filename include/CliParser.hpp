#ifndef CLIPARSER_HPP
#define CLIPARSER_HPP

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
    std::optional<std::string> configOverride;
    std::vector<std::string> forwardedArgs;
};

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
