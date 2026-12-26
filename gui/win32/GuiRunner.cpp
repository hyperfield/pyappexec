#include "gui/GuiRunner.hpp"
#include "AppPaths.hpp"
#include "gui/win32/NativeWindow.hpp"
#include "ConfigLoader.hpp"
#include "WindowsCommandLine.hpp"
#include "WindowsProcess.hpp"

#include <commctrl.h>
#include <shellapi.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace {
using win32ui::wide;

using win32process::Handle;
using win32process::ProcessAttributes;
using win32process::processError;

struct Pipe {
    Handle read;
    Handle write;
};

Pipe createPipe()
{
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    HANDLE reader = nullptr;
    HANDLE writer = nullptr;
    if (!CreatePipe(&reader, &writer, &security, 0)) {
        processError("Creating a launcher output pipe");
    }
    Pipe pipe{Handle(reader), Handle(writer)};
    if (!SetHandleInformation(reader, HANDLE_FLAG_INHERIT, 0)) {
        processError("Configuring a launcher output pipe");
    }
    return pipe;
}

class WorkerProcess {
public:
    ~WorkerProcess() { stop(); }

    void start(const std::vector<std::wstring>& arguments)
    {
        auto output = createPipe();
        auto errors = createPipe();
        SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
        Handle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!input) {
            processError("Opening launcher standard input");
        }

        std::array<HANDLE, 3> inherited{input.get(), output.write.get(), errors.write.get()};
        ProcessAttributes attributes;
        attributes.inheritHandles(inherited.data(), inherited.size());
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof(startup);
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdInput = input.get();
        startup.StartupInfo.hStdOutput = output.write.get();
        startup.StartupInfo.hStdError = errors.write.get();
        startup.lpAttributeList = attributes.get();

        const auto program = win32ui::executablePath();
        std::wstring command = WindowsCommandLine::quoteWindowsArgument(program.wstring());
        for (const auto& argument : arguments) {
            command += L" " + WindowsCommandLine::quoteWindowsArgument(argument);
        }

        PROCESS_INFORMATION information{};
        if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE,
                            EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED,
                            nullptr, nullptr, &startup.StartupInfo, &information)) {
            processError("Starting the launcher worker");
        }
        process_.reset(information.hProcess);
        Handle thread(information.hThread);

        // Keep the worker and its children together for cancellation.
        job_.reset(CreateJobObjectW(nullptr, nullptr));
        if (job_) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if (!SetInformationJobObject(job_.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
                !AssignProcessToJobObject(job_.get(), process_.get())) {
                job_.reset();
            }
        }
        if (ResumeThread(thread.get()) == static_cast<DWORD>(-1)) {
            const auto error = GetLastError();
            stop();
            throw std::system_error(static_cast<int>(error), std::system_category(), "Starting the launcher worker");
        }
        output_ = std::move(output.read);
        errors_ = std::move(errors.read);
    }

    std::string readStdout() { return readAvailable(output_); }
    std::string readStderr() { return readAvailable(errors_); }

    std::optional<DWORD> exitCode() const
    {
        if (!process_) {
            return std::nullopt;
        }
        const DWORD state = WaitForSingleObject(process_.get(), 0);
        if (state == WAIT_FAILED) {
            processError("Checking the launcher worker");
        }
        if (state == WAIT_OBJECT_0) {
            DWORD code = 1;
            if (GetExitCodeProcess(process_.get(), &code)) {
                return code;
            }
            return 1;
        }
        return std::nullopt;
    }

    void stop() noexcept
    {
        const DWORD state = process_ ? WaitForSingleObject(process_.get(), 0) : WAIT_FAILED;
        if (state == WAIT_TIMEOUT) {
            if (!job_ || !TerminateJobObject(job_.get(), 1)) {
                TerminateProcess(process_.get(), 1);
            }
            WaitForSingleObject(process_.get(), 3000);
        } else if (state == WAIT_OBJECT_0 && job_) {
            // A successfully completed worker may have started independent
            // application processes. Let them keep running after the setup UI closes.
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            SetInformationJobObject(job_.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        }
        process_.reset();
        job_.reset();
        output_.reset();
        errors_.reset();
    }

private:
    static std::string readAvailable(Handle& pipe)
    {
        std::array<char, 16384> buffer{};
        std::string result;
        // Bound each pass so continuous output cannot starve the window's message loop.
        constexpr std::size_t budget = 65536;
        while (pipe && result.size() < budget) {
            DWORD available = 0;
            if (!PeekNamedPipe(pipe.get(), nullptr, 0, nullptr, &available, nullptr)) {
                const auto error = GetLastError();
                if (error == ERROR_BROKEN_PIPE || error == ERROR_NO_DATA) {
                    pipe.reset();
                    break;
                }
                processError("Reading launcher output");
            }
            if (available == 0) {
                break;
            }
            const auto requested = static_cast<DWORD>(std::min<std::size_t>({available, buffer.size(), budget - result.size()}));
            DWORD count = 0;
            if (!ReadFile(pipe.get(), buffer.data(), requested, &count, nullptr)) {
                const auto error = GetLastError();
                if (error == ERROR_BROKEN_PIPE || error == ERROR_NO_DATA) {
                    pipe.reset();
                    break;
                }
                processError("Reading launcher output");
            }
            if (count == 0) {
                break;
            }
            result.append(buffer.data(), count);
        }
        return result;
    }

    Handle process_;
    Handle job_;
    Handle output_;
    Handle errors_;
};

