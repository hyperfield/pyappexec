#include "PythonProject.hpp"
#include "gui/win32/NativeWindow.hpp"
#include "installer/BinaryPackager.hpp"
#include "installer/IniTemplate.hpp"
#include "installer/ProjectInspector.hpp"
#include "AppMetadata.hpp"
#include "AppPaths.hpp"
#include "SpecConfig.hpp"

#include <commctrl.h>
#include <shellapi.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <future>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace installer {
namespace {
namespace fs = std::filesystem;
using win32ui::utf8;
using win32ui::wide;

std::string fieldText(HWND control)
{
    return trimText(utf8(win32ui::text(control)));
}

void setText(HWND control, const std::string& value)
{
    SetWindowTextW(control, wide(value).c_str());
}

std::string relativePath(const fs::path& path, const fs::path& root)
{
    if (path.empty()) {
        return {};
    }
    const auto relative = path.lexically_relative(root);
    const auto string = (relative.empty() ? path : relative).generic_u8string();
    return std::string(string.begin(), string.end());
}

enum class Operation { Install, Repair, Uninstall };

struct OperationResult {
    Operation action;
    bool succeeded{false};
    std::string appName;
    std::string launcher;
    std::string iniPath;
    std::string error;
    bool cliOnly{false};
};

class InstallerWindow final : public win32ui::Window {
public:
    explicit InstallerWindow(fs::path executableDirectory)
        : packager_(std::move(executableDirectory))
    {
        setResult(0);
    }

    int run()
    {
        return Window::run(L"PyAppExec.Installer", L"PyAppExec Installer " + wide(AppMetadata::kVersion),
                           760, 650, 650, 580);
    }

private:
    struct Field {
        HWND label{};
        HWND edit{};
    };

    enum FieldIndex { Project, AppName, Executable, Entry, Requirements, AppId, FieldCount };
    enum ControlId { projectId = 100, browseId, repairId, uninstallId, aboutId };
    static constexpr UINT_PTR operationTimer = 1;

    void createControls() override
    {
        const auto menu = CreateMenu();
        const auto help = CreatePopupMenu();
        AppendMenuW(help, MF_STRING, aboutId, L"&About PyAppExec Installer");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(help), L"&Help");
        SetMenu(handle(), menu);

        heading_ = addControl(L"STATIC", L"Set up your Python project", SS_LEFT, 0, 0, Font::Heading);
        subtitle_ = addControl(L"STATIC", L"Choose the project directory and configure its launcher.", SS_LEFT);

        const std::array<const wchar_t*, FieldCount> labels{
            L"&Python project", L"&App name", L"&Launcher filename",
            L"&Entry point", L"&Dependencies (optional)", L"App &ID"
        };
        for (int i = 0; i < FieldCount; ++i) {
            fields_[i].label = addControl(L"STATIC", labels[i], SS_LEFT);
            fields_[i].edit = addControl(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP,
                                         i == Project ? projectId : 0, WS_EX_CLIENTEDGE);
            SendMessageW(fields_[i].edit, EM_SETLIMITTEXT, 32767, 0);
            if (i == Project) {
                browse_ = addControl(L"BUTTON", L"&Browse...", BS_PUSHBUTTON | WS_TABSTOP, browseId);
            }
        }
        SendMessageW(fields_[Entry].edit, EM_SETCUEBANNER, TRUE,
                     reinterpret_cast<LPARAM>(L"Path, -m package, script:name or package.module:function"));
        SendMessageW(fields_[Requirements].edit, EM_SETCUEBANNER, TRUE,
                     reinterpret_cast<LPARAM>(L"requirements.txt or pyproject.toml"));
        setText(fields_[AppId].edit, generateAppId());

        handoff_ = addControl(L"BUTTON", L"Close setup when the application starts", BS_AUTOCHECKBOX | WS_TABSTOP);
        hide_ = addControl(L"BUTTON", L"Hide GUI/CLI after successful runs", BS_AUTOCHECKBOX | WS_TABSTOP);
        cliOnly_ = addControl(L"BUTTON", L"Copy only the CLI launcher (reduces size)", BS_AUTOCHECKBOX | WS_TABSTOP);
        activity_ = addControl(L"STATIC", L"Activity", SS_LEFT);
        log_ = addControl(L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | WS_VSCROLL | WS_TABSTOP,
                          0, WS_EX_CLIENTEDGE, Font::Monospace);
        SendMessageW(log_, EM_SETLIMITTEXT, 2000000, 0);
        progress_ = addControl(PROGRESS_CLASSW, L"", PBS_MARQUEE);
        ShowWindow(progress_, SW_HIDE);

