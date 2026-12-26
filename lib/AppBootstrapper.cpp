#include "AppBootstrapper.hpp"
#include "ManagedPython.hpp"
#include "Archive.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <spdlog/spdlog.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;
namespace {

std::string trim(std::string value)
{
    auto notSpace = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), notSpace));
    value.erase(std::find_if(value.rbegin(), value.rend(), notSpace).base(), value.end());
    return value;
}

std::string lowercase(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return text;
}

std::string readFile(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return {};
    }
    std::ostringstream contents;
    contents << input.rdbuf();
    return input.bad() ? std::string{} : contents.str();
}

#ifdef _WIN32
constexpr char pathSeparator = ';';
#else
constexpr char pathSeparator = ':';
#endif

// Use the last configured value before falling back to the parent process.
std::string takeSearchPath(Utils::Environment& environment, const std::string& name)
{
    std::string value;
#ifdef _WIN32
    if (const auto* path = _wgetenv(AppPaths::fromUtf8(name).c_str())) {
        value = AppPaths::toUtf8(fs::path(path));
    }
#else
    if (const auto* path = std::getenv(name.c_str())) {
        value = path;
    }
#endif
#ifdef _WIN32
    const auto key = lowercase(name);
#endif
    std::erase_if(environment, [&](const auto& entry) {
#ifdef _WIN32
        const bool matches = lowercase(entry.first) == key;
#else
        const bool matches = entry.first == name;
#endif
        if (matches) {
            value = entry.second;
        }
        return matches;
    });
    return value;
}

void addSourceRoot(const fs::path& appDir, Utils::Environment& environment)
{
    if (fs::is_directory(appDir / "src") && !fs::is_regular_file(appDir / "src" / "__init__.py")) {
        auto path = AppPaths::toUtf8(appDir / "src");
        const auto existing = takeSearchPath(environment, "PYTHONPATH");
        if (!existing.empty()) {
            path += pathSeparator + existing;
        }
        environment.emplace_back("PYTHONPATH", path);
    }
}

std::string packageModule(const fs::path& relative, const fs::path& appDir, Utils::Environment& environment)
{
    if (relative.filename() != "__main__.py" || !relative.has_parent_path()) {
        return {};
    }
    auto package = relative.parent_path();
    // In a src layout the source directory is an import root, not part of the package name.
    const bool srcLayout = *package.begin() == "src" && package != "src" &&
                           !fs::is_regular_file(appDir / "src" / "__init__.py");
    if (srcLayout) {
        package = package.lexically_relative("src");
    }
    std::string module;
    for (const auto& component : package) {
        const auto name = AppPaths::toUtf8(component);
        // A dotted filename would resolve to a different path under python -m.
        if (name.empty() || name.starts_with('-') || name.find('.') != std::string::npos) {
            return {};
        }
        if (!module.empty()) {
            module += '.';
        }
        module += name;
    }
    if (srcLayout) {
        addSourceRoot(appDir, environment);
    }
    return module;
}

Utils::Environment parseEnvironmentAssignments(const std::string& spec)
{
    Utils::Environment assignments;
    std::string token;
    char quote = '\0';
    auto append = [&] {
        auto separator = token.find('=');
        if (trim(token).empty()) {
            token.clear();
            return;
        }
        if (separator == std::string::npos) {
            throw std::runtime_error("Invalid exec_env assignment: " + token);
        }
        std::string key = trim(token.substr(0, separator));
        std::string value = trim(token.substr(separator + 1));
        if (key.empty() || key.find_first_of(" \t\r\n") != std::string::npos) {
            throw std::runtime_error("Invalid environment variable name.");
        }
        if (value.size() >= 2 &&
            ((value.front() == '"' && value.back() == '"') ||
             (value.front() == '\'' && value.back() == '\''))) {
            value = value.substr(1, value.size() - 2);
        }
        assignments.emplace_back(std::move(key), std::move(value));
        token.clear();
    };
    for (char ch : spec) {
        if (quote) {
            if (ch == quote) {
                quote = '\0';
            }
        } else if (ch == '"' || ch == '\'') {
            quote = ch;
        } else if (ch == ';') {
            append();
            continue;
        }
        token.push_back(ch);
    }
    if (quote) {
        throw std::runtime_error("Unterminated quoted exec_env value.");
    }
    append();
    return assignments;
}

// Include both requirements and constraints referenced by pip. Unreadable or
// remote includes disable the cache, so a changed input cannot be silently skipped.
bool hashRequirements(const fs::path& path, std::set<fs::path>& visited, std::string& material)
{
    const fs::path canonical = AppPaths::normalize(path);
    if (!visited.insert(canonical).second) {
        return true;
    }
    if (!fs::is_regular_file(canonical)) {
        return false;
    }
    std::ifstream file(canonical, std::ios::binary);
    if (!file) {
        return false;
    }
    const std::string contents((std::istreambuf_iterator<char>(file)), {});
    if (file.bad()) {
        return false;
    }
    material += AppPaths::toUtf8(canonical) + "\n" + Utils::sha256Text(contents) + "\n";
    std::istringstream lines(contents);
    std::string line;
    std::string logical;
    while (std::getline(lines, line)) {
        line = trim(line);
        if (!line.empty() && line.back() == '\\') {
            logical += line.substr(0, line.size() - 1);
            continue;
        }
        logical += line;
        const std::string current = trim(logical);
        logical.clear();
        if (current.empty() || current.front() != '-') {
            continue;
        }
        auto args = Utils::parseArguments(current);
        if (args.empty()) {
            continue;
        }
        const std::string& option = args.front();
        std::string include;
        if (option == "-r" || option == "-c" || option == "--requirement" || option == "--constraint") {
            if (args.size() < 2) {
                return false;
            }
            include = args[1];
        } else if (option.starts_with("--requirement=") || option.starts_with("--constraint=")) {
            include = option.substr(option.find('=') + 1);
        } else if (option.starts_with("-r") || option.starts_with("-c")) {
            include = option.substr(2);
        } else {
            continue;
        }
        if (include.empty() || include.find("://") != std::string::npos ||
            include.find("${") != std::string::npos ||
            !hashRequirements(canonical.parent_path() / AppPaths::fromUtf8(include), visited, material)) {
            return false;
        }
    }
    return logical.empty();
}