std::string completeUtf8(std::string& pending, std::string_view data, bool final)
{
    pending.append(data);
    std::size_t length = pending.size();
    if (!final && length > 0) {
        // Retain an unfinished UTF-8 character for the next pipe read.
        std::size_t lead = length - 1;
        while (lead > 0 && length - lead < 4 &&
               (static_cast<unsigned char>(pending[lead]) & 0xc0) == 0x80) {
            --lead;
        }
        const auto byte = static_cast<unsigned char>(pending[lead]);
        std::size_t expected = 1;
        if ((byte & 0xe0) == 0xc0) {
            expected = 2;
        } else if ((byte & 0xf0) == 0xe0) {
            expected = 3;
        } else if ((byte & 0xf8) == 0xf0) {
            expected = 4;
        }
        if (length - lead < expected) {
            length = lead;
        }
    }
    std::string complete = pending.substr(0, length);
    pending.erase(0, length);
    return complete;
}

class LauncherWindow final : public win32ui::Window {
public:
    LauncherWindow(CliOptions options,
                   std::filesystem::path configPath,
                   std::filesystem::path preferencePath,
                   std::string appName,
                   std::string pythonDownloadUrl,
                   bool autoSuppress)
        : configPath_(std::move(configPath)), preferencePath_(std::move(preferencePath)),
          appName_(appName.empty() ? L"PyAppExec" : wide(appName)), pythonDownloadUrl_(wide(pythonDownloadUrl)),
          autoSuppress_(autoSuppress), options_(std::move(options)) {}

    int run()
    {
        return Window::run(L"PyAppExec.Launcher", appName_ + L" (via PyAppExec)", 700, 510, 560, 380);
    }

private:
    void createControls() override
    {
        const auto menu = CreateMenu();
        const auto help = CreatePopupMenu();
        AppendMenuW(help, MF_STRING, aboutId, L"&About PyAppExec");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(help), L"&Help");
        SetMenu(handle(), menu);

