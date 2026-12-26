#include "ManagedPython.hpp"
#include "Archive.hpp"
#include "PythonManager.hpp"
#include "Utils.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <optional>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <spdlog/spdlog.h>

namespace ManagedPython {
namespace {
namespace fs = std::filesystem;

constexpr std::string_view releaseBase = "https://github.com/astral-sh/python-build-standalone/releases/";

std::string targetTriple()
{
#if defined(_WIN32)
#if defined(_M_ARM64) || defined(__aarch64__)
    return "aarch64-pc-windows-msvc";
#elif defined(_M_X64) || defined(__x86_64__)
    return "x86_64-pc-windows-msvc";
#elif defined(_M_IX86) || defined(__i386__)
    return "i686-pc-windows-msvc";
#endif
#elif defined(__APPLE__)
#if defined(__aarch64__) || defined(__arm64__)
    return "aarch64-apple-darwin";
#elif defined(__x86_64__)
    return "x86_64-apple-darwin";
#endif
#elif defined(__linux__) && defined(__GLIBC__)
#if defined(__aarch64__)
    return "aarch64-unknown-linux-gnu";
#elif defined(__x86_64__)
    return "x86_64-unknown-linux-gnu";
#endif
#endif
    return {};
}

struct Download {
    std::string url;
    std::string sha256;
};

struct Release {
    std::array<unsigned long, 3> version;
    std::string filename;
    std::string tag;
    std::string sha256;
    bool stripped;
};

Download selectRelease(const fs::path& checksums, const std::string& target,
                       const PythonVersionConstraint& required)
{
    const std::regex filenamePattern("^cpython-([0-9]{1,3})\\.([0-9]{1,3})\\.([0-9]{1,3})\\+"
                                     "([0-9]{8})-" + target + "-install_only(_stripped)?\\.tar\\.gz$");
    const std::regex digestPattern("[0-9a-f]{64}");
    std::ifstream input(checksums);
    std::optional<Release> best;
    std::string line;
    while (std::getline(input, line)) {
        std::istringstream fields(line);
        std::string digest;
        std::string filename;
        if (!(fields >> digest >> filename) || !std::regex_match(digest, digestPattern)) {
            continue;
        }
        if (filename.starts_with('*')) {
            filename.erase(0, 1);
        }
        std::smatch match;
        if (!std::regex_match(filename, match, filenamePattern)) {
            continue;
        }
        const auto version = match.str(1) + "." + match.str(2) + "." + match.str(3);
        if (!required.matches(version)) {
            continue;
        }
        Release candidate{{std::stoul(match.str(1)), std::stoul(match.str(2)), std::stoul(match.str(3))},
                          filename, match.str(4), digest, match[5].matched};
        // Prefer the nearest compatible major/minor series and its latest
        // patch, reducing unnecessary changes to the app's Python version.
        const auto series = std::pair(candidate.version[0], candidate.version[1]);
        if (!best) {
            best = std::move(candidate);
            continue;
        }
        const auto previousSeries = std::pair(best->version[0], best->version[1]);
        if (series < previousSeries || (series == previousSeries &&
            (candidate.version[2] > best->version[2] ||
             (candidate.version[2] == best->version[2] && candidate.stripped && !best->stripped)))) {
            best = std::move(candidate);
        }
    }
    if (!best) {
        throw std::runtime_error("No standalone Python matching " + required.description() +
                                 " is available for " + target + " in the current release.");
    }
    auto filename = best->filename;
    filename.replace(filename.find('+'), 1, "%2B");
    return {std::string(releaseBase) + "download/" + best->tag + "/" + filename, best->sha256};
}

fs::path executableIn(const fs::path& directory)
{
#ifdef _WIN32
    return directory / "python" / "python.exe";
#else
    return directory / "python" / "bin" / "python3";
#endif
}

bool safeRuntimeRoot(const AppPaths::State& state, const fs::path& root)
{
    return AppPaths::safeManagedDirectory(state, root) &&
           !AppPaths::contains(root, state.venv) && !AppPaths::contains(state.venv, root);
}

std::string validateRuntime(const fs::path& directory, const PythonVersionConstraint& required)
{
    const auto executable = executableIn(directory);
    if (!fs::is_regular_file(executable) || !AppPaths::contains(directory, executable)) {
        throw std::runtime_error("The downloaded archive does not contain the expected Python executable.");
    }
    const auto version = PythonManager::probeVersion(executable);
    if (!std::regex_match(version, std::regex("[0-9]+\\.[0-9]+\\.[0-9]+")) ||
        !required.matches(version)) {
        throw std::runtime_error("Downloaded Python " + version + " does not satisfy " + required.description() + ".");
    }
    // A managed interpreter needs to create virtual environments with pip,
    // and must resolve its own prefix inside the extracted runtime.
    std::string prefix = Utils::runAndCaptureOutput(executable,
        {"-I", "-c", "import sys, venv, ensurepip; print(sys.prefix)"});
    while (!prefix.empty() && (prefix.back() == '\n' || prefix.back() == '\r')) {
        prefix.pop_back();
    }
    if (prefix.empty() || !AppPaths::contains(directory, AppPaths::fromUtf8(prefix))) {
        throw std::runtime_error("The downloaded Python runtime is not relocatable.");
    }
    return version;
}

class StageDirectory {
public:
    StageDirectory(const fs::path& root, const std::string& appId)
        : path_(Utils::uniqueSibling(root / ".stage"))
    {
        if (!fs::create_directory(path_)) {
            throw std::runtime_error("Unable to create a Python installation staging directory.");
        }
        try {
            AppPaths::markDirectory(path_, appId);
        } catch (...) {
            AppPaths::removeTree(path_);
            throw;
        }
    }

