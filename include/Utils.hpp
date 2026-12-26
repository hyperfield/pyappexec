#ifndef UTILS_HPP
#define UTILS_HPP

#include <filesystem>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

class Utils
{
public:
    using Environment = std::vector<std::pair<std::string, std::string>>;

    static std::filesystem::path findExecutable(
        const std::string& program,
        const std::vector<std::filesystem::path>& preferredPaths = {},
        const std::filesystem::path& workingDir = {});
    static std::vector<std::filesystem::path> executableSearchDirectories();
    static std::vector<std::string> parseArguments(const std::string& command);
    static std::string runPythonScriptFromResourceAndCaptureOutput(
        const std::string& scriptName, const std::filesystem::path& python);
    static std::vector<char> extractResource(const std::string& resourceName);
    static std::string runAndCaptureOutput(
        const std::filesystem::path& executable,
        const std::vector<std::string>& args,
        bool captureStderr = false,
        const std::filesystem::path& workingDir = {},
        const Environment& environment = {});
    static std::string runAndCaptureOutput(const std::string& command, bool captureStderr);
    static int runProcess(const std::filesystem::path& executable,
                          const std::vector<std::string>& args,
                          const std::filesystem::path& workingDir,
                          const std::string& action,
                          const Environment& environment = {},
                          bool captureOutput = true,
                          bool detach = false,
                          const std::filesystem::path& applicationLog = {});
    static int runShellCommand(const std::string& command,
                               const std::filesystem::path& workingDir,
                               const Environment& environment = {},
                               bool captureOutput = true);

    static std::filesystem::path uniqueSibling(const std::filesystem::path& path);
    static void replaceFile(const std::filesystem::path& source, const std::filesystem::path& destination);
    static void atomicWrite(const std::filesystem::path& path, const std::string& data);
    static std::string sha256(const std::filesystem::path& path);
    static std::string sha256Text(const std::string& data);
    static bool downloadFile(const std::string& url, const std::filesystem::path& output,
                             const std::string& expectedSha256 = {}, bool httpsOnly = false);
    static std::uintmax_t getRemoteFileSize(const std::string& url);
    static std::string getFileNameFromUrl(const std::string& url);
    static std::string extractVersion(const std::string& output, const std::string& regexPattern);
    static bool isVersionAtLeast(const std::string& current, const std::string& required);
};

#endif
