#ifndef PYTHONMANAGER_HPP
#define PYTHONMANAGER_HPP

#include <filesystem>
#include <string>

class PythonManager
{
public:
    // Select the first compatible interpreter, retaining an observed older
    // version for diagnostics if none meets the requested minimum.
    bool select(const std::string& requiredVersion);
    void invalidate();
    bool isPythonInstalled();
    std::string getPythonVersion();
    std::string getResolvedPythonCommand();
    std::filesystem::path executable() const { return cachedPythonCommand_; }
    bool isPythonVersionAtLeast(const std::string& installed, const std::string& required);
    bool isPythonInstalledAndMeetsVersion(const std::string& requiredVersion);
    static std::string probeVersion(const std::filesystem::path& executable);

private:
    std::filesystem::path cachedPythonCommand_;
    std::string cachedPythonVersion_;
    std::string requiredVersion_;
    bool attempted_{false};
};

#endif