        repair_ = addControl(L"BUTTON", L"Update / &Repair", BS_PUSHBUTTON | WS_TABSTOP, repairId);
        EnableWindow(repair_, FALSE);
        uninstall_ = addControl(L"BUTTON", L"&Uninstall", BS_PUSHBUTTON | WS_TABSTOP, uninstallId);
        install_ = addControl(L"BUTTON", L"&Install PyAppExec", BS_DEFPUSHBUTTON | WS_TABSTOP, IDOK);
        EnableWindow(install_, FALSE);
        EnableWindow(uninstall_, FALSE);
        SetFocus(fields_[Project].edit);
    }

    void layout(int width, int height) override
    {
        constexpr int margin = 24;
        constexpr int labelWidth = 170;
        const int content = width - 2 * margin;
        place(heading_, margin, 20, content, 34);
        place(subtitle_, margin, 62, content, 24);
        for (int i = 0; i < FieldCount; ++i) {
            const int y = 104 + i * 36;
            place(fields_[i].label, margin, y + 5, labelWidth - 12, 23);
            const int available = content - labelWidth;
            place(fields_[i].edit, margin + labelWidth, y, available - (i == Project ? 112 : 0), 28);
            if (i == Project) {
                place(browse_, width - margin - 100, y, 100, 28);
            }
        }
        place(handoff_, margin, 330, content, 26);
        place(hide_, margin, 358, content, 26);
        place(cliOnly_, margin, 386, content, 26);
        place(activity_, margin, 420, content, 22);
        place(log_, margin, 446, content, height - 446 - 76);
        place(progress_, margin, height - 41, width - 2 * margin - 488, 10);
        place(repair_, width - margin - 476, height - 52, 162, 32);
        place(uninstall_, width - margin - 302, height - 52, 126, 32);
        place(install_, width - margin - 164, height - 52, 164, 32);
    }

    void logMessage(const std::string& message)
    {
        if (!message.empty()) {
            win32ui::appendLog(log_, wide(message) + L"\n");
        }
    }

    void updateButtons()
    {
        std::error_code error;
        const auto project = AppPaths::fromUtf8(fieldText(fields_[Project].edit));
        const bool exists = !project.empty() && fs::is_directory(project, error);
        const bool installed = exists &&
            (fs::exists(project / "pyappexec.ini", error) || fs::exists(project / ".pyappexec-install.json", error));
        EnableWindow(install_, exists && !busy_);
        EnableWindow(repair_, exists && !busy_ && fs::is_regular_file(project / "pyappexec.ini", error));
        EnableWindow(uninstall_, installed && !busy_);
    }

    void refreshInspection()
    {
        const auto projectText = fieldText(fields_[Project].edit);
        std::error_code error;
        fs::path root;
        if (!projectText.empty()) {
            root = fs::canonical(AppPaths::fromUtf8(projectText), error);
        }
        if (error) {
            root.clear();
        }
        if (root == inspectedProject_) {
            updateButtons();
            return;
        }
        inspectedProject_ = root;
        const auto project = AppPaths::toUtf8(root);
        const auto inspection = inspector_.inspect(project);
        setText(fields_[AppName].edit, inspection.suggestedAppName);
        setText(fields_[Executable].edit, lowerAscii(inspection.suggestedAppName));
        setText(fields_[Entry].edit, inspection.suggestedExecPath);
        setText(fields_[Requirements].edit, inspection.suggestedRequirementsPath);
        setText(fields_[AppId].edit, generateAppId());
        win32ui::setChecked(handoff_, false);
        win32ui::setChecked(hide_, false);

        for (const auto& note : inspection.notes) {
            logMessage(note);
        }
        if (root.empty()) {
            updateButtons();
            return;
        }

        const auto ini = root / "pyappexec.ini";
        if (fs::is_regular_file(ini)) {
            try {
                const SpecConfig config(ini);
                const std::string section = "Windows:main";
                const auto name = trimText(config.get_value(section, "app_name"));
                const auto id = trimText(config.get_value(section, "app_id"));
                if (!name.empty()) {
                    setText(fields_[AppName].edit, name);
                }
                if (!id.empty()) {
                    setText(fields_[AppId].edit, id);
                }
                const auto close = lowerAscii(trimText(config.get_value(section, "GUI_CLOSE_AFTER_LAUNCH")));
                win32ui::setChecked(handoff_, close == "1" || close == "true" || close == "on" || close == "yes");
                auto hide = trimText(config.get_value(section, "GUI_CLI_HIDE_AFTER_SUCCESS"));
                if (hide.empty()) {
                    hide = trimText(config.get_value(section, "GUI_HIDE_AFTER_SUCCESS"));
                }
                hide = lowerAscii(hide);
                win32ui::setChecked(hide_, hide == "1" || hide == "true" || hide == "yes" || hide == "on");
                const auto state = AppPaths::stateFromConfig(config);
                const auto target = PythonEntry::read(config, section);
                const auto entry = AppPaths::resolve(target.path, state.appDir);
                const auto requirements = AppPaths::resolve(config.get_value(section, "requirements_file"), state.appDir);
                if (!entry.empty()) {
                    setText(fields_[Entry].edit, relativePath(entry, root));
                } else {
                    setText(fields_[Entry].edit, target.field());
                }
                setText(fields_[Requirements].edit, relativePath(requirements, root));
            } catch (const std::exception& error) {
                logMessage(error.what());
            }
        }
        try {
            if (const auto launcher = packager_.installedLauncher(project); !launcher.empty()) {
                setText(fields_[Executable].edit, launcher);
            }
        } catch (const std::exception& error) {
            logMessage(error.what());
        }
        updateButtons();
    }

