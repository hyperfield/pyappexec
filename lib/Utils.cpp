#include "Utils.hpp"
#include "AppPaths.hpp"

#if __has_include(<boost/process/v1.hpp>)
#include <boost/process/v1.hpp>
namespace bp = boost::process::v1;
#else
#include <boost/process.hpp>
namespace bp = boost::process;
#endif

#include <curl/curl.h>
#ifndef _WIN32
#include <gio/gio.h>
#include "resources.h"
#endif
#include <spdlog/spdlog.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#include <share.h>
#include "WindowsCommandLine.hpp"
#include "WindowsProcess.hpp"
#include "WindowsResources.h"
#include <array>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {

#ifdef _WIN32
using ProcessString = std::wstring;
using ProcessEnvironment = bp::wenvironment;

ProcessString processString(const std::string& value)
{
    return AppPaths::fromUtf8(value).wstring();
}

ProcessEnvironment inheritedEnvironment()
{
    return boost::this_process::wenvironment();
}

bool validStream(HANDLE handle)
{
    return handle && handle != INVALID_HANDLE_VALUE && GetFileType(handle) != FILE_TYPE_UNKNOWN;
}

struct StandardStreams {
    std::array<win32process::Handle, 3> owned;
    std::array<HANDLE, 3> handles{};
    win32process::ProcessAttributes attributes;