    ~StageDirectory()
    {
        try {
            AppPaths::removeTree(path_);
        } catch (const std::exception& error) {
            spdlog::warn("Unable to clean up Python installation staging directory: {}", error.what());
        }
    }
    StageDirectory(const StageDirectory&) = delete;
    StageDirectory& operator=(const StageDirectory&) = delete;
    const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

} // namespace

std::vector<std::filesystem::path> candidates(const AppPaths::State& state)
{
    std::vector<fs::path> result;
    const auto root = AppPaths::managedPythonDirectory(state);
    if (!fs::is_directory(root) || !safeRuntimeRoot(state, root) || !AppPaths::ownsDirectory(root, state.appId)) {
        return result;
    }
    for (const auto& entry : fs::directory_iterator(root)) {
        const auto path = entry.path();
        if (entry.is_directory() && AppPaths::toUtf8(path.filename()).starts_with("python-") &&
            AppPaths::ownsDirectory(path, state.appId)) {
            const auto executable = executableIn(path);
            if (fs::is_regular_file(executable) && AppPaths::contains(path, executable)) {
                result.push_back(executable);
            }
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

std::filesystem::path install(const AppPaths::State& state, const PythonVersionConstraint& required,
                              const std::string& archiveUrl, const std::string& archiveSha256)
{
    const auto root = AppPaths::managedPythonDirectory(state);
    if (!safeRuntimeRoot(state, root) || (fs::exists(root) &&
        (!fs::is_directory(root) || (!AppPaths::ownsDirectory(root, state.appId) && !fs::is_empty(root))))) {
        throw std::runtime_error("Refusing to use an unrelated Python installation directory: " + AppPaths::toUtf8(root));
    }
    AppPaths::markDirectory(root, state.appId);
    // The caller holds the per-application state lock. Only remove staging
    // directories recorded as ours, including those left by an interruption.
    for (const auto& entry : fs::directory_iterator(root)) {
        const auto path = entry.path();
        if (AppPaths::toUtf8(path.filename()).starts_with(".stage.pyappexec-") &&
            entry.is_directory() && AppPaths::ownsDirectory(path, state.appId)) {
            AppPaths::removeTree(path);
        }
    }
    StageDirectory stage(root, state.appId);
    Download download{archiveUrl, archiveSha256};
    const bool defaultSource = archiveUrl.empty();
    if (defaultSource) {
        const auto target = targetTriple();
        if (target.empty()) {
            throw std::runtime_error("Automatic standalone Python downloads are unavailable for this architecture.");
        }
        const auto manifest = stage.path() / "SHA256SUMS";
        if (!Utils::downloadFile(std::string(releaseBase) + "latest/download/SHA256SUMS", manifest, {}, true)) {
            throw std::runtime_error("Unable to retrieve the standalone Python release checksums.");
        }
        download = selectRelease(manifest, target, required);
    }
    if (!std::regex_match(download.sha256, std::regex("[0-9a-f]{64}"))) {
        throw std::runtime_error("A valid SHA-256 checksum is required for a managed Python archive.");
    }
    const auto archive = stage.path() / "python.tar.gz";
    spdlog::info("Downloading a compatible Python runtime for this application.");
    if (!Utils::downloadFile(download.url, archive, download.sha256, defaultSource)) {
        throw std::runtime_error("Unable to download or verify the managed Python runtime.");
    }
    const auto extracted = stage.path() / "runtime";
    fs::create_directory(extracted);
    spdlog::info("Extracting the managed Python runtime...");
    Archive::extract(archive, extracted);
    const auto version = validateRuntime(extracted, required);
    AppPaths::markDirectory(extracted, state.appId);

    auto destination = root / ("python-" + version + "-" + download.sha256.substr(0, 12));
    if (fs::exists(destination) || AppPaths::isLink(destination)) {
        // Existing virtual environments may still refer to an older copy.
        // Keep that runtime available and publish this installation separately.
        destination = Utils::uniqueSibling(destination);
    }
    fs::rename(extracted, destination);
    try {
        validateRuntime(destination, required);
    } catch (...) {
        AppPaths::removeTree(destination);
        throw;
    }
    const auto executable = executableIn(destination);
    spdlog::info("Managed Python {} installed at {}", version, AppPaths::toUtf8(executable));
    return executable;
}

} // namespace ManagedPython