        heading_ = addControl(L"STATIC", appName_, SS_LEFT | SS_NOPREFIX, 0, 0, Font::Heading);
        status_ = addControl(L"STATIC", L"Preparing Python environment...", SS_LEFT | SS_NOPREFIX);
        progress_ = addControl(PROGRESS_CLASSW, L"", PBS_MARQUEE);
        details_ = addControl(L"STATIC", L"Setup output", SS_LEFT);
        log_ = addControl(L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | WS_VSCROLL | WS_TABSTOP,
                          0, WS_EX_CLIENTEDGE, Font::Monospace);
        SendMessageW(log_, EM_SETLIMITTEXT, 2000000, 0);
        openLogs_ = addControl(L"BUTTON", L"&Open Logs", BS_PUSHBUTTON | WS_TABSTOP, openLogsId);
        repair_ = addControl(L"BUTTON", L"Repair &Environment", BS_PUSHBUTTON | WS_TABSTOP, repairId);
        clearCache_ = addControl(L"BUTTON", L"Clear &Cache", BS_PUSHBUTTON | WS_TABSTOP, clearCacheId);
        retry_ = addControl(L"BUTTON", L"&Retry", BS_PUSHBUTTON | WS_TABSTOP, retryId);
        installPython_ = addControl(L"BUTTON", L"Install Python", BS_PUSHBUTTON | WS_TABSTOP, installPythonId);
        choosePython_ = addControl(L"BUTTON", L"Choose Python...", BS_PUSHBUTTON | WS_TABSTOP, choosePythonId);
        downloadPython_ = addControl(L"BUTTON", L"Python downloads", BS_PUSHBUTTON | WS_TABSTOP, downloadPythonId);
        hide_ = addControl(L"BUTTON", L"Hide setup on future runs", BS_AUTOCHECKBOX | WS_TABSTOP);
        close_ = addControl(L"BUTTON", L"Close", BS_DEFPUSHBUTTON | WS_TABSTOP, IDOK);
        EnableWindow(hide_, FALSE);
        EnableWindow(close_, FALSE);
        showRecovery(false);
    }

    void layout(int width, int height) override
    {
        constexpr int margin = 24;
        const int content = width - 2 * margin;
        place(heading_, margin, 20, content, 34);
        place(status_, margin, 60, content, 24);
        place(progress_, margin, 94, content, 12);
        place(details_, margin, 126, content, 22);
        place(log_, margin, 152, content, height - 152 - (recoveryVisible_ ? 166 : 76));
        place(retry_, margin, height - 142, 88, 32);
        place(repair_, margin + 96, height - 142, 180, 32);
        place(clearCache_, margin + 284, height - 142, 126, 32);
        place(openLogs_, width - margin - 236, height - 52, 114, 32);
        place(installPython_, margin, height - 100, 112, 32);
        place(choosePython_, margin + 120, height - 100, 134, 32);
        place(downloadPython_, margin + 262, height - 100, 148, 32);
        place(hide_, margin, height - 52, content - 246, 32);
        place(close_, width - margin - 110, height - 52, 110, 32);
    }

    void onShown() override
    {
        logPath_ = configPath_.parent_path() / ".pyappexec_gui.log";
        logFile_.open(logPath_, std::ios::binary | std::ios::trunc);
        if (!logFile_) {
            std::error_code error;
            const auto stateDirectory = preferencePath_.parent_path();
            std::filesystem::create_directories(stateDirectory, error);
            logFile_.clear();
            logPath_ = stateDirectory / ".pyappexec_gui.log";
            logFile_.open(logPath_, std::ios::binary | std::ios::trunc);
            if (!logFile_) {
                win32ui::appendLog(log_, L"Unable to open the GUI log file.\n");
            }
        }

        startWorker();
    }

    void showRecovery(bool visible)
    {
        recoveryVisible_ = visible;
        for (HWND button : {retry_, repair_, clearCache_, installPython_, choosePython_, downloadPython_}) {
            ShowWindow(button, visible ? SW_SHOW : SW_HIDE);
            EnableWindow(button, visible);
        }
        layoutClient();
    }

    void startWorker(RecoveryAction action = RecoveryAction::None)
    {
        options_.recovery = action;
        completedSuccessfully_ = false;
        setResult(1);
        stdoutPending_.clear();
        stderrPending_.clear();
        SetWindowTextW(status_, L"Preparing Python environment...");
        EnableWindow(close_, FALSE);
        EnableWindow(hide_, FALSE);
        win32ui::setChecked(hide_, false);
        showRecovery(false);
        SendMessageW(progress_, PBM_SETSTATE, PBST_NORMAL, 0);
        SetWindowLongPtrW(progress_, GWL_STYLE, GetWindowLongPtrW(progress_, GWL_STYLE) | PBS_MARQUEE);
        std::vector<std::wstring> arguments;
        for (const auto& argument : guiWorkerArguments(options_, configPath_)) {
            arguments.push_back(wide(argument));
        }
        try {
            worker_.start(arguments);
            running_ = true;
            SendMessageW(progress_, PBM_SETMARQUEE, TRUE, 30);
            if (!SetTimer(handle(), workerTimer, 50, nullptr)) {
                processError("Starting the launcher progress timer");
            }
        } catch (const std::exception& error) {
            worker_.stop();
            appendOutput(error.what(), true, true);
            finish(1, L"Unable to start the launcher process.");
        }
    }

    void appendOutput(std::string_view bytes, bool error, bool final = false)
    {
        auto& pending = error ? stderrPending_ : stdoutPending_;
        const auto complete = completeUtf8(pending, bytes, final);
        if (complete.empty()) {
            return;
        }
        std::wstring output = wide(complete);
        if (error) {
            output = L"[stderr] " + output;
        }
        if (logFile_.is_open()) {
            const auto payload = win32ui::utf8(output);
            logFile_.write(payload.data(), static_cast<std::streamsize>(payload.size()));
            logFile_.flush();
        }
        win32ui::appendLog(log_, output);
    }

    void pollWorker()
    {
        try {
            appendOutput(worker_.readStdout(), false);
            appendOutput(worker_.readStderr(), true);
            if (const auto code = worker_.exitCode()) {
                appendOutput(worker_.readStdout(), false, true);
                appendOutput(worker_.readStderr(), true, true);
                worker_.stop();
                finish(*code);
            }
        } catch (const std::exception& error) {
            worker_.stop();
            appendOutput(error.what(), true, true);
            finish(1, L"Unable to read the launcher process output.");
        }
    }

    void finish(DWORD code, const std::wstring& error = {})
    {
        KillTimer(handle(), workerTimer);
        running_ = false;
        const bool cacheCleared = options_.recovery == RecoveryAction::ClearCache && code == 0;
        completedSuccessfully_ = code == 0 && !cacheCleared;
        setResult(code <= static_cast<DWORD>(std::numeric_limits<int>::max()) ? static_cast<int>(code) : 1);
        SendMessageW(progress_, PBM_SETMARQUEE, FALSE, 0);
        SetWindowLongPtrW(progress_, GWL_STYLE, GetWindowLongPtrW(progress_, GWL_STYLE) & ~PBS_MARQUEE);
        SendMessageW(progress_, PBM_SETRANGE32, 0, 100);
        SendMessageW(progress_, PBM_SETPOS, completedSuccessfully_ ? 100 : 0, 0);
        EnableWindow(close_, TRUE);
        if (cacheCleared) {
            setResult(1); // The failed application has not been retried.
            SetWindowTextW(status_, L"Download cache cleared. Choose Retry to run setup again.");
            showRecovery(true);
            SetFocus(retry_);
            return;
        }
        if (completedSuccessfully_) {
            SetWindowTextW(status_, L"Completed successfully");
            EnableWindow(hide_, TRUE);
            win32ui::setChecked(hide_, autoSuppress_);
            if (options_.closeAfterLaunch) {
                // The worker has exited and released the job's kill-on-close policy.
                PostMessageW(handle(), WM_CLOSE, 0, 0);
            }
        } else {
            SendMessageW(progress_, PBM_SETSTATE, PBST_ERROR, 0);
            const auto status = L"Setup failed (exit code " + std::to_wstring(code) + L")";
            SetWindowTextW(status_, status.c_str());
            ConfigLoader::writeGuiPreference(preferencePath_, false);
            showRecovery(true);
            if (!confirmingClose_ && !error.empty()) {
                win32ui::showMessage(handle(), appName_, error, L"Review the setup output for details.", true);
            }
        }
        SetFocus(close_);
    }

    void chooseInterpreter()
    {
        std::filesystem::path initial = configPath_.parent_path();
        if (options_.python.executable) {
            initial = AppPaths::fromUtf8(*options_.python.executable).parent_path();
        }
        const auto selected = win32ui::pickPythonExecutable(handle(), initial);
        if (!selected.empty()) {
            options_.python.executable = AppPaths::toUtf8(selected);
            options_.python.mode = PythonInstallMode::ExistingOnly;
            appendOutput("\nRetrying with Python: " + *options_.python.executable + "\n", false, true);
            startWorker();
        }
    }

    void openLogs()
    {
        auto path = logPath_;
        const auto appLog = preferencePath_.parent_path() / ".pyappexec_app.log";
        std::error_code error;
        if (options_.closeAfterLaunch && std::filesystem::is_regular_file(appLog, error)) {
            HMENU menu = CreatePopupMenu();
            if (!menu) {
                processError("Creating the logs menu");
            }
            AppendMenuW(menu, MF_STRING, 1, L"Setup log");
            AppendMenuW(menu, MF_STRING, 2, L"Application log");
            RECT rect{};
            GetWindowRect(openLogs_, &rect);
            const auto choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_BOTTOMALIGN,
                                               rect.left, rect.top, 0, handle(), nullptr);
            DestroyMenu(menu);
            if (!choice) {
                return;
            }
            if (choice == 2) {
                path = appLog;
            }
        }
        if (!std::filesystem::is_regular_file(path, error) ||
            reinterpret_cast<INT_PTR>(ShellExecuteW(handle(), L"open", path.c_str(), nullptr,
                                                     path.parent_path().c_str(), SW_SHOWNORMAL)) <= 32) {
            win32ui::showMessage(handle(), appName_, L"Unable to open log", path.wstring(), true);
        }
    }

    void recover(RecoveryAction action)
    {
        const bool repair = action == RecoveryAction::RepairEnvironment;
        if (win32ui::confirm(handle(), appName_,
                repair ? L"Repair the Python environment?" : L"Clear cached downloads?",
                repair ? L"Close the application first. This rebuilds its managed virtual environment, "
                         L"reinstalls configured dependencies and retries the launch. Packages you installed "
                         L"manually may need to be installed again."
                       : L"Remove this app's cached downloads and checksums? The next setup may need "
                         L"network access. Installed tools, Python and your virtual environment are kept.")) {
            appendOutput(repair ? "\nRepairing the Python environment and retrying...\n" :
                                  "\nClearing the download cache...\n", false, true);
            startWorker(action);
        }
    }

    void openPythonDownloads()
    {
        if (!pythonDownloadUrl_.starts_with(L"https://") && !pythonDownloadUrl_.starts_with(L"http://")) {
            win32ui::showMessage(handle(), appName_, L"Invalid Python download link", pythonDownloadUrl_, true);
            return;
        }
        const auto result = ShellExecuteW(handle(), L"open", pythonDownloadUrl_.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(result) <= 32) {
            win32ui::showMessage(handle(), appName_, L"Unable to open Python downloads", pythonDownloadUrl_, true);
        }
    }

    void requestClose()
    {
        if (confirmingClose_) {
            return;
        }
        if (running_) {
            confirmingClose_ = true;
            const bool stop = win32ui::confirm(handle(), appName_, L"Stop the launcher?",
                                                L"The setup or Python application is still running.");
            confirmingClose_ = false;
            if (!stop) {
                return;
            }
            if (running_) {
                KillTimer(handle(), workerTimer);
                worker_.stop();
                running_ = false;
                setResult(1);
            }
        }
        if (completedSuccessfully_) {
            ConfigLoader::writeGuiPreference(preferencePath_, win32ui::checked(hide_));
        }
        DestroyWindow(handle());
    }

    LRESULT onMessage(UINT message, WPARAM wParam, LPARAM lParam) override
    {
        if (message == WM_TIMER && wParam == workerTimer && running_) {
            pollWorker();
            return 0;
        }
        if (message == WM_COMMAND) {
            switch (LOWORD(wParam)) {
                case IDOK:
                case IDCANCEL:
                    requestClose();
                    return 0;
                case aboutId:
                    win32ui::showAbout(handle(), L"About PyAppExec",
                        L"PyAppExec prepares Python interpreters, virtual environments and external tools for your application.");
                    return 0;
                case openLogsId:
                    openLogs();
                    return 0;
                case repairId:
                case clearCacheId:
                    if (!running_ && recoveryVisible_) {
                        recover(LOWORD(wParam) == repairId ? RecoveryAction::RepairEnvironment :
                                                            RecoveryAction::ClearCache);
                    }
                    return 0;
                case retryId:
                    if (!running_ && recoveryVisible_) {
                        appendOutput("\nRetrying setup...\n", false, true);
                        startWorker();
                    }
                    return 0;
                case installPythonId:
                    if (!running_ && recoveryVisible_) {
                        options_.python.executable.reset();
                        options_.python.mode = PythonInstallMode::Managed;
                        appendOutput("\nPreparing a managed Python interpreter...\n", false, true);
                        startWorker();
                    }
                    return 0;
                case choosePythonId:
                    if (!running_ && recoveryVisible_) {
                        chooseInterpreter();
                    }
                    return 0;
                case downloadPythonId:
                    openPythonDownloads();
                    return 0;
                default:
                    break;
            }
        }
        if (message == WM_CLOSE) {
            requestClose();
            return 0;
        }
        return Window::onMessage(message, wParam, lParam);
    }

    static constexpr UINT_PTR workerTimer = 1;
    static constexpr int aboutId = 100;
    static constexpr int openLogsId = 105;
    static constexpr int repairId = 106;
    static constexpr int clearCacheId = 107;
    static constexpr int retryId = 101;
    static constexpr int installPythonId = 102;
    static constexpr int choosePythonId = 103;
    static constexpr int downloadPythonId = 104;
    std::filesystem::path configPath_;
    std::filesystem::path preferencePath_;
    std::wstring appName_;
    std::wstring pythonDownloadUrl_;
    bool autoSuppress_;
    CliOptions options_;
    WorkerProcess worker_;
    std::filesystem::path logPath_;
    std::ofstream logFile_;
    std::string stdoutPending_;
    std::string stderrPending_;
    bool running_{false};
    bool completedSuccessfully_{false};
    bool confirmingClose_{false};
    bool recoveryVisible_{false};
    HWND heading_{nullptr};
    HWND status_{nullptr};
    HWND progress_{nullptr};
    HWND details_{nullptr};
    HWND log_{nullptr};
    HWND openLogs_{nullptr};
    HWND repair_{nullptr};
    HWND clearCache_{nullptr};
    HWND retry_{nullptr};
    HWND installPython_{nullptr};
    HWND choosePython_{nullptr};
    HWND downloadPython_{nullptr};
    HWND hide_{nullptr};
    HWND close_{nullptr};
};

} // namespace

int runGuiApplication(int, char**, const CliOptions& options,
                      const std::filesystem::path& configPath,
                      const std::filesystem::path& guiStatePath,
                      const std::string& appDisplayName, const std::string& pythonDownloadUrl,
                      bool autoSuppressAfterSuccess)
{
    return LauncherWindow(options, configPath, guiStatePath, appDisplayName, pythonDownloadUrl,
                          autoSuppressAfterSuccess).run();
}
