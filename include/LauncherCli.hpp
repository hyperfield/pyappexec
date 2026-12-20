#ifndef LAUNCHERCLI_HPP
#define LAUNCHERCLI_HPP

#include "CliParser.hpp"
#include "ConfigLoader.hpp"
#include "SpecConfig.hpp"

class LauncherCli
{
public:
    static void prepareEnvironment();
    int run(const CliOptions& options, const SpecConfig& config, const ConfigLoader& loader) const;
};

#endif
