#include "PythonManager.hpp"
#include "AppPaths.hpp"
#include "Utils.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <regex>
#include <set>
#include <sstream>
#include <spdlog/spdlog.h>

namespace fs = std::filesystem;

namespace {

std::string trim(std::string value)
{
    auto notSpace = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), notSpace));
    value.erase(std::find_if(value.rbegin(), value.rend(), notSpace).base(), value.end());
    return value;
}

struct Interpreter {
    std::string version;
    fs::path executable;
};

Interpreter probe(const fs::path& candidate)
{
    const std::string output =
        Utils::runPythonScriptFromResourceAndCaptureOutput("get_python_version.py", candidate);
    std::istringstream lines(output);
    std::string version;
    std::string executable;
    std::getline(lines, version);
    std::getline(lines, executable);
    version = trim(version);
    executable = trim(executable);
    if (!Utils::isVersionAtLeast(version, version)) {
        throw std::runtime_error("Interpreter returned an invalid Python version.");
    }
    auto resolved = Utils::findExecutable(executable);
    return {version, resolved.empty() ? candidate : resolved};
}

} // namespace

void PythonManager::invalidate()
{
    attempted_ = false;
    cachedPythonCommand_.clear();
    cachedPythonVersion_.clear();
    requiredVersion_.clear();
}

bool PythonManager::select(const std::string& required)
{
    if (attempted_ && requiredVersion_ == required) {
        return !cachedPythonVersion_.empty() &&
               (required.empty() || Utils::isVersionAtLeast(cachedPythonVersion_, required));
    }
    invalidate();
    attempted_ = true;
    requiredVersion_ = required;
    std::vector<fs::path> candidates;
    std::set<fs::path> seen;
    const auto add = [&](const fs::path& candidate) {
        auto path = Utils::findExecutable(AppPaths::toUtf8(candidate));
        if (!path.empty() && seen.insert(path).second) {
            candidates.push_back(std::move(path));
        }
    };

#ifdef _WIN32
    if (const wchar_t* overridePython = _wgetenv(L"PYAPPEXEC_PYTHON");
        overridePython && *overridePython) {
        add(fs::path(overridePython));
    }
#else
    if (const char* overridePython = std::getenv("PYAPPEXEC_PYTHON");
        overridePython && *overridePython) {
        add(fs::path(overridePython));
    }
#endif

#ifdef __APPLE__
    add("/opt/homebrew/bin/python3");
    add("/usr/local/bin/python3");
    add("/Library/Frameworks/Python.framework/Versions/Current/bin/python3");
#endif

    const auto paths = Utils::executableSearchDirectories();
    for (const auto& directory : paths) {
#ifdef _WIN32
        add(directory / "py.exe");
        add(directory / "python3.exe");
        add(directory / "python.exe");
#else
        add(directory / "python3");
        add(directory / "python");
#endif
    }

    // Some distributions install versioned interpreters alongside an older
    // default python3. Include them as additional candidates.
    const std::regex versionedPython(
#ifdef _WIN32
        R"(^python3\.[0-9]+\.exe$)", std::regex::icase
#else
        R"(^python3\.[0-9]+$)"
#endif
    );
    for (const auto& directory : paths) {
        std::error_code ec;
        for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
            if (std::regex_match(AppPaths::toUtf8(it->path().filename()), versionedPython)) {
                add(it->path());
            }
        }
    }

#ifdef _WIN32
    const auto scanPythonDirs = [&](const fs::path& directory) {
        std::error_code ec;
        for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_directory(ec) && it->path().filename().wstring().starts_with(L"Python")) {
                add(it->path() / "python.exe");
                add(it->path() / "python3.exe");
            }
        }
    };
    if (const wchar_t* local = _wgetenv(L"LOCALAPPDATA"); local && *local) {
        const fs::path base(local);
        scanPythonDirs(base / "Programs" / "Python");
        add(base / "Microsoft" / "WindowsApps" / "python3.exe");
        add(base / "Microsoft" / "WindowsApps" / "python.exe");
    }
    for (const wchar_t* key : {L"ProgramFiles", L"ProgramFiles(x86)"}) {
        if (const wchar_t* directory = _wgetenv(key); directory && *directory) {
            scanPythonDirs(fs::path(directory));
        }
    }
#endif

    for (const auto& candidate : candidates) {
        try {
            auto interpreter = probe(candidate);
            if (required.empty() || Utils::isVersionAtLeast(interpreter.version, required)) {
                cachedPythonVersion_ = std::move(interpreter.version);
                cachedPythonCommand_ = std::move(interpreter.executable);
                return true;
            }
            if (cachedPythonVersion_.empty() ||
                Utils::isVersionAtLeast(interpreter.version, cachedPythonVersion_)) {
                cachedPythonVersion_ = std::move(interpreter.version);
                cachedPythonCommand_ = std::move(interpreter.executable);
            }
        } catch (const std::exception& error) {
            spdlog::debug("Python detection candidate '{}' failed: {}",
                          AppPaths::toUtf8(candidate), error.what());
        }
    }
    return false;
}

std::string PythonManager::probeVersion(const fs::path& path)
{
    try {
        return probe(path).version;
    } catch (const std::exception& error) {
        spdlog::debug("Python probe '{}' failed: {}", AppPaths::toUtf8(path), error.what());
        return {};
    }
}

std::string PythonManager::getPythonVersion()
{
    if (!attempted_) {
        select({});
    }
    return cachedPythonVersion_;
}

std::string PythonManager::getResolvedPythonCommand()
{
    if (!attempted_) {
        select({});
    }
    return AppPaths::toUtf8(cachedPythonCommand_);
}

bool PythonManager::isPythonInstalled()
{
    return !getPythonVersion().empty();
}

bool PythonManager::isPythonVersionAtLeast(const std::string& installed,
                                          const std::string& required)
{
    return Utils::isVersionAtLeast(installed, required);
}

bool PythonManager::isPythonInstalledAndMeetsVersion(const std::string& required)
{
    return select(required);
}
