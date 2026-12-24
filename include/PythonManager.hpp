#ifndef PYTHONMANAGER_HPP
#define PYTHONMANAGER_HPP

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

enum class PythonInstallMode { Automatic, ExistingOnly, Managed };

struct PythonSelection {
    std::optional<std::string> executable;
    PythonInstallMode mode{PythonInstallMode::Automatic};
};

class PythonManager
{
public:
    // Select the first compatible interpreter, retaining an observed older
    // version for diagnostics if none meets the requested minimum.
    bool select(const std::string& requiredVersion);
    void setCandidates(std::vector<std::filesystem::path> preferred, bool onlyPreferred = false);
    void invalidate();
    bool isPythonInstalled();
    std::string getPythonVersion();
    std::string getResolvedPythonCommand();
    std::filesystem::path executable() const { return cachedPythonCommand_; }
    bool isPythonVersionAtLeast(const std::string& installed, const std::string& required);
    bool isPythonInstalledAndMeetsVersion(const std::string& requiredVersion);
    static std::string probeVersion(const std::filesystem::path& executable);
    static std::filesystem::path baseExecutable(const std::filesystem::path& executable);

private:
    std::filesystem::path cachedPythonCommand_;
    std::string cachedPythonVersion_;
    std::string requiredVersion_;
    std::vector<std::filesystem::path> preferredCandidates_;
    bool onlyPreferred_{false};
    bool attempted_{false};
    bool selected_{false};
};

#endif