    explicit StandardStreams(const std::array<HANDLE, 3>& original)
    {
        SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
        const HANDLE process = GetCurrentProcess();
        for (std::size_t i = 0; i < original.size(); ++i) {
            if (validStream(original[i])) {
                HANDLE duplicate = nullptr;
                if (!DuplicateHandle(process, original[i], process, &duplicate, 0, TRUE, DUPLICATE_SAME_ACCESS)) {
                    win32process::processError("Duplicating a launcher standard stream");
                }
                owned[i].reset(duplicate);
            } else {
                owned[i].reset(CreateFileW(L"NUL", i == 0 ? GENERIC_READ : GENERIC_WRITE,
                                           FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
                if (!owned[i]) {
                    win32process::processError("Opening an unused launcher standard stream");
                }
            }
            handles[i] = owned[i].get();
        }
        attributes.inheritHandles(handles.data(), handles.size());
    }
};

// Boost.Process v1's Windows argument builder does not preserve empty
// arguments or all backslash/quote combinations. Supply the CRT-compatible
// command line while retaining Boost's process and pipe management.
struct ProcessOptions : bp::detail::handler_base {
    std::wstring commandLine;
    bool hide;
    bool detached;
    std::shared_ptr<StandardStreams> streams;
    ProcessOptions(const ProcessString& program, const std::vector<ProcessString>& args,
                   bool hideConsole = true, bool detach = false)
        : commandLine(WindowsCommandLine::quoteWindowsArgument(program)), hide(hideConsole), detached(detach)
    {
        if (_wcsicmp(fs::path(program).filename().c_str(), L"cmd.exe") == 0 &&
            args.size() == 4 && args[0] == L"/d" && args[1] == L"/s" && args[2] == L"/c") {
            commandLine += L" /d /s /c \"" + args[3] + L"\"";
        } else {
            for (const auto& arg : args) {
                commandLine += L" " + WindowsCommandLine::quoteWindowsArgument(arg);
            }
        }

        // GUI-subsystem launchers can run in CLI mode with redirected streams.
        // Pass those explicitly to the child, including when there is no console.
        if (!hide && !detached) {
            const std::array<HANDLE, 3> original{GetStdHandle(STD_INPUT_HANDLE),
                                                GetStdHandle(STD_OUTPUT_HANDLE),
                                                GetStdHandle(STD_ERROR_HANDLE)};
            if (std::any_of(original.begin(), original.end(), validStream)) {
                streams = std::make_shared<StandardStreams>(original);
            }
        }
    }
    template <typename Executor>
    void on_setup(Executor& exec) const
    {
        exec.cmd_line = commandLine.c_str();
        if (hide) {
            exec.creation_flags |= CREATE_NO_WINDOW;
        }
        if (detached) {
            exec.creation_flags |= DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP;
        }
        if (streams) {
            exec.set_startup_info_ex();
            exec.startup_info.dwFlags |= STARTF_USESTDHANDLES;
            exec.startup_info.hStdInput = streams->handles[0];
            exec.startup_info.hStdOutput = streams->handles[1];
            exec.startup_info.hStdError = streams->handles[2];
            exec.startup_info_ex.lpAttributeList =
                reinterpret_cast<decltype(exec.startup_info_ex.lpAttributeList)>(streams->attributes.get());
            exec.inherit_handles = true;
        }
    }
};
#else
using ProcessString = std::string;
using ProcessEnvironment = bp::environment;

ProcessString processString(const std::string& value)
{
    return value;
}

ProcessEnvironment inheritedEnvironment()
{
    return boost::this_process::environment();
}

struct ProcessOptions : bp::detail::api::handler_base_ext {
    bool detached;
    ProcessOptions(const ProcessString&, const std::vector<ProcessString>&, bool = true, bool detach = false)
        : detached(detach) {}

    template <typename Executor>
    void on_exec_setup(Executor&) const
    {
        // Leave the Qt worker's cancellation group when handing off to the app.
        if (detached && ::setsid() < 0) {
            ::_exit(1);
        }
    }
};
#endif

std::vector<ProcessString> processArguments(const std::vector<std::string>& args)
{
    std::vector<ProcessString> result;
    result.reserve(args.size());
    for (const auto& arg : args) {
        result.push_back(processString(arg));
    }
    return result;
}

ProcessEnvironment processEnvironment(const Utils::Environment& overrides)
{
    auto environment = inheritedEnvironment();
    for (const auto& [key, value] : overrides) {
        environment[processString(key)] = processString(value);
    }
    return environment;
}

bool isExecutableFile(const fs::path& path)
{
    std::error_code ec;
    if (fs::is_regular_file(path, ec)) {
        return true;
    }
#ifdef _WIN32
    // Windows Store applications expose executable aliases as reparse points.
    // They can be launched directly even when filesystem::is_regular_file is false.
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        (attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != FILE_ATTRIBUTE_REPARSE_POINT) {
        return false;
    }
    WIN32_FIND_DATAW data{};
    const HANDLE search = FindFirstFileW(path.c_str(), &data);
    if (search == INVALID_HANDLE_VALUE) {
        return false;
    }
    FindClose(search);
    return data.dwReserved0 == IO_REPARSE_TAG_APPEXECLINK;
#else
    return false;
#endif
}

fs::path findFile(fs::path candidate)
{
#ifdef _WIN32
    if (!isExecutableFile(candidate) && !candidate.has_extension()) {
        candidate += ".exe";
    }
#endif
    if (!isExecutableFile(candidate)) {
        return {};
    }
#ifndef _WIN32
    if (::access(candidate.c_str(), X_OK) != 0) {
        return {};
    }
#endif
    return fs::absolute(candidate).lexically_normal();
}

std::string pathEnvironment()
{
#ifdef _WIN32
    const wchar_t* path = _wgetenv(L"PATH");
    return path ? AppPaths::toUtf8(fs::path(path)) : std::string{};
#else
    const char* path = std::getenv("PATH");
    return path ? path : "";
#endif
}

fs::path workingDirectory(const fs::path& path)
{
    return path.empty() ? fs::current_path() : path;
}

int exitCode(const bp::child& process)
{
#ifndef _WIN32
    if (WIFSIGNALED(process.native_exit_code())) {
        return 128 + WTERMSIG(process.native_exit_code());
    }
#endif
    return process.exit_code();
}

std::vector<unsigned int> versionParts(const std::string& version)
{
    std::vector<unsigned int> parts;
    const char* pos = version.data();
    const char* end = pos + version.size();
    while (pos < end) {
        unsigned int value = 0;
        const auto result = std::from_chars(pos, end, value);
        if (result.ec != std::errc{}) {
            return {};
        }
        parts.push_back(value);
        pos = result.ptr;
        if (pos == end || *pos != '.') {
            break;
        }
        ++pos;
        if (pos == end) {
            return {};
        }
    }
    return parts;
}

using CurlHandle = std::unique_ptr<CURL, decltype(&curl_easy_cleanup)>;

CurlHandle openCurl(const std::string& url, bool httpsOnly = false)
{
    static const bool initialized = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
    CurlHandle curl(initialized ? curl_easy_init() : nullptr, curl_easy_cleanup);
    if (!curl) {
        throw std::runtime_error("Unable to initialize downloader.");
    }
    curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(curl.get(), CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl.get(), CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(curl.get(), CURLOPT_USERAGENT, "PyAppExec");
    curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, httpsOnly ? "https" : "http,https,file,ftp,ftps");
    curl_easy_setopt(curl.get(), CURLOPT_REDIR_PROTOCOLS_STR, httpsOnly ? "https" : "http,https,ftp,ftps");
#else
    curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS, httpsOnly ? CURLPROTO_HTTPS :
                     CURLPROTO_HTTP | CURLPROTO_HTTPS | CURLPROTO_FILE | CURLPROTO_FTP | CURLPROTO_FTPS);
    curl_easy_setopt(curl.get(), CURLOPT_REDIR_PROTOCOLS, httpsOnly ? CURLPROTO_HTTPS :
                     CURLPROTO_HTTP | CURLPROTO_HTTPS | CURLPROTO_FTP | CURLPROTO_FTPS);
#endif
    return curl;
}

size_t writeDownload(char* data, size_t size, size_t count, void* context)
{
    auto& output = *static_cast<std::ofstream*>(context);
    const size_t bytes = size * count;
    output.write(data, static_cast<std::streamsize>(bytes));
    return output ? bytes : 0;
}

int reportDownload(void* context, curl_off_t total, curl_off_t downloaded,
                   curl_off_t, curl_off_t)
{
    auto& last = *static_cast<curl_off_t*>(context);
    const curl_off_t step = total > 0 ? std::max<curl_off_t>(1024 * 1024, total / 10)
                                     : 5 * 1024 * 1024;
    if (downloaded >= last + step) {
        last = downloaded;
        spdlog::info("Downloaded {:.1f} MB", static_cast<double>(downloaded) / (1024 * 1024));
    }
    return 0;
}

} // namespace