    SettingsModel gatherSettings() const
    {
        SettingsModel settings;
        settings.projectPath = fieldText(fields_[Project].edit);
        settings.appName = fieldText(fields_[AppName].edit);
        settings.executableName = fieldText(fields_[Executable].edit);
        settings.appId = fieldText(fields_[AppId].edit);
        settings.closeAfterLaunch = win32ui::checked(handoff_);
        settings.hideGuiAfterSuccess = win32ui::checked(hide_);
        settings.copyCliOnly = win32ui::checked(cliOnly_);
        return settings;
    }

    void warning(const wchar_t* instruction, const wchar_t* content)
    {
        win32ui::showMessage(handle(), L"PyAppExec Installer", instruction, content, true);
    }

    void install()
    {
        if (busy_) {
            return;
        }
        refreshInspection();
        SettingsModel settings = gatherSettings();
        const auto project = AppPaths::fromUtf8(settings.projectPath);
        if (!fs::is_directory(project)) {
            warning(L"Select a project", L"Select an existing Python project directory.");
            return;
        }
        if (!settings.hasSafeExecutableName()) {
            warning(L"Invalid launcher name", L"Choose a filename without path separators or reserved names.");
            return;
        }
        if (settings.appId.empty()) {
            settings.appId = generateAppId();
            setText(fields_[AppId].edit, settings.appId);
            logMessage("App ID was empty; generated " + settings.appId);
        }
        if (!isValidAppId(settings.appId)) {
            warning(L"Invalid App ID", L"App ID must contain 6-20 letters and numbers.");
            return;
        }

        InspectionResult inspection = inspector_.inspect(settings.projectPath);
        inspection.suggestedExecPath = fieldText(fields_[Entry].edit);
        inspection.suggestedRequirementsPath = fieldText(fields_[Requirements].edit);
        const auto target = PythonEntry::fromField(inspection.suggestedExecPath);
        if (!target.valid() || (!target.path.empty() && !fs::is_regular_file(project / AppPaths::fromUtf8(target.path)))) {
            warning(L"Missing entry point", L"Enter a script path, -m package, script:name or module:function.");
            return;
        }
        if (!inspection.suggestedRequirementsPath.empty() &&
            !fs::is_regular_file(project / AppPaths::fromUtf8(inspection.suggestedRequirementsPath))) {
            warning(L"Missing requirements file", L"Choose requirements.txt, pyproject.toml or another existing requirements file.");
            return;
        }

        const auto ini = project / "pyappexec.ini";
        if (fs::exists(ini) &&
            !win32ui::confirm(handle(), L"PyAppExec Installer", L"Overwrite existing configuration?",
                             ini.wstring() + L" already exists. Use Update / Repair to keep it. Overwrite it with a new configuration?")) {
            logMessage("Installation cancelled: existing pyappexec.ini left untouched.");
            return;
        }
        auto contents = IniTemplate().generate(settings, inspection);
        startOperation(std::move(settings), std::move(contents), Operation::Install);
    }

