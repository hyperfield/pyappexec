#ifndef GUIRUNNER_HPP
#define GUIRUNNER_HPP

#include <filesystem>
#include <string>
#include <vector>

int runGuiApplication(int argc, char** argv,
                      const std::vector<std::string>& forwardedArgs,
                      const std::filesystem::path& configPath,
                      const std::filesystem::path& guiStatePath,
                      const std::string& appDisplayName,
                      bool autoSuppressAfterSuccess);

#endif