std::string requirementInputs(const fs::path& path)
{
    if (path.filename() == "pyproject.toml") {
        // TOML strings may contain pip flags. Hash the manifest as a whole
        // instead of interpreting its lines as pip requirements.
        std::string material = "pyproject-v1\n" + AppPaths::toUtf8(path) + "\n" + Utils::sha256(path);
        for (const auto* name : {"setup.cfg", "setup.py"}) {
            const auto file = path.parent_path() / name;
            if (fs::is_regular_file(file)) {
                material += std::string("\n") + name + "=" + Utils::sha256(file);
            }
        }
        return Utils::sha256Text(material);
    }
    std::set<fs::path> visited;
    std::string material;
    return hashRequirements(path, visited, material) ? Utils::sha256Text(material) : std::string{};
}

std::vector<fs::path> binariesIn(const fs::path& directory, const std::string& name)
{
    std::vector<fs::path> result;
    if (directory.empty() || !fs::is_directory(directory) || AppPaths::isLink(directory) || name.empty()) {
        return result;
    }
    std::error_code ec;
    for (fs::recursive_directory_iterator it(directory, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        const auto candidate = it->path();
        if (!it->is_regular_file(ec) || !AppPaths::contains(directory, candidate)) {
            continue;
        }
        auto filename = AppPaths::toUtf8(candidate.filename());
#ifdef _WIN32
        const bool matches = lowercase(filename) == lowercase(name) ||
                             lowercase(filename) == lowercase(name + ".exe");
#else
        const bool matches = filename == name;
#endif
        if (matches) {
            if (auto executable = Utils::findExecutable(AppPaths::toUtf8(candidate)); !executable.empty()) {
                result.push_back(std::move(executable));
            }
        }
    }
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
        if (a.native().size() != b.native().size()) {
            return a.native().size() < b.native().size();
        }
        return a < b;
    });
    return result;
}

std::string requirementBinaryName(const Requirement& req)
{
    if (!req.version_check_command.empty()) {
        const auto args = Utils::parseArguments(req.version_check_command);
        if (!args.empty()) {
            return AppPaths::toUtf8(AppPaths::fromUtf8(args.front()).filename());
        }
    }
    return AppPaths::toUtf8(AppPaths::fromUtf8(req.launch_file).filename());
}

} // namespace

AppBootstrapper::AppBootstrapper(const SpecConfig& config, const PythonSelection& selection)
    : specConfig(config), state_(AppPaths::stateFromConfig(config)), pythonMode_(selection.mode)
{
    parseConfig();
    const auto section = getOSPrefix() + ":main";
    if (selection.executable) {
        requestedPython_ = AppPaths::resolve(*selection.executable, fs::current_path());
    } else if (pythonMode_ != PythonInstallMode::Managed) {
        requestedPython_ = AppPaths::resolve(config.get_value(section, "python_executable"), state_.configDir);
    }
    autoInstallPython_ = pythonMode_ == PythonInstallMode::Managed ||
        (pythonMode_ != PythonInstallMode::ExistingOnly &&
         parseBool(config.get_value(section, "python_auto_install"), true));
    if (!requestedPython_.empty()) {
        python.setCandidates({requestedPython_}, true);
    } else {
        python.setCandidates(ManagedPython::candidates(state_), pythonMode_ == PythonInstallMode::Managed);
    }
}

bool AppBootstrapper::parseBool(const std::string& value, bool fallback)
{
    const std::string normalized = lowercase(trim(value));
    if (normalized == "true" || normalized == "1" || normalized == "yes" || normalized == "on") {
        return true;
    }
    if (normalized == "false" || normalized == "0" || normalized == "no" || normalized == "off") {
        return false;
    }
    return fallback;
}

