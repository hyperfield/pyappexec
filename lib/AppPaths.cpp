#include "AppPaths.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace AppPaths {
namespace fs = std::filesystem;

namespace {

constexpr const char* kOwnerFile = ".pyappexec-owner";

fs::path homeDirectory()
{
#ifdef _WIN32
    if (const wchar_t* home = _wgetenv(L"USERPROFILE"); home && *home) {
        return fs::path(home);
    }
#else
    if (const char* home = std::getenv("HOME"); home && *home) {
        return fs::path(home);
    }
#endif
    return fs::current_path();
}

std::string readOwner(const fs::path& directory)
{
    const fs::path marker = directory / kOwnerFile;
    if (isLink(marker)) {
        throw std::runtime_error("Unsafe ownership marker: " + toUtf8(marker));
    }
    std::ifstream in(marker);
    std::string owner;
    std::getline(in, owner);
    if (!owner.empty() && owner.back() == '\r') {
        owner.pop_back();
    }
    return owner;
}

bool asciiAlphanumeric(char ch)
{
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
           (ch >= '0' && ch <= '9');
}

} // namespace

std::string osPrefix()
{
#ifdef _WIN32
    return "Windows";
#elif defined(__APPLE__)
    return "MacOS";
#elif defined(__linux__)
    return "Linux";
#else
    throw std::runtime_error("Unsupported OS");
#endif
}

std::string sanitizeAppId(const std::string& appId)
{
    std::string result;
    for (char ch : appId) {
        if (asciiAlphanumeric(ch)) {
            result.push_back(ch);
        }
        if (result.size() == 40) {
            break;
        }
    }
    return result.empty() ? "pyappexec" : result;
}

fs::path defaultConfigRoot(const std::string& appId)
{
    const std::string id = sanitizeAppId(appId);
#ifdef _WIN32
    if (const wchar_t* local = _wgetenv(L"LOCALAPPDATA"); local && *local) {
        return fs::path(local) / "PyAppExec" / id;
    }
    if (const wchar_t* roaming = _wgetenv(L"APPDATA"); roaming && *roaming) {
        return fs::path(roaming) / "PyAppExec" / id;
    }
    return fs::current_path() / "PyAppExec" / id;
#elif defined(__APPLE__)
    return homeDirectory() / "Library" / "Application Support" / "PyAppExec" / id;
#else
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        return fs::absolute(fs::path(xdg)) / "pyappexec" / id;
    }
    return homeDirectory() / ".local" / "share" / "pyappexec" / id;
#endif
}

fs::path fromUtf8(const std::string& value)
{
    return fs::u8path(value);
}

std::string toUtf8(const fs::path& value)
{
    auto utf8 = value.u8string();
    return std::string(utf8.begin(), utf8.end());
}

std::string expandEnvironmentVariables(const std::string& value)
{
#ifdef _WIN32
    const std::wstring input = fromUtf8(value).wstring();
    const DWORD length = ExpandEnvironmentStringsW(input.c_str(), nullptr, 0);
    if (length) {
        std::wstring output(length, L'\0');
        const DWORD written = ExpandEnvironmentStringsW(input.c_str(), output.data(), length);
        if (written && written <= length) {
            output.resize(written - 1);
            return toUtf8(fs::path(output));
        }
    }
#endif
    return value;
}

fs::path resolve(const std::string& value, const fs::path& base)
{
    if (value.empty()) {
        return {};
    }
    const fs::path path = fromUtf8(expandEnvironmentVariables(value));
    return fs::absolute(path.is_absolute() ? path : base / path).lexically_normal();
}

fs::path normalize(const fs::path& path)
{
    std::error_code ec;
    fs::path result = fs::weakly_canonical(path, ec);
    return ec ? fs::absolute(path).lexically_normal() : result;
}

fs::path filesystemPath(const fs::path& path)
{
#ifdef _WIN32
    // Extended-length paths also work when the system-wide long-path setting
    // is disabled. Keep the original path for display and child processes.
    const auto absolute = fs::absolute(path).lexically_normal().make_preferred().wstring();
    if (absolute.starts_with(L"\\\\?\\") || absolute.starts_with(L"\\\\.\\")) {
        return absolute;
    }
    if (absolute.starts_with(L"\\\\")) {
        return fs::path(L"\\\\?\\UNC\\" + absolute.substr(2));
    }
    return fs::path(L"\\\\?\\" + absolute);
#else
    return path;
#endif
}

bool isLink(const fs::path& path)
{
    std::error_code ec;
    if (fs::is_symlink(fs::symlink_status(path, ec))) {
        return true;
    }
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    return false;
#endif
}

bool safeFilename(const std::string& name)
{
    if (name.empty() || name == "." || name == ".." ||
        name.find_first_of("/\\:<>|?*\"") != std::string::npos ||
        name.back() == '.' || name.back() == ' ') {
        return false;
    }
    for (unsigned char ch : name) {
        if (ch < 32) {
            return false;
        }
    }
    std::string stem = name.substr(0, name.find('.'));
    std::transform(stem.begin(), stem.end(), stem.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
    while (!stem.empty() && stem.back() == ' ') {
        stem.pop_back();
    }
    return stem != "CON" && stem != "PRN" && stem != "AUX" && stem != "NUL" &&
           !(stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) &&
             stem.back() >= '1' && stem.back() <= '9');
}

