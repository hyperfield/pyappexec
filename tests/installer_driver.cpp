#include "installer/BinaryPackager.hpp"
#include "installer/IniTemplate.hpp"
#include "installer/ProjectInspector.hpp"
#include "AppPaths.hpp"

#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <QCoreApplication>
#include <QStringList>
#endif

namespace {

int run(const std::vector<std::string>& args, const std::filesystem::path& executableDirectory)
{
    if (args.size() != 4) {
        return 2;
    }
    installer::SettingsModel settings;
    settings.projectPath = args[2];
    settings.appName = "Regression fixture";
    settings.executableName = args[3];
    settings.appId = "REVIEW0001";
    settings.copyCliOnly = args[1] == "install-cli";
    installer::BinaryPackager packager(executableDirectory);
    std::string error;
    bool ok = false;
    if (args[1] == "update") {
        ok = packager.update(settings, &error);
    } else if (args[1] == "uninstall") {
        ok = packager.uninstall(settings, &error);
    } else {
        const auto inspection = installer::ProjectInspector().inspect(settings.projectPath);
        const auto ini = installer::IniTemplate().generate(settings, inspection);
        ok = packager.install(settings, ini, nullptr, &error, false, true);
    }
    if (!ok) {
        std::cerr << error << '\n';
    }
    return ok ? 0 : 1;
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
{
    std::vector<std::string> args;
    for (int i = 0; i < argc; ++i) {
        args.push_back(AppPaths::toUtf8(std::filesystem::path(argv[i])));
    }
    std::wstring executable(32768, L'\0');
    const DWORD size = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (size == 0 || size >= executable.size()) {
        return 2;
    }
    executable.resize(size);
    return run(args, std::filesystem::path(executable).parent_path());
}
#else
int main(int argc, char** argv)
{
#ifdef __APPLE__
    QCoreApplication app(argc, argv);
    std::vector<std::string> args;
    for (const auto& argument : app.arguments()) {
        args.push_back(argument.toStdString());
    }
    return run(args, AppPaths::fromUtf8(app.applicationDirPath().toStdString()));
#else
    std::vector<std::string> args(argv, argv + argc);
    std::error_code error;
    auto executable = std::filesystem::read_symlink("/proc/self/exe", error);
    if (error) {
        executable = std::filesystem::absolute(AppPaths::fromUtf8(args.front()));
    }
    return run(args, executable.parent_path());
#endif
}
#endif
