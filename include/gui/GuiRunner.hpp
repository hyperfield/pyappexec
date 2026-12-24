#ifndef GUIRUNNER_HPP
#define GUIRUNNER_HPP

#include "CliParser.hpp"
#include <filesystem>
#include <string>

int runGuiApplication(int argc, char** argv,
                      const CliOptions& options,
                      const std::filesystem::path& configPath,
                      const std::filesystem::path& guiStatePath,
                      const std::string& appDisplayName,
                      const std::string& pythonDownloadUrl,
                      bool autoSuppressAfterSuccess);

#endif