void AppBootstrapper::parseConfig()
{
    const std::string section = getOSPrefix() + ":main";
    python_download_url = specConfig.get_value(section, "python_download_url");
    if (python_download_url.empty()) {
        python_download_url = "https://www.python.org/downloads/";
    }
    const auto expression = trim(specConfig.get_value(section, "python_version"));
    pythonVersion_ = expression.empty()
        ? PythonVersionConstraint::minimum(specConfig.get_value(section, "python_min_ver", true))
        : PythonVersionConstraint::parse(expression);
    python_install_url = trim(specConfig.get_value(section, "python_install_url"));
    python_install_sha256 = lowercase(trim(specConfig.get_value(section, "python_install_sha256")));
    if (python_install_url.empty() != python_install_sha256.empty() ||
        (!python_install_sha256.empty() && !std::regex_match(python_install_sha256, std::regex("[0-9a-f]{64}")))) {
        throw std::runtime_error("Configure python_install_url and a valid python_install_sha256 together.");
    }
    if (!fs::is_directory(state_.appDir)) {
        throw std::runtime_error("Configured python_app_dir does not exist: " + AppPaths::toUtf8(state_.appDir));
    }
    entry_ = PythonEntry::read(specConfig, section);
    exec_app_path = AppPaths::resolve(entry_.path, state_.appDir);
    if (!exec_app_path.empty() && !fs::is_regular_file(exec_app_path) && !fs::is_directory(exec_app_path)) {
        throw std::runtime_error("Application entry point does not exist: " + AppPaths::toUtf8(exec_app_path));
    }
    requirements_file = AppPaths::resolve(specConfig.get_value(section, "requirements_file"), state_.appDir);
    if (!requirements_file.empty() && !fs::is_regular_file(requirements_file)) {
        throw std::runtime_error("Dependency file not found: " + AppPaths::toUtf8(requirements_file));
    }
    entryName_ = entry_.entryPoint;
    const bool namedScript = !entryName_.empty() && entryName_.find(':') == std::string::npos;
    const bool installFromProject = requirements_file.filename() == "pyproject.toml";
    if (installFromProject || namedScript) {
        // A project can use requirements.txt alongside its published scripts.
        const auto manifest = installFromProject ? requirements_file : state_.appDir / "pyproject.toml";
        auto metadata = PythonProject::load(manifest);
        if (!metadata.hasMetadata) {
            throw std::runtime_error("pyproject.toml needs [project], [build-system] or [tool.poetry] metadata.");
        }
        if (!metadata.requiresPython.empty()) {
            pythonVersion_.intersect(PythonVersionConstraint::parse(metadata.requiresPython));
        }
        if (namedScript) {
            const auto found = metadata.scripts.find(entryName_);
            if (found == metadata.scripts.end()) {
                throw std::runtime_error("Unknown pyproject.toml entry point: " + entryName_);
            }
            entry_.entryPoint = found->second;
        }
        if (installFromProject) {
            if (!metadata.installPackage && metadata.dependencies.empty()) {
                // A source-only project needs neither pip nor a dependency cache.
                requirements_file.clear();
            } else {
                project_ = std::move(metadata);
            }
        }
    }
    exec_app_args = Utils::parseArguments(specConfig.get_value(section, "exec_app_args"));
    exec_app_env = parseEnvironmentAssignments(specConfig.get_value(section, "exec_env"));
    parseRequirementsSection(getOSPrefix() + ":requirements");
}

void AppBootstrapper::parseRequirementsSection(const std::string& section)
{
    std::set<std::size_t> indices;
    const std::regex keyPattern(R"(^requirement_([1-9][0-9]*)(?:_.*)?$)");
    for (const auto& key : specConfig.keys(section)) {
        std::smatch match;
        if (std::regex_match(key, match, keyPattern) && !specConfig.get_value(section, key).empty()) {
            indices.insert(std::stoull(match.str(1)));
        }
    }
    std::size_t expected = 1;
    for (auto index : indices) {
        if (index != expected++) {
            throw std::runtime_error("External requirement numbering must be contiguous in [" + section + "].");
        }
        const std::string key = "requirement_" + std::to_string(index);
        auto value = [&](const std::string& suffix) { return specConfig.get_value(section, key + suffix); };
        Requirement req;
        req.name = specConfig.get_value(section, key, true);
        req.url = value("_url");
        req.file_name = value("_file_name");
        req.sha256 = lowercase(value("_sha256"));
        req.cmd_params = value("_cmd_params");
        req.version_check_command = AppPaths::expandEnvironmentVariables(value("_version_check_command"));
        req.version_regex = value("_version_regex");
        req.min_version = value("_min_version");
        req.launch_file = value("_launch_file");
        req.capture_stderr = parseBool(value("_capture_stderr"), false);
        req.append_to_path = parseBool(value("_append_to_path"), false);
        req.standalone = parseBool(value("_standalone"), false);
        req.install_dir = value("_install_dir");
        req.install_command = value("_install_command");
        if ((!req.sha256.empty() && !std::regex_match(req.sha256, std::regex("[0-9a-f]{64}"))) ||
            (!req.file_name.empty() && !AppPaths::safeFilename(req.file_name)) ||
            (!req.min_version.empty() && (!Utils::isVersionAtLeast(req.min_version, req.min_version) ||
                                          req.version_check_command.empty()))) {
            throw std::runtime_error("Invalid configuration for requirement " + req.name);
        }
        if (!req.version_regex.empty()) {
            std::regex check(req.version_regex);
        }
        if (req.url.empty() && req.install_command.empty() && req.version_check_command.empty() &&
            req.launch_file.empty()) {
            throw std::runtime_error("Requirement " + req.name + " has no detection or installation method.");
        }
        requirements.push_back(std::move(req));
    }
}