fs::path Utils::findExecutable(const std::string& program,
                               const std::vector<fs::path>& preferredPaths,
                               const fs::path& workingDir)
{
    if (program.empty()) {
        return {};
    }
    fs::path name = AppPaths::fromUtf8(program);
    if (name.has_parent_path() || name.is_absolute()) {
        return findFile(name.is_absolute() ? name : workingDirectory(workingDir) / name);
    }
    for (const auto& directory : preferredPaths) {
        if (auto path = findFile(directory / name); !path.empty()) {
            return path;
        }
    }
    for (const auto& entry : executableSearchDirectories()) {
        if (auto path = findFile(entry / name); !path.empty()) {
            return path;
        }
    }
    return {};
}

std::vector<fs::path> Utils::executableSearchDirectories()
{
#ifdef _WIN32
    const char separator = ';';
#else
    const char separator = ':';
#endif
    std::vector<fs::path> result;
    std::istringstream paths(pathEnvironment());
    std::string entry;
    while (std::getline(paths, entry, separator)) {
        if (entry.empty()) {
            continue;
        }
        if (entry.size() >= 2 && entry.front() == '"' && entry.back() == '"') {
            entry = entry.substr(1, entry.size() - 2);
        }
        if (!entry.empty()) {
            result.push_back(fs::absolute(AppPaths::fromUtf8(entry)));
        }
    }
    return result;
}