    void repair()
    {
        refreshInspection();
        if (win32ui::confirm(handle(), L"PyAppExec Installer", L"Update / Repair PyAppExec?",
                             L"Close the application first. This refreshes the launcher and runtime files. "
                             L"Your existing pyappexec.ini and application state will be kept. "
                             L"Use Install to apply configuration edits instead.")) {
            startOperation(gatherSettings(), {}, Operation::Repair);
        }
    }

    void uninstall()
    {
        if (busy_) {
            return;
        }
        refreshInspection();
        SettingsModel settings = gatherSettings();
        if (settings.projectPath.empty()) {
            warning(L"Select a project", L"Select a Python project directory to uninstall from.");
            return;
        }
        if (win32ui::confirm(handle(), L"PyAppExec Installer", L"Uninstall PyAppExec?",
                             L"This will remove the PyAppExec-managed launcher, runtime files, configuration and state for this app.")) {
            startOperation(std::move(settings), {}, Operation::Uninstall);
        }
    }

    void setBusy(bool busy)
    {
        busy_ = busy;
        for (const auto& field : fields_) {
            EnableWindow(field.edit, !busy);
        }
        EnableWindow(browse_, !busy);
        EnableWindow(cliOnly_, !busy);
        EnableWindow(handoff_, !busy);
        EnableWindow(hide_, !busy);
        ShowWindow(progress_, busy ? SW_SHOW : SW_HIDE);
        SendMessageW(progress_, PBM_SETMARQUEE, busy, 30);
        updateButtons();
    }

    void startOperation(SettingsModel settings, std::string iniContents, Operation action)
    {
        logMessage(action == Operation::Repair ? "Updating PyAppExec and checking runtime files..." :
                   action == Operation::Install ? "Installing PyAppExec..." : "Uninstalling PyAppExec...");
        setBusy(true);
        try {
            operation_ = std::async(std::launch::async,
                [this, settings = std::move(settings), ini = std::move(iniContents), action] {
                    OperationResult result{};
                    result.action = action;
                    result.appName = settings.appName;
                    result.launcher = settings.launcherArtifactName();
                    result.cliOnly = settings.copyCliOnly;
                    if (action == Operation::Repair) {
                        result.succeeded = packager_.update(settings, &result.error);
                    } else if (action == Operation::Install) {
                        result.succeeded = packager_.install(settings, ini, &result.iniPath, &result.error, false, true);
                    } else {
                        result.succeeded = packager_.uninstall(settings, &result.error);
                    }
                    return result;
                });
            if (!SetTimer(handle(), operationTimer, 70, nullptr)) {
                operation_.wait();
                finishOperation();
            }
        } catch (const std::exception&) {
            setBusy(false);
            throw;
        }
    }