bool contains(const fs::path& parent, const fs::path& path)
{
    const fs::path normalizedParent = normalize(parent);
    const fs::path normalizedPath = normalize(path);
    auto left = normalizedParent.begin();
    auto right = normalizedPath.begin();
    for (; left != normalizedParent.end(); ++left, ++right) {
        if (right == normalizedPath.end()) {
            return false;
        }
#ifdef _WIN32
        if (_wcsicmp(left->c_str(), right->c_str()) != 0) {
            return false;
        }
#else
        if (*left != *right) {
            return false;
        }
#endif
    }
    return true;
}

State stateFromConfig(const SpecConfig& config)
{
    const std::string section = osPrefix() + ":main";
    State state;
    state.appId = sanitizeAppId(config.get_value(section, "app_id"));
    state.configDir = fs::absolute(config.getConfigDir()).lexically_normal();
    state.appDir = resolve(config.get_value(section, "python_app_dir"), state.configDir);
    if (state.appDir.empty()) {
        state.appDir = state.configDir;
    }
    state.configRoot = resolve(config.get_value(section, "config_root"), state.configDir);
    if (state.configRoot.empty()) {
        state.configRoot = fs::absolute(defaultConfigRoot(state.appId)).lexically_normal();
    }
    state.venv = resolve(config.get_value(section, "virtual_env_dir"), state.appDir);
    if (state.venv.empty()) {
        state.venv = state.configRoot / "venv";
    }
    return state;
}

fs::path venvPython(const State& state)
{
#ifdef _WIN32
    return state.venv / "Scripts" / "python.exe";
#else
    return state.venv / "bin" / "python";
#endif
}

fs::path guiPreference(const State& state)
{
    return state.configRoot / ".pyappexec_gui_pref";
}

fs::path managedPythonDirectory(const State& state)
{
    return state.configRoot / "python-runtime";
}

bool safeManagedDirectory(const State& state, const fs::path& directory)
{
    if (directory.empty() || isLink(directory)) {
        return false;
    }
    const fs::path path = normalize(directory);
    return path != path.root_path() &&
           !contains(path, state.appDir) &&
           !contains(path, state.configDir) &&
           !contains(path, state.configRoot) &&
           !contains(path, homeDirectory());
}

std::string directoryOwner(const fs::path& directory)
{
    if (isLink(directory)) {
        throw std::runtime_error("Unsafe linked managed directory: " + toUtf8(directory));
    }
    return readOwner(directory);
}

bool ownsDirectory(const fs::path& directory, const std::string& appId)
{
    return !isLink(directory) && readOwner(directory) == appId;
}

void markDirectory(const fs::path& directory, const std::string& appId)
{
    if (isLink(directory)) {
        throw std::runtime_error("Refusing to manage a linked directory: " + toUtf8(directory));
    }
    fs::create_directories(directory);
    const fs::path marker = directory / kOwnerFile;
    const std::string owner = readOwner(directory);
    if (!owner.empty() && owner != appId) {
        throw std::runtime_error("Directory belongs to another application: " + toUtf8(directory));
    }
    if (owner == appId) {
        return;
    }
    std::ofstream out(marker, std::ios::trunc);
    if (!(out << appId << '\n') || !(out.flush())) {
        throw std::runtime_error("Unable to record ownership of " + toUtf8(directory));
    }
}

bool hasVenvMarker(const State& state)
{
    const fs::path marker = state.venv / "pyvenv.cfg";
    return !isLink(state.venv) && !isLink(marker) && fs::is_regular_file(marker);
}

void removeTree(const fs::path& path)
{
    const auto target = filesystemPath(path);
    std::error_code ec;
    const auto status = fs::symlink_status(target, ec);
    if (ec == std::errc::no_such_file_or_directory || status.type() == fs::file_type::not_found) {
        return;
    }
    if (ec) {
        throw fs::filesystem_error("Inspecting managed path", path, ec);
    }
    if (fs::is_directory(status) && !isLink(target)) {
        for (const auto& entry : fs::directory_iterator(target)) {
            removeTree(entry.path());
        }
    }
    fs::remove(target);
}

struct Lock::Handle {
#ifdef _WIN32
    HANDLE file{INVALID_HANDLE_VALUE};
    OVERLAPPED offset{};
#else
    int file{-1};
#endif
};

Lock::Lock(const fs::path& file) : handle_(std::make_unique<Handle>())
{
    fs::create_directories(file.parent_path());
    if (isLink(file)) {
        throw std::runtime_error("Unsafe lock file: " + toUtf8(file));
    }
#ifdef _WIN32
    handle_->file = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle_->file == INVALID_HANDLE_VALUE) {
        throw std::system_error(GetLastError(), std::system_category(), "Opening application lock");
    }
    if (!LockFileEx(handle_->file, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &handle_->offset)) {
        DWORD error = GetLastError();
        CloseHandle(handle_->file);
        throw std::system_error(error, std::system_category(), "Locking application");
    }
