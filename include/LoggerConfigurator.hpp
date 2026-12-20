#ifndef LOGGERCONFIGURATOR_HPP
#define LOGGERCONFIGURATOR_HPP

#include "SpecConfig.hpp"

class LoggerConfigurator
{
public:
    explicit LoggerConfigurator(const SpecConfig& specConfig);
    void apply(bool forceConsole = false) const;

private:
    const SpecConfig& specConfig_;
};

#endif