    void finishOperation()
    {
        KillTimer(handle(), operationTimer);
        OperationResult result{};
        try {
            result = operation_.get();
        } catch (const std::exception&) {
            setBusy(false);
            throw;
        }
        setBusy(false);
        if (!result.succeeded) {
            logMessage(result.error);
            win32ui::showMessage(handle(), L"PyAppExec Installer",
                result.action == Operation::Repair ? L"Update / Repair failed" :
                result.action == Operation::Install ? L"Installation failed" : L"Uninstallation failed",
                result.error.empty() ? L"Unknown error." : wide(result.error), true);
            return;
        }
        if (result.action == Operation::Repair) {
            logMessage("Update / Repair complete. Kept the existing pyappexec.ini.");
            win32ui::showMessage(handle(), L"PyAppExec Installer", L"Update / Repair complete",
                                   L"The launcher and runtime files are ready. Your pyappexec.ini was preserved.");
        } else if (result.action == Operation::Install) {
            logMessage("Generated " + result.iniPath);
            logMessage("Copied launcher as " + result.launcher);
            if (result.cliOnly) {
                logMessage("CLI-only mode: using the command-line launcher.");
            }
            win32ui::showMessage(handle(), L"PyAppExec Installer", L"Installation complete",
                                 L"PyAppExec was installed for " + wide(result.appName.empty() ? result.launcher : result.appName) + L".");
            const auto ini = AppPaths::fromUtf8(result.iniPath);
            ShellExecuteW(handle(), L"open", ini.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else {
            logMessage("Uninstall completed.");
            win32ui::showMessage(handle(), L"PyAppExec Installer", L"Uninstallation complete", L"PyAppExec was uninstalled.");
        }
        updateButtons();
    }

    LRESULT onMessage(UINT message, WPARAM wParam, LPARAM lParam) override
    {
        if (message == WM_TIMER && wParam == operationTimer) {
            if (operation_.valid() && operation_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                finishOperation();
            }
            return 0;
        }
        if (message == WM_COMMAND) {
            const auto id = LOWORD(wParam);
            if (id == aboutId) {
                win32ui::showAbout(handle(), L"About PyAppExec Installer",
                    L"Create a portable PyAppExec launcher and configuration for an existing Python project.");
                return 0;
            }
            if (id == projectId && !busy_) {
                if (HIWORD(wParam) == EN_CHANGE) {
                    updateButtons();
                } else if (HIWORD(wParam) == EN_KILLFOCUS) {
                    refreshInspection();
                }
                return 0;
            }
            if (!busy_) {
                switch (id) {
                    case browseId: {
                        const auto chosen = win32ui::pickFolder(handle(), AppPaths::fromUtf8(fieldText(fields_[Project].edit)));
                        if (!chosen.empty()) {
                            setText(fields_[Project].edit, AppPaths::toUtf8(chosen));
                            refreshInspection();
                        }
                        return 0;
                    }
                    case IDOK:
                        if (IsWindowEnabled(install_)) {
                            install();
                        }
                        return 0;
                    case repairId:
                        if (IsWindowEnabled(repair_)) {
                            repair();
                        }
                        return 0;
                    case uninstallId:
                        if (IsWindowEnabled(uninstall_)) {
                            uninstall();
                        }
                        return 0;
                    case IDCANCEL:
                        DestroyWindow(handle());
                        return 0;
                    default:
                        break;
                }
            }
        }
        if (message == WM_CLOSE && busy_) {
            return 0;
        }
        return Window::onMessage(message, wParam, lParam);
    }

    BinaryPackager packager_;
    ProjectInspector inspector_;
    fs::path inspectedProject_;
    std::future<OperationResult> operation_;
    bool busy_{false};
    std::array<Field, FieldCount> fields_{};
    HWND heading_{nullptr};
    HWND subtitle_{nullptr};
    HWND browse_{nullptr};
    HWND handoff_{nullptr};
    HWND hide_{nullptr};
    HWND cliOnly_{nullptr};
    HWND activity_{nullptr};
    HWND log_{nullptr};
    HWND progress_{nullptr};
    HWND repair_{nullptr};
    HWND install_{nullptr};
    HWND uninstall_{nullptr};
};

} // namespace
} // namespace installer

namespace {

void attachConsole()
{
    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (output && output != INVALID_HANDLE_VALUE && GetFileType(output) != FILE_TYPE_UNKNOWN) {
        return;
    }
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* stream = nullptr;
        freopen_s(&stream, "CONOUT$", "w", stdout);
        freopen_s(&stream, "CONOUT$", "w", stderr);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    try {
        const auto arguments = win32ui::commandLineArguments();
        for (std::size_t i = 1; i < arguments.size(); ++i) {
            if (arguments[i] == L"--help" || arguments[i] == L"-h") {
                attachConsole();
                std::cout << "PyAppExec Installer\nUsage: pyappexec_installer [--help] [--version]\n";
                if (SUCCEEDED(com)) {
                    CoUninitialize();
                }
                return 0;
            }
            if (arguments[i] == L"--version" || arguments[i] == L"-v") {
                attachConsole();
                std::cout << "PyAppExec Installer " << AppMetadata::kVersion << '\n'
                          << "Author: " << AppMetadata::kAuthor << '\n'
                          << "Years: " << AppMetadata::kYears << '\n'
                          << "Repo: " << AppMetadata::kGithub << '\n';
                if (SUCCEEDED(com)) {
                    CoUninitialize();
                }
                return 0;
            }
        }
        if (FAILED(com)) {
            throw std::runtime_error("Unable to initialize the Windows installer.");
        }
        const int result = installer::InstallerWindow(win32ui::executablePath().parent_path()).run();
        CoUninitialize();
        return result;
    } catch (const std::exception& error) {
        win32ui::showMessage(nullptr, L"PyAppExec Installer", L"Unable to open the installer", win32ui::wide(error.what()), true);
        if (SUCCEEDED(com)) {
            CoUninitialize();
        }
        return 1;
    }
}