#else
    int flags = O_CREAT | O_RDWR | O_CLOEXEC;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    handle_->file = ::open(file.c_str(), flags, 0600);
    if (handle_->file < 0) {
        throw std::system_error(errno, std::generic_category(), "Opening application lock");
    }
    int result;
    do {
        result = ::flock(handle_->file, LOCK_EX);
    } while (result < 0 && errno == EINTR);
    if (result < 0) {
        int error = errno;
        ::close(handle_->file);
        throw std::system_error(error, std::generic_category(), "Locking application");
    }
#endif
}

Lock::~Lock()
{
#ifdef _WIN32
    UnlockFileEx(handle_->file, 0, 1, 0, &handle_->offset);
    CloseHandle(handle_->file);
#else
    ::close(handle_->file);
#endif
}

StateLocks::StateLocks(const State& state)
{
    if (!safeManagedDirectory(state, state.venv)) {
        throw std::runtime_error("Unsafe virtual environment location: " + toUtf8(state.venv));
    }
    fs::path venvLock = normalize(state.venv);
    venvLock += ".pyappexec.lock";
    std::vector<fs::path> paths{normalize(state.configRoot) / ".pyappexec.lock", venvLock};
    std::sort(paths.begin(), paths.end());
    paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
    for (const auto& path : paths) {
        locks_.push_back(std::make_unique<Lock>(path));
    }
}

std::size_t clearDownloadCache(const State& state)
{
    const auto directory = state.configRoot / "distrib";
    if (!fs::exists(directory) && !isLink(directory)) {
        return 0;
    }
    if (!safeManagedDirectory(state, directory) || !ownsDirectory(directory, state.appId) ||
        normalize(directory) == normalize(state.configDir / "distrib") ||
        contains(directory, state.venv) || contains(state.venv, directory)) {
        throw std::runtime_error("Cannot verify a private download cache: " + toUtf8(directory));
    }

    // Extracted tools and their locks live here too. Only archive/receipt pairs
    // produced by cacheArtifact are disposable, even in an owned directory.
    constexpr std::string_view suffix = ".pyappexec-sha256";
    std::vector<fs::path> receipts;
    for (const auto& item : fs::directory_iterator(directory)) {
        const auto name = toUtf8(item.path().filename());
        if (name.ends_with(suffix) && !isLink(item.path()) && item.is_regular_file()) {
            receipts.push_back(item.path());
        }
    }
    std::size_t removed = 0;
    for (const auto& receipt : receipts) {
        const auto name = toUtf8(receipt.stem());
        if (!safeFilename(name) || name.starts_with(".pyappexec")) {
            continue;
        }
        std::ifstream input(receipt, std::ios::binary);
        std::string source, digest, extra;
        if (!std::getline(input, source) || !std::getline(input, digest) || std::getline(input, extra)) {
            continue;
        }
        if (source.ends_with('\r')) {
            source.pop_back();
        }
        if (digest.ends_with('\r')) {
            digest.pop_back();
        }
        if (source.empty() || digest.size() != 64 ||
            digest.find_first_not_of("0123456789abcdefABCDEF") != digest.npos) {
            continue;
        }
        input.close();
        const auto archive = directory / receipt.stem();
        if (isLink(archive) || (fs::exists(archive) && !fs::is_regular_file(archive))) {
            continue;
        }
        fs::remove(archive);
        fs::remove(receipt);
        ++removed;
    }
    return removed;
}

void resetVenv(const State& state)
{
    if (!safeManagedDirectory(state, state.venv)) {
        throw std::runtime_error("Unsafe virtual environment location: " + toUtf8(state.venv));
    }
    if (!fs::exists(state.venv)) {
        return;
    }
    const std::string owner = readOwner(state.venv);
    if ((!owner.empty() && owner != state.appId) ||
        (owner.empty() && !hasVenvMarker(state))) {
        throw std::runtime_error("Cannot verify virtual environment ownership: " + toUtf8(state.venv));
    }
    removeTree(state.venv);
}

void removeManagedState(const State& state)
{
    resetVenv(state);
    const auto runtime = managedPythonDirectory(state);
    if (fs::exists(runtime) && safeManagedDirectory(state, runtime) && ownsDirectory(runtime, state.appId)) {
        removeTree(runtime);
    }
    const fs::path distrib = state.configRoot / "distrib";
    const bool defaultRoot = normalize(state.configRoot) == normalize(defaultConfigRoot(state.appId));
    if (fs::exists(distrib) && safeManagedDirectory(state, distrib) &&
        (ownsDirectory(distrib, state.appId) || defaultRoot)) {
        removeTree(distrib);
    }
    const auto preference = guiPreference(state);
    if (fs::is_regular_file(preference) || isLink(preference)) {
        fs::remove(preference);
    }
}

} // namespace AppPaths
