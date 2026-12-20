#ifndef LAUNCHER_HPP
#define LAUNCHER_HPP

#include "CliParser.hpp"
#include "ConfigLoader.hpp"
#include "SpecConfig.hpp"

class Launcher
{
public:
    int run(const CliOptions& options, const SpecConfig& config,
            const ConfigLoader& loader, int argc, char** argv) const;
};

#endif