std::vector<std::string> Utils::parseArguments(const std::string& command)
{
    std::vector<std::string> args;
    std::string current;
    char quote = '\0';
    bool started = false;
    for (std::size_t i = 0; i < command.size(); ++i) {
        const char ch = command[i];
        if (ch == '\\' && quote != '\'' && i + 1 < command.size()) {
            const char next = command[i + 1];
            const bool escapedQuote = next == '"' || (!quote && next == '\'');
            const bool escapedSpace = !quote && std::isspace(static_cast<unsigned char>(next));
            if (escapedQuote || escapedSpace) {
                current.push_back(next);
                ++i;
                started = true;
                continue;
            }
        }
        if (quote) {
            if (ch == quote) {
                quote = '\0';
            } else {
                current.push_back(ch);
            }
        } else if (ch == '"' || ch == '\'') {
            quote = ch;
            started = true;
        } else if (std::isspace(static_cast<unsigned char>(ch))) {
            if (started) {
                args.push_back(current);
                current.clear();
                started = false;
            }
        } else {
            current.push_back(ch);
            started = true;
        }
    }
    if (quote) {
        throw std::runtime_error("Unterminated quoted command argument.");
    }
    if (started) {
        args.push_back(current);
    }
    return args;
}

std::string Utils::runAndCaptureOutput(const fs::path& executable,
                                       const std::vector<std::string>& args,
                                       bool captureStderr,
                                       const fs::path& workingDir,
                                       const Environment& environment)
{
    if (executable.empty()) {
        throw std::runtime_error("Executable not found.");
    }
    bp::ipstream stream;
    const auto program = executable.native();
    const auto nativeArgs = processArguments(args);
    const auto directory = workingDirectory(workingDir).native();
    auto env = processEnvironment(environment);
    bp::group group;
    bp::child process = captureStderr
        ? bp::child(bp::exe = program, bp::args = nativeArgs, bp::start_dir = directory,
                    bp::env = env, (bp::std_out & bp::std_err) > stream,
                    bp::std_in < bp::null, ProcessOptions(program, nativeArgs), group)
        : bp::child(bp::exe = program, bp::args = nativeArgs, bp::start_dir = directory,
                    bp::env = env, bp::std_out > stream, bp::std_err > bp::null,
                    bp::std_in < bp::null, ProcessOptions(program, nativeArgs), group);

    std::ostringstream output;
    std::thread reader([&] { output << stream.rdbuf(); });
    const bool finished = process.wait_for(std::chrono::seconds(30));
    if (!finished) {
        std::error_code ec;
        group.terminate(ec);
        process.wait();
    }
    // A version-check command should not leave background descendants holding
    // the output pipe open after it exits.
    std::error_code ec;
    group.terminate(ec);
    reader.join();
    if (!finished) {
        throw std::runtime_error("Command timed out: " + AppPaths::toUtf8(executable));
    }
    if (exitCode(process) != 0) {
        throw std::runtime_error("Command exited with code " + std::to_string(exitCode(process)) +
                                 ": " + AppPaths::toUtf8(executable));
    }
    return output.str();
}

std::string Utils::runAndCaptureOutput(const std::string& command, bool captureStderr)
{
    auto args = parseArguments(command);
    if (args.empty()) {
        throw std::runtime_error("Empty command.");
    }
    auto executable = findExecutable(args.front());
    args.erase(args.begin());
    return runAndCaptureOutput(executable, args, captureStderr);
}

