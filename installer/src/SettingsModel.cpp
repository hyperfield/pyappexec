#include "installer/SettingsModel.hpp"
#include "AppPaths.hpp"

#include <algorithm>
#include <random>

namespace installer {

std::string trimText(std::string_view value)
{
    const auto first = value.find_first_not_of(" \t\r\n\f\v");
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = value.find_last_not_of(" \t\r\n\f\v");
    return std::string(value.substr(first, last - first + 1));
}

std::string lowerAscii(std::string value)
{
    for (char& ch : value) {
        if (ch >= 'A' && ch <= 'Z') {
            ch += 'a' - 'A';
        }
    }
    return value;
}

std::string generateAppId()
{
    constexpr std::string_view alphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ0123456789";
    std::random_device random;
    std::uniform_int_distribution<std::size_t> index(0, alphabet.size() - 1);
    std::string id;
    id.reserve(10);
    for (int i = 0; i < 10; ++i) {
        id += alphabet[index(random)];
    }
    return id;
}

bool isValidAppId(std::string_view id)
{
    return id.size() >= 6 && id.size() <= 20 &&
           std::all_of(id.begin(), id.end(), [](char ch) {
               return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                      (ch >= '0' && ch <= '9');
           });
}

std::string SettingsModel::normalizedExecutableStem() const
{
    std::string stem = trimText(executableName);
    if (stem.empty()) {
        stem = "pyappexec";
    }
#ifdef _WIN32
    if (lowerAscii(stem).ends_with(".exe")) {
        stem.resize(stem.size() - 4);
    }
#elif defined(__APPLE__)
    if (lowerAscii(stem).ends_with(".app")) {
        stem.resize(stem.size() - 4);
    }
#endif
    return stem;
}

std::string SettingsModel::executableFileName() const
{
    std::string base = normalizedExecutableStem();
#ifdef _WIN32
    return base + ".exe";
#else
    return base;
#endif
}

bool SettingsModel::hasSafeExecutableName() const
{
    const std::string name = executableFileName();
    if (!AppPaths::safeFilename(name)) {
        return false;
    }
    const std::string lowered = lowerAscii(name);
    return lowered != "pyappexec.ini" && lowered != "reset_pyappexec.sh" &&
           lowered != "reset_pyappexec.command" && !lowered.starts_with(".pyappexec-");
}

std::string SettingsModel::launcherArtifactName() const
{
#ifdef __APPLE__
    return bundleName();
#else
    return executableFileName();
#endif
}

#ifdef __APPLE__
std::string SettingsModel::bundleName() const
{
    return normalizedExecutableStem() + ".app";
}
#endif

} // namespace installer
