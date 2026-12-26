#include "PythonProject.hpp"
#include "installer/ProjectInspector.hpp"
#include "installer/SettingsModel.hpp"
#include "AppPaths.hpp"

#include <algorithm>
#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#endif

namespace installer {
namespace {
namespace fs = std::filesystem;

bool isFile(const fs::path& path)
{
    std::error_code error;
    return fs::is_regular_file(path, error);
}

std::string relativeName(const fs::path& path, const fs::path& root)
{
    const auto name = path.lexically_relative(root).generic_u8string();
    return std::string(name.begin(), name.end());
}

std::string findEntry(const fs::path& directory, const fs::path& filename, const fs::path& root)
{
    if (isFile(directory / filename)) {
        return relativeName(directory / filename, root);
    }

    std::error_code error;
    std::vector<fs::path> children;
    auto entry = fs::directory_iterator(directory, fs::directory_options::skip_permission_denied, error);
    for (; !error && entry != fs::directory_iterator{}; entry.increment(error)) {
        std::error_code statusError;
        if (!entry->is_directory(statusError) || AppPaths::isLink(entry->path())) {
            continue;
        }
        const auto name = AppPaths::toUtf8(entry->path().filename());
        if (name.starts_with('.') || name == "build" || name == "dist" || name == "__pycache__" ||
            name.ends_with(".app") || fs::exists(entry->path() / "pyvenv.cfg", statusError)) {
            continue;
        }
#ifdef _WIN32
        const DWORD attributes = GetFileAttributesW(entry->path().c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_HIDDEN)) {
            continue;
        }
#endif
        children.push_back(entry->path());
    }
    std::sort(children.begin(), children.end());
    for (const auto& child : children) {
        if (auto match = findEntry(child, filename, root); !match.empty()) {
            return match;
        }
    }
    return {};
}

} // namespace

InspectionResult ProjectInspector::inspect(const std::string& projectRoot) const
{
    InspectionResult result;
    std::error_code error;
    if (trimText(projectRoot).empty()) {
        result.notes.push_back("Select an existing project directory.");
        return result;
    }
    const auto directory = AppPaths::fromUtf8(projectRoot);
    if (!fs::is_directory(directory, error)) {
        result.notes.push_back("Select an existing project directory.");
        return result;
    }
    const auto root = fs::absolute(directory).lexically_normal();
    result.success = true;
    result.suggestedAppName = AppPaths::toUtf8(root.filename().empty() ? root.parent_path().filename() : root.filename());
    std::string packageName = result.suggestedAppName;
    std::replace(packageName.begin(), packageName.end(), '-', '_');

    if (isFile(root / "requirements.txt")) {
        result.suggestedRequirementsPath = "requirements.txt";
    }
    if (isFile(root / "pyproject.toml")) {
        try {
            const auto metadata = PythonProject::load(root / "pyproject.toml");
            if (metadata.hasMetadata && result.suggestedRequirementsPath.empty()) {
                result.suggestedRequirementsPath = "pyproject.toml";
            }
            if (const auto script = metadata.preferredScript(); !script.empty()) {
                result.suggestedExecPath = "script:" + script;
                return result;
            }
            if (!metadata.scripts.empty()) {
                std::string choices;
                for (const auto& item : metadata.scripts) {
                    choices += " script:" + item.first;
                }
                result.notes.push_back("Multiple entry points found. Choose one of" + choices);
                return result;
            }
        } catch (const std::exception& error) {
            result.notes.push_back(error.what());
        }
    }
    if (result.suggestedRequirementsPath.empty()) {
        result.notes.push_back("No dependency manifest selected.");
    }

    const std::vector<std::string> candidates{
        "src/" + packageName + "/__main__.py",
        packageName + "/__main__.py",
        "src/" + packageName + "/main.py",
        packageName + "/main.py",
        "__main__.py",
        "main.py"
    };
    for (const auto& candidate : candidates) {
        if (isFile(root / AppPaths::fromUtf8(candidate))) {
            result.suggestedExecPath = candidate;
            break;
        }
    }
    if (result.suggestedExecPath.empty()) {
        result.suggestedExecPath = findEntry(root, "__main__.py", root);
    }
    if (result.suggestedExecPath.empty()) {
        result.suggestedExecPath = findEntry(root, "main.py", root);
    }
    if (result.suggestedExecPath.empty()) {
        result.notes.push_back("Could not automatically locate an entry point. Enter a script path, -m module, or module:function.");
    }
    return result;
}

} // namespace installer