int Utils::runProcess(const fs::path& executable,
                      const std::vector<std::string>& args,
                      const fs::path& workingDir,
                      const std::string& action,
                      const Environment& environment,
                      bool captureOutput,
                      bool detach,
                      const fs::path& applicationLog)
{
    try {
        if (executable.empty()) {
            throw std::runtime_error("Executable not found.");
        }
        const auto program = executable.native();
        const auto nativeArgs = processArguments(args);
        const auto directory = workingDirectory(workingDir).native();
        auto env = processEnvironment(environment);
        if (!applicationLog.empty()) {
            // Keep both streams writable after the GUI and worker exit.
            fs::create_directories(applicationLog.parent_path());
#ifdef _WIN32
            FILE* file = _wfsopen(applicationLog.c_str(), L"ab", _SH_DENYNO);
#else
            FILE* file = std::fopen(applicationLog.c_str(), "a");
#endif
            std::unique_ptr<FILE, decltype(&std::fclose)> output(file, &std::fclose);
            if (!output) {
                throw std::runtime_error("Cannot open application log: " + AppPaths::toUtf8(applicationLog));
            }
            spdlog::info("Application output: {}", AppPaths::toUtf8(applicationLog));
            bp::child process(bp::exe = program, bp::args = nativeArgs, bp::start_dir = directory,
                              bp::env = env, bp::std_in < bp::null, (bp::std_out & bp::std_err) > output.get(),
                              ProcessOptions(program, nativeArgs, true, true));
            // Catch immediate errors such as a missing import. A long-running
            // application takes over once its startup interval has elapsed.
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(750);
            while (std::chrono::steady_clock::now() < deadline) {
                if (!process.running()) {
                    const int code = exitCode(process);
                    if (code != 0) {
                        spdlog::error("Application startup failed (exit code {}). See {}.", code,
                                      AppPaths::toUtf8(applicationLog));
                    }
                    return code;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
            }
            process.detach();
            return 0;
        }
        if (detach) {
            bp::child process(bp::exe = program, bp::args = nativeArgs, bp::start_dir = directory,
                              bp::env = env, bp::std_in < bp::null, bp::std_out > bp::null,
                              bp::std_err > bp::null, ProcessOptions(program, nativeArgs, true, true));
            process.detach();
            return 0;
        }
        if (!captureOutput) {
            bp::child process(bp::exe = program, bp::args = nativeArgs,
                              bp::start_dir = directory, bp::env = env,
                              ProcessOptions(program, nativeArgs, false));
            process.wait();
            return exitCode(process);
        }

        bp::ipstream out;
        bp::ipstream err;
        bp::child process(bp::exe = program, bp::args = nativeArgs, bp::start_dir = directory,
                          bp::env = env, bp::std_out > out, bp::std_err > err,
                          bp::std_in < bp::null, ProcessOptions(program, nativeArgs));

        auto logStream = [&](bp::ipstream& stream, bool error) {
            std::string line;
            while (std::getline(stream, line)) {
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                if (error) {
                    spdlog::warn("{}: {}", action, line);
                } else {
                    spdlog::info("{}: {}", action, line);
                }
            }
        };
        std::jthread outThread(logStream, std::ref(out), false);
        std::jthread errThread(logStream, std::ref(err), true);
        process.wait();
        return exitCode(process);
    } catch (const std::exception& error) {
        spdlog::error("Failed to {}: {}", action, error.what());
        return 1;
    }
}

int Utils::runShellCommand(const std::string& command, const fs::path& workingDir,
                           const Environment& environment, bool captureOutput)
{
#ifdef _WIN32
    const wchar_t* comspec = _wgetenv(L"COMSPEC");
    const fs::path shell = comspec && *comspec ? fs::path(comspec) : findExecutable("cmd.exe");
    return runProcess(shell, {"/d", "/s", "/c", command}, workingDir, "run install command",
                      environment, captureOutput);
#else
    return runProcess("/bin/sh", {"-c", command}, workingDir, "run install command",
                      environment, captureOutput);
#endif
}

std::vector<char> Utils::extractResource(const std::string& resourceName)
{
#ifdef _WIN32
    if (resourceName != "get_python_version.py") {
        return {};
    }
    const auto module = GetModuleHandleW(nullptr);
    const HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(PYAPPEXEC_PYTHON_VERSION_RESOURCE),
                                        reinterpret_cast<LPCWSTR>(RT_RCDATA));
    if (!resource) {
        return {};
    }
    const HGLOBAL loaded = LoadResource(module, resource);
    if (!loaded) {
        return {};
    }
    const auto size = SizeofResource(module, resource);
    const auto* data = static_cast<const char*>(LockResource(loaded));
    if (!data || size == 0) {
        return {};
    }
    return std::vector<char>(data, data + size);
#else
    resources_get_resource();
    const std::string path = "/net/quicknode/pyappexec/scripts/" + resourceName;
    GBytes* bytes = g_resources_lookup_data(path.c_str(), G_RESOURCE_LOOKUP_FLAGS_NONE, nullptr);
    if (!bytes) {
        return {};
    }
    gsize size;
    const char* data = static_cast<const char*>(g_bytes_get_data(bytes, &size));
    std::vector<char> result(data, data + size);
    g_bytes_unref(bytes);
    return result;
#endif
}