bool AppBootstrapper::venvMeetsVersion() const
{
    if (!AppPaths::hasVenvMarker(state_)) {
        return false;
    }
    const std::string owner = AppPaths::directoryOwner(state_.venv);
    if (!owner.empty() && owner != state_.appId) {
        throw std::runtime_error("Virtual environment belongs to another application.");
    }
    try {
        const auto executable = AppPaths::venvPython(state_);
        const auto prefix = trim(Utils::runAndCaptureOutput(executable,
            {"-I", "-c", "import sys; print(sys.prefix)"}));
        if (prefix.empty() || AppPaths::normalize(AppPaths::fromUtf8(prefix)) != AppPaths::normalize(state_.venv) ||
            !pythonVersion_.matches(PythonManager::probeVersion(executable))) {
            return false;
        }
        if (!requestedPython_.empty()) {
            if (!pythonVersion_.matches(PythonManager::probeVersion(requestedPython_))) {
                return false;
            }
            const auto selected = PythonManager::baseExecutable(requestedPython_);
            const auto existing = PythonManager::baseExecutable(executable);
            return AppPaths::contains(selected, existing) && AppPaths::contains(existing, selected);
        }
        if (pythonMode_ == PythonInstallMode::Managed) {
            const auto root = AppPaths::managedPythonDirectory(state_);
            return AppPaths::ownsDirectory(root, state_.appId) &&
                   AppPaths::contains(root, PythonManager::baseExecutable(executable));
        }
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool AppBootstrapper::venvHasPip() const
{
    try {
        Utils::runAndCaptureOutput(AppPaths::venvPython(state_), {"-I", "-m", "pip", "--version"});
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

PythonSetupStatus AppBootstrapper::checkPythonSetup()
{
    if ((!repairEnvironment_ && venvMeetsVersion()) || python.select(pythonVersion_)) {
        return {PythonSetupStatus::Status::SUCCESS, {}};
    }
    const std::string installed = python.getPythonVersion();
    if (installed.empty()) {
        return {PythonSetupStatus::Status::NOT_FOUND, "No working Python interpreter found."};
    }
    if (pythonVersion_.matches(installed)) {
        return {PythonSetupStatus::Status::NOT_FOUND,
                "Python " + installed + " cannot create a virtual environment with pip."};
    }
    return {PythonSetupStatus::Status::UPDATE_REQUIRED,
            "Python " + installed + " does not satisfy " + pythonVersion_.description() + "."};
}

PythonSetupStatus::Status AppBootstrapper::getPythonSetupStatus()
{
    auto status = checkPythonSetup();
    if (!status.message.empty()) {
        spdlog::warn("{}", status.message);
    }
    return status.status;
}

bool AppBootstrapper::ensurePythonReady()
{
    if (requestedPython_.empty()) {
        // Another launch may have finished provisioning while this process
        // was waiting for the application state lock.
        python.setCandidates(ManagedPython::candidates(state_), pythonMode_ == PythonInstallMode::Managed);
    }
    if (getPythonSetupStatus() == PythonSetupStatus::Status::SUCCESS) {
        return true;
    }
    if (!requestedPython_.empty()) {
        spdlog::error("The selected interpreter {} cannot provide Python matching {}.",
                      AppPaths::toUtf8(requestedPython_), pythonVersion_.description());
    } else if (autoInstallPython_) {
        if (pythonMode_ != PythonInstallMode::Managed && python_install_url.empty() &&
            tryInstallPythonFromCommonPackageManagers()) {
            python.invalidate();
            if (getPythonSetupStatus() == PythonSetupStatus::Status::SUCCESS) {
                return true;
            }
        }
        try {
            const auto executable = ManagedPython::install(state_, pythonVersion_, python_install_url, python_install_sha256);
            python.setCandidates({executable}, true);
            if (getPythonSetupStatus() == PythonSetupStatus::Status::SUCCESS) {
                return true;
            }
        } catch (const std::exception& error) {
            spdlog::error("Managed Python installation failed: {}", error.what());
        }
    } else {
        spdlog::info("Automatic Python installation is disabled for this run.");
    }
    spdlog::error("A working Python interpreter matching {} is required.", pythonVersion_.description());
    spdlog::info("Python download: {}", python_download_url);
    spdlog::info("Choose another interpreter with --python <path>, or retry after installing Python.");
    return false;
}

bool AppBootstrapper::tryInstallPythonFromCommonPackageManagers()
{
#ifdef __linux__
    struct Manager {
        std::string installer;
        std::string query;
        std::vector<std::string> queryArgs;
        std::string regex;
        std::vector<std::string> installArgs;
    };
    const std::vector<Manager> managers{
        {"apt-get", "apt-cache", {"policy", "python3"}, R"(Candidate:\s*([0-9.]+))",
         {"install", "-y", "python3", "python3-venv"}},
        {"dnf", "dnf", {"list", "--available", "python3"}, R"(python3(?:\.[^\s]+)?\s+([0-9.]+))",
         {"install", "-y", "python3"}},
        {"pacman", "pacman", {"-Si", "python"}, R"(Version\s*:\s*([0-9.]+))",
         {"-S", "--noconfirm", "python"}}
    };
    for (const auto& manager : managers) {
        const auto installer = Utils::findExecutable(manager.installer);
        const auto query = Utils::findExecutable(manager.query);
        if (installer.empty() || query.empty()) {
            continue;
        }
        try {
            const auto output = Utils::runAndCaptureOutput(query, manager.queryArgs, true);
            const std::string offered = Utils::extractVersion(output, manager.regex);
            if (!pythonVersion_.matches(offered)) {
                spdlog::warn("{} offers Python '{}', which does not satisfy {}.",
                             manager.installer, offered, pythonVersion_.description());
                continue;
            }
        } catch (const std::exception& error) {
            spdlog::warn("Unable to query {}: {}", manager.installer, error.what());
            continue;
        }

        fs::path command = installer;
        std::vector<std::string> prefix;
        if (geteuid() != 0) {
            command = Utils::findExecutable("sudo");
            if (command.empty()) {
                spdlog::error("Python installation requires sudo or administrator privileges.");
                return false;
            }
            prefix.push_back(AppPaths::toUtf8(installer));
        }
        auto install = [&](const std::vector<std::string>& args) {
            auto all = prefix;
            all.insert(all.end(), args.begin(), args.end());
            return Utils::runProcess(command, all, state_.appDir, "install Python", {}, captureOutput_) == 0;
        };
        if (manager.installer == "apt-get" && !install({"update"})) {
            return false;
        }
        return install(manager.installArgs);
    }
#endif
    return false;
}

bool AppBootstrapper::setupVirtualEnv()
{
    const fs::path& venv = state_.venv;
    if (!AppPaths::safeManagedDirectory(state_, venv)) {
        throw std::runtime_error("Unsafe virtual environment path: " + AppPaths::toUtf8(venv));
    }
    if (!repairEnvironment_ && venvMeetsVersion()) {
        if (requirements_file.empty() || venvHasPip()) {
            spdlog::info("Virtual environment already available at {}", AppPaths::toUtf8(venv));
            return true;
        }
        if (Utils::runProcess(AppPaths::venvPython(state_), {"-I", "-m", "ensurepip"},
                              state_.appDir, "repair pip") == 0 && venvHasPip()) {
            return true;
        }
    }
    if (!python.select(pythonVersion_)) {
        spdlog::error("A compatible Python is needed to create or repair the virtual environment.");
        return false;
    }
    fs::path basePython = python.executable();
    const auto candidate = PythonManager::baseExecutable(basePython);
    if (candidate != basePython && pythonVersion_.matches(PythonManager::probeVersion(candidate))) {
        basePython = candidate;
    }

    fs::path backup;
    bool removeBackup = false;
    if (fs::exists(venv)) {
        if (!fs::is_directory(venv)) {
            throw std::runtime_error("Virtual environment location is not a directory.");
        }
        const std::string owner = AppPaths::directoryOwner(venv);
        if (repairEnvironment_ && owner != state_.appId && !fs::is_empty(venv)) {
            throw std::runtime_error("Repair requires a virtual environment managed by this app: " +
                                     AppPaths::toUtf8(venv));
        }
        if ((!owner.empty() && owner != state_.appId) ||
            (owner.empty() && !AppPaths::hasVenvMarker(state_) && !fs::is_empty(venv))) {
            throw std::runtime_error("Cannot replace an unrelated directory: " + AppPaths::toUtf8(venv));
        }
        removeBackup = owner == state_.appId || fs::is_empty(venv);
        backup = Utils::uniqueSibling(venv);
        fs::rename(venv, backup);
    }

    try {
        AppPaths::markDirectory(venv, state_.appId);
        spdlog::info("Creating virtual environment at {}", AppPaths::toUtf8(venv));
        if (Utils::runProcess(basePython, {"-I", "-m", "venv", AppPaths::toUtf8(venv)},
                              state_.appDir, "create virtual environment") != 0 ||
            !venvMeetsVersion() || (!requirements_file.empty() && !venvHasPip())) {
            throw std::runtime_error("Virtual environment creation or validation failed.");
        }
        // Keep the previous environment until the replacement also has its dependencies.
        if (repairEnvironment_ && !installPythonDependencies()) {
            throw std::runtime_error("Could not install dependencies in the repaired environment.");
        }
    } catch (...) {
        if (AppPaths::ownsDirectory(venv, state_.appId)) {
            AppPaths::removeTree(venv);
        }
        if (!backup.empty() && !fs::exists(venv)) {
            fs::rename(backup, venv);
        }
        throw;
    }

    if (!backup.empty()) {
        if (removeBackup) {
            try {
                AppPaths::removeTree(backup);
            } catch (const std::exception& error) {
                spdlog::warn("Old virtual environment retained at {}: {}", AppPaths::toUtf8(backup), error.what());
            }
        } else {
            spdlog::info("Previous virtual environment retained at {}", AppPaths::toUtf8(backup));
        }
    }
    return true;
}

fs::path AppBootstrapper::getRequirementsStateFile() const
{
    return state_.venv / ".pyappexec_requirements_state";
}

std::string AppBootstrapper::computeRequirementsSignature() const
{
    if (requirements_file.empty()) {
        return {};
    }
    try {
        std::string material = requirementInputs(requirements_file);
        if (material.empty()) {
            return {};
        }
        material += PythonManager::probeVersion(AppPaths::venvPython(state_));
        material += '\n';
        material += Utils::runAndCaptureOutput(AppPaths::venvPython(state_),
                                               {"-I", "-m", "pip", "list", "--format=freeze",
                                                "--disable-pip-version-check"});
        return Utils::sha256Text(material);
    } catch (const std::exception& error) {
        spdlog::debug("Cannot calculate dependency signature: {}", error.what());
        return {};
    }
}

bool AppBootstrapper::isRequirementsStateCurrent(const std::string& signature) const
{
    return !signature.empty() && readFile(getRequirementsStateFile()) == signature;
}

bool AppBootstrapper::installPythonDependencies()
{
    if (requirements_file.empty()) {
        return true;
    }
    if (isRequirementsStateCurrent(computeRequirementsSignature())) {
        spdlog::info("Python dependencies already installed; dependency inputs unchanged.");
        return true;
    }
    fs::remove(getRequirementsStateFile());
    std::string inputs;
    try {
        inputs = requirementInputs(requirements_file);
    } catch (const std::exception&) {
        // Pip will report invalid input during installation.
    }
    std::vector<std::string> args{"-I", "-m", "pip", "install", "--disable-pip-version-check"};
    auto directory = state_.appDir;
    if (!project_) {
        args.insert(args.end(), {"-r", AppPaths::toUtf8(requirements_file)});
    } else if (project_->installPackage) {
        // Let the declared backend supply package metadata and dynamic dependencies.
        directory = requirements_file.parent_path();
        args.insert(args.end(), {"--editable", AppPaths::toUtf8(directory)});
    } else {
        directory = requirements_file.parent_path();
        args.push_back("--");
        args.insert(args.end(), project_->dependencies.begin(), project_->dependencies.end());
    }
    if (Utils::runProcess(AppPaths::venvPython(state_), args, directory,
                          "install Python dependencies", processEnvironment()) != 0) {
        return false;
    }
    if (!inputs.empty()) {
        try {
            if (inputs == requirementInputs(requirements_file)) {
                const auto signature = computeRequirementsSignature();
                if (!signature.empty()) {
                    Utils::atomicWrite(getRequirementsStateFile(), signature);
                }
            }
        } catch (const std::exception& error) {
            spdlog::warn("Unable to save dependency state: {}", error.what());
        }
    }
    return true;
}

fs::path AppBootstrapper::artifactPath(const Requirement& req) const
{
    const std::string name = req.file_name.empty() ? Utils::getFileNameFromUrl(req.url) : req.file_name;
    if (!AppPaths::safeFilename(name) || name.starts_with(".pyappexec")) {
        throw std::runtime_error("Unsafe or missing download filename for " + req.name);
    }
    return getDistribDir() / AppPaths::fromUtf8(name);
}

fs::path AppBootstrapper::installDirectory(const Requirement& req) const
{
    if (req.standalone && !req.install_dir.empty()) {
        return AppPaths::resolve(req.install_dir, state_.configDir);
    }
    if (req.standalone) {
        if (!AppPaths::safeFilename(req.name)) {
            throw std::runtime_error("An explicit install_dir is required for " + req.name);
        }
#ifdef _WIN32
        const wchar_t* base = _wgetenv(L"ProgramFiles");
        return (base && *base ? fs::path(base) : fs::path(L"C:/Program Files")) / AppPaths::fromUtf8(req.name);
#else
        return fs::path("/usr/local") / AppPaths::fromUtf8(req.name);
#endif
    }
    return req.url.empty() ? fs::path{} : getDistribDir() / artifactPath(req).stem();
}

bool AppBootstrapper::cacheArtifact(const Requirement& req)
{
    const fs::path path = artifactPath(req);
    fs::path metadata = path;
    metadata += ".pyappexec-sha256";
    const auto cacheMatches = [&] {
        if (!fs::is_regular_file(path) || AppPaths::isLink(path) || fs::file_size(path) == 0) {
            return false;
        }
        const std::string digest = Utils::sha256(path);
        if (!req.sha256.empty()) {
            return digest == req.sha256;
        }
        const std::string existing = readFile(metadata);
        if (!existing.empty()) {
            return existing == req.url + "\n" + digest + "\n";
        }
        // Accept existing prebundled/legacy archives while offline. If a server
        // supplies a length, detect incomplete legacy downloads before use.
        const auto length = Utils::getRemoteFileSize(req.url);
        return length == 0 || fs::file_size(path) == length;
    };
    if (!cacheMatches()) {
        const fs::path bundled = state_.configDir / "distrib" / path.filename();
        if (AppPaths::normalize(bundled) != AppPaths::normalize(path) &&
            fs::is_regular_file(bundled) && !AppPaths::isLink(bundled) && fs::file_size(bundled) > 0 &&
            readFile(metadata) != "invalid\n" + Utils::sha256(bundled) &&
            (req.sha256.empty() || Utils::sha256(bundled) == req.sha256)) {
            const fs::path temporary = Utils::uniqueSibling(path);
            try {
                fs::copy_file(bundled, temporary);
                Utils::replaceFile(temporary, path);
            } catch (...) {
                std::error_code error;
                fs::remove(temporary, error);
                throw;
            }
        } else if (!Utils::downloadFile(req.url, path, req.sha256)) {
            return false;
        }
    }
    if (req.sha256.empty()) {
        spdlog::debug("No expected SHA-256 configured for {}; using cached content checksum.", req.name);
    }
    Utils::atomicWrite(metadata, req.url + "\n" + Utils::sha256(path) + "\n");
    return true;
}

Utils::Environment AppBootstrapper::processEnvironment(bool application) const
{
    Utils::Environment environment;
    if (application) {
        environment = exec_app_env;
    }
    const auto path = takeSearchPath(environment, "PATH");
    std::string prefixed;
    for (const auto& directory : requirement_bin_paths_) {
        prefixed += AppPaths::toUtf8(directory) + pathSeparator;
    }
    if (application) {
        prefixed += AppPaths::toUtf8(AppPaths::venvPython(state_).parent_path()) + pathSeparator;
        environment.emplace_back("VIRTUAL_ENV", AppPaths::toUtf8(state_.venv));
    }
    environment.emplace_back("PATH", prefixed + path);
    return environment;
}

void AppBootstrapper::addRequirementPath(const Requirement& req)
{
    if (!req.append_to_path || req.resolvedExecutable.empty()) {
        return;
    }
    const auto directory = req.resolvedExecutable.parent_path();
    if (std::find(requirement_bin_paths_.begin(), requirement_bin_paths_.end(), directory) ==
        requirement_bin_paths_.end()) {
        requirement_bin_paths_.push_back(directory);
    }
}

bool AppBootstrapper::checkRequirement(Requirement& req, const fs::path& directory, bool onlyDirectory)
{
    req.resolvedExecutable.clear();
    const std::string filename = requirementBinaryName(req);
    if (filename.empty()) {
        const auto installed = directory / ".pyappexec-install-state";
        return onlyDirectory || (!directory.empty() && AppPaths::ownsDirectory(directory, state_.appId) &&
            readFile(installed) == req.url + "\n" + req.sha256);
    }
    std::vector<std::string> args;
    std::string program = req.launch_file;
    if (!req.version_check_command.empty()) {
        args = Utils::parseArguments(req.version_check_command);
        program = args.front();
        args.erase(args.begin());
    }
    auto candidates = binariesIn(directory, filename);
    if (!onlyDirectory) {
        auto system = Utils::findExecutable(program, requirement_bin_paths_, state_.appDir);
        if (!system.empty() && std::find(candidates.begin(), candidates.end(), system) == candidates.end()) {
            candidates.push_back(std::move(system));
        }
    }
    for (const auto& candidate : candidates) {
        try {
            std::string version;
            if (!req.version_check_command.empty()) {
                const auto output = Utils::runAndCaptureOutput(candidate, args, req.capture_stderr,
                                                               state_.appDir, processEnvironment());
                version = req.version_regex.empty() ? trim(output) : Utils::extractVersion(output, req.version_regex);
                if ((!req.version_regex.empty() && version.empty()) ||
                    (!req.min_version.empty() && !Utils::isVersionAtLeast(version, req.min_version))) {
                    continue;
                }
            }
            req.resolvedExecutable = candidate;
            spdlog::info("Requirement {} available at {}{}", req.name, AppPaths::toUtf8(candidate),
                         version.empty() ? "" : " (" + version + ")");
            return true;
        } catch (const std::exception& error) {
            spdlog::debug("Requirement {} check failed: {}", req.name, error.what());
        }
    }
    return false;
}

bool AppBootstrapper::isRequirementAlreadyInstalled(Requirement& req)
{
    if (!checkRequirement(req, installDirectory(req))) {
        return false;
    }
    addRequirementPath(req);
    return true;
}

bool AppBootstrapper::verifyRequirementInstalled(Requirement& req)
{
    if (req.version_check_command.empty() && req.launch_file.empty()) {
        return true;
    }
    if (!isRequirementAlreadyInstalled(req)) {
        spdlog::error("Requirement {} is missing or below its minimum version after installation.", req.name);
        return false;
    }
    return true;
}

bool AppBootstrapper::downloadRequirements()
{
    for (auto& req : requirements) {
        if (isRequirementAlreadyInstalled(req) || !req.install_command.empty()) {
            continue;
        }
        if (req.url.empty()) {
            spdlog::error("Requirement {} is unavailable and has no installation command or URL.", req.name);
            return false;
        }
        const fs::path distrib = getDistribDir();
        if (!fs::exists(distrib)) {
            AppPaths::markDirectory(distrib, state_.appId);
        }
        if (AppPaths::isLink(distrib) || !fs::is_directory(distrib)) {
            throw std::runtime_error("Unsafe download cache: " + AppPaths::toUtf8(distrib));
        }
        const auto owner = AppPaths::directoryOwner(distrib);
        if (!owner.empty() && owner != state_.appId) {
            throw std::runtime_error("Download cache belongs to another application.");
        }
        if (!cacheArtifact(req)) {
            return false;
        }
    }
    return true;
}

bool AppBootstrapper::installArchive(Requirement& req, const fs::path& file)
{
    const fs::path destination = installDirectory(req);
    if (!AppPaths::safeManagedDirectory(state_, destination) || AppPaths::contains(destination, state_.venv)) {
        throw std::runtime_error("Unsafe archive installation directory: " + AppPaths::toUtf8(destination));
    }
    fs::create_directories(destination.parent_path());
    fs::path lockFile = AppPaths::normalize(destination);
    lockFile += ".pyappexec.lock";
    AppPaths::Lock lock(lockFile);
    if (isRequirementAlreadyInstalled(req)) {
        return true;
    }

    const fs::path stage = Utils::uniqueSibling(destination);
    fs::path backup;
    bool removeBackup = false;
    bool stageCreated = false;
    bool archiveValidated = false;
    try {
        stageCreated = fs::create_directory(stage);
        if (!stageCreated) {
            throw std::runtime_error("Unable to create an exclusive archive staging directory.");
        }
        Archive::extract(file, stage);
        if (!checkRequirement(req, stage, true)) {
            throw std::runtime_error("Extracted archive does not contain a compatible " + req.name + ".");
        }
        archiveValidated = true;
        AppPaths::markDirectory(stage, state_.appId);
        Utils::atomicWrite(stage / ".pyappexec-install-state", req.url + "\n" + req.sha256);

        if (fs::exists(destination)) {
            if (!fs::is_directory(destination)) {
                throw std::runtime_error("Archive destination is not a directory.");
            }
            const std::string owner = AppPaths::directoryOwner(destination);
            const bool empty = fs::is_empty(destination);
            if ((!owner.empty() && owner != state_.appId) ||
                (owner.empty() && !empty && binariesIn(destination, requirementBinaryName(req)).empty())) {
                throw std::runtime_error("Refusing to replace an unrelated directory: " + AppPaths::toUtf8(destination));
            }
            removeBackup = empty;
            backup = Utils::uniqueSibling(destination);
            fs::rename(destination, backup);
        }
        bool destinationInstalled = false;
        try {
            fs::rename(stage, destination);
            destinationInstalled = true;
            if (!checkRequirement(req, destination, true)) {
                throw std::runtime_error("Installed tool failed verification.");
            }
        } catch (...) {
            if (destinationInstalled) {
                AppPaths::removeTree(destination);
            }
            if (!backup.empty()) {
                fs::rename(backup, destination);
            }
            throw;
        }
        addRequirementPath(req);
    } catch (const std::exception& error) {
        if (stageCreated && fs::exists(stage)) {
            AppPaths::removeTree(stage);
        }
        fs::path metadata = file;
        metadata += ".pyappexec-sha256";
        if (req.sha256.empty() && !archiveValidated) {
            // A failed legacy/cached archive must be eligible for download on retry.
            Utils::atomicWrite(metadata, "invalid\n" + Utils::sha256(file));
        }
        spdlog::error("Unable to install {}: {}", req.name, error.what());
        return false;
    }
    if (!backup.empty()) {
        if (removeBackup) {
            try {
                AppPaths::removeTree(backup);
            } catch (const std::exception& error) {
                spdlog::warn("Previous installation retained at {}: {}", AppPaths::toUtf8(backup), error.what());
            }
        } else {
            spdlog::info("Previous installation preserved at {}", AppPaths::toUtf8(backup));
        }
    }
    return true;
}

bool AppBootstrapper::installRequirements()
{
    for (auto& req : requirements) {
        if (isRequirementAlreadyInstalled(req)) {
            continue;
        }
        if (!req.install_command.empty()) {
            spdlog::info("Installing {} using configured command.", req.name);
            if (Utils::runShellCommand(req.install_command, state_.appDir, processEnvironment(), captureOutput_) != 0 ||
                !verifyRequirementInstalled(req)) {
                return false;
            }
            continue;
        }
        if (req.url.empty()) {
            spdlog::error("No installation method for {}", req.name);
            return false;
        }
        const auto file = artifactPath(req);
        if (!fs::is_regular_file(file) || AppPaths::isLink(file) ||
            (!req.sha256.empty() && Utils::sha256(file) != req.sha256)) {
            spdlog::error("Installer missing or invalid for {}", req.name);
            return false;
        }
        if (req.cmd_params.empty() && Archive::supported(file)) {
            if (!installArchive(req, file)) {
                return false;
            }
            continue;
        }
#ifdef _WIN32
        if (lowercase(AppPaths::toUtf8(file.extension())) == ".exe") {
            if (Utils::runProcess(file, Utils::parseArguments(req.cmd_params), state_.appDir,
                                  "install " + req.name, processEnvironment(), captureOutput_) != 0 ||
                !verifyRequirementInstalled(req)) {
                return false;
            }
            continue;
        }
#endif
        spdlog::error("Unsupported installer for {}. Provide an explicit install_command.", req.name);
        return false;
    }
    return true;
}

bool AppBootstrapper::requiresProvisioning()
{
    if (!venvMeetsVersion() || (!requirements_file.empty() &&
        !isRequirementsStateCurrent(computeRequirementsSignature()))) {
        return true;
    }
    for (auto& req : requirements) {
        if (!isRequirementAlreadyInstalled(req)) {
            return true;
        }
    }
    return false;
}

int AppBootstrapper::launchPythonApp(const std::vector<std::string>& forwardedArgs,
                                     bool captureOutput, bool detachAfterLaunch)
{
    fs::path executable = AppPaths::venvPython(state_);
    if (!fs::is_regular_file(executable)) {
        spdlog::error("Virtual environment Python is missing: {}", AppPaths::toUtf8(executable));
        return 1;
    }
#ifdef _WIN32
    if (detachAfterLaunch) {
        const fs::path pythonw = executable.parent_path() / "pythonw.exe";
        if (fs::is_regular_file(pythonw)) {
            executable = pythonw;
        }
    }
#endif
    auto environment = processEnvironment(true);
    std::vector<std::string> args;
    if (!entry_.module.empty() || !entry_.entryPoint.empty()) {
        addSourceRoot(state_.appDir, environment);
        if (!entry_.module.empty()) {
            args = {"-m", entry_.module};
        } else {
            // Keep project data in argv. EntryPoint.load resolves dotted attributes.
            static constexpr auto invoke =
                "import sys; from importlib.metadata import EntryPoint; "
                "target = sys.argv.pop(1); sys.argv.pop(0); "
                "sys.exit(EntryPoint(sys.argv[0], target, 'console_scripts').load()())";
            args = {"-c", invoke, entry_.entryPoint, entryName_};
        }
    } else {
        std::error_code ec;
        const auto relative = fs::relative(exec_app_path, state_.appDir, ec);
        if (auto module = ec ? std::string{} : packageModule(relative, state_.appDir, environment); !module.empty()) {
            args = {"-m", module};
        } else {
            args = {"--", AppPaths::toUtf8(ec ? exec_app_path : relative)};
        }
    }
    args.insert(args.end(), exec_app_args.begin(), exec_app_args.end());
    args.insert(args.end(), forwardedArgs.begin(), forwardedArgs.end());
    if (captureOutput && std::none_of(environment.begin(), environment.end(),
        [](const auto& entry) { return entry.first == "PYTHONUNBUFFERED"; })) {
        environment.emplace_back("PYTHONUNBUFFERED", "1");
    }
    spdlog::info("Launching Python application ({})...", entryName_.empty() ? args[1] : entryName_);
    // A handed-off application cannot retain the GUI worker's output pipes.
    const auto appLog = captureOutput && detachAfterLaunch
        ? state_.configRoot / ".pyappexec_app.log" : fs::path{};
    return Utils::runProcess(executable, args, state_.appDir, "run Python application",
                             environment, captureOutput, detachAfterLaunch, appLog);
}

int AppBootstrapper::run(const std::vector<std::string>& forwardedArgs, bool captureOutput,
                         bool detachAfterLaunch, bool repairEnvironment)
{
    repairEnvironment_ = repairEnvironment;
    captureOutput_ = captureOutput;
    {
        AppPaths::StateLocks locks(state_);
        if (!ensurePythonReady() || !downloadRequirements() || !installRequirements() ||
            !setupVirtualEnv() || (!repairEnvironment_ && !installPythonDependencies())) {
            return 1;
        }
    }
    return launchPythonApp(forwardedArgs, captureOutput, detachAfterLaunch);
}