std::string Utils::runPythonScriptFromResourceAndCaptureOutput(const std::string& scriptName,
                                                              const fs::path& python)
{
    auto script = extractResource(scriptName);
    if (script.empty()) {
        throw std::runtime_error("Missing embedded Python script: " + scriptName);
    }
    return runAndCaptureOutput(python, {"-I", "-c", std::string(script.begin(), script.end())});
}

bool Utils::downloadFile(const std::string& url, const fs::path& output,
                         const std::string& expectedSha256, bool httpsOnly)
{
    const fs::path temporary = uniqueSibling(output);
    try {
        fs::create_directories(output.parent_path());
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) {
            throw std::runtime_error("Unable to open download destination.");
        }
        auto curl = openCurl(url, httpsOnly);
        curl_off_t lastProgress = 0;
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, writeDownload);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &file);
        curl_easy_setopt(curl.get(), CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl.get(), CURLOPT_XFERINFOFUNCTION, reportDownload);
        curl_easy_setopt(curl.get(), CURLOPT_XFERINFODATA, &lastProgress);
        spdlog::info("Downloading {} to {}", url, AppPaths::toUtf8(output));
        const CURLcode result = curl_easy_perform(curl.get());
        file.close();
        if (result != CURLE_OK) {
            throw std::runtime_error(curl_easy_strerror(result));
        }
        if (!file || fs::file_size(temporary) == 0) {
            throw std::runtime_error("Download is empty or could not be written.");
        }
        if (!expectedSha256.empty() && sha256(temporary) != expectedSha256) {
            throw std::runtime_error("SHA-256 checksum does not match.");
        }
        replaceFile(temporary, output);
        spdlog::info("Download completed: {}", AppPaths::toUtf8(output));
        return true;
    } catch (const std::exception& error) {
        std::error_code ec;
        fs::remove(temporary, ec);
        spdlog::error("Download failed for {}: {}", url, error.what());
        return false;
    }
}

std::uintmax_t Utils::getRemoteFileSize(const std::string& url)
{
    try {
        auto curl = openCurl(url);
        curl_easy_setopt(curl.get(), CURLOPT_NOBODY, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, 5L);
        if (curl_easy_perform(curl.get()) != CURLE_OK) {
            return 0;
        }
        curl_off_t size = 0;
        if (curl_easy_getinfo(curl.get(), CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &size) != CURLE_OK ||
            size <= 0) {
            return 0;
        }
        return static_cast<std::uintmax_t>(size);
    } catch (const std::exception&) {
        return 0;
    }
}

std::string Utils::getFileNameFromUrl(const std::string& url)
{
    const std::string path = url.substr(0, url.find_first_of("?#"));
    const auto slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string Utils::extractVersion(const std::string& output, const std::string& pattern)
{
    std::smatch match;
    if (std::regex_search(output, match, std::regex(pattern))) {
        return match.str(match.size() > 1 ? 1 : 0);
    }
    return {};
}

bool Utils::isVersionAtLeast(const std::string& current, const std::string& required)
{
    auto installed = versionParts(current);
    auto minimum = versionParts(required);
    if (installed.empty() || minimum.empty()) {
        return false;
    }
    const std::size_t length = std::max(installed.size(), minimum.size());
    installed.resize(length, 0);
    minimum.resize(length, 0);
    return installed >= minimum;
}
