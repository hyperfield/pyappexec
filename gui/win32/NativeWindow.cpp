#include "gui/win32/NativeWindow.hpp"
#include "AppMetadata.hpp"

#include <commctrl.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <limits>
#include <memory>
#include <stdexcept>
#include <system_error>

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

namespace win32ui {
namespace {

[[noreturn]] void lastError(const char* operation)
{
    throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), operation);
}

UINT windowDpi(HWND window)
{
    using GetWindowDpi = UINT (WINAPI*)(HWND);
    static const auto getWindowDpi = reinterpret_cast<GetWindowDpi>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    if (window && getWindowDpi) {
        return getWindowDpi(window);
    }
    const HDC dc = GetDC(nullptr);
    const UINT dpi = dc ? static_cast<UINT>(GetDeviceCaps(dc, LOGPIXELSX)) : 96;
    if (dc) {
        ReleaseDC(nullptr, dc);
    }
    return dpi ? dpi : 96;
}

HFONT createFont(UINT dpi, int pointSize, int weight, const wchar_t* family)
{
    return CreateFontW(-MulDiv(pointSize, dpi, 72), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, family);
}

void adjustWindowBounds(RECT& bounds, DWORD style, BOOL menu, DWORD extended, UINT dpi)
{
    using AdjustForDpi = BOOL (WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static const auto adjust = reinterpret_cast<AdjustForDpi>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi"));
    if (adjust) {
        adjust(&bounds, style, menu, extended, dpi);
    } else {
        AdjustWindowRectEx(&bounds, style, menu, extended);
    }
}

struct ReleaseInterface {
    void operator()(IUnknown* object) const
    {
        if (object) {
            object->Release();
        }
    }
};

HRESULT CALLBACK aboutCallback(HWND owner, UINT notification, WPARAM, LPARAM value, LONG_PTR)
{
    if (notification == TDN_HYPERLINK_CLICKED) {
        ShellExecuteW(owner, L"open", reinterpret_cast<const wchar_t*>(value), nullptr, nullptr, SW_SHOWNORMAL);
    }
    return S_OK;
}

} // namespace

std::wstring wide(std::string_view text)
{
    if (text.empty()) {
        return {};
    }
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::length_error("Text is too long to display in a Windows control");
    }
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (length == 0) {
        lastError("Converting UTF-8 text");
    }
    std::wstring result(length, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), length)) {
        lastError("Converting UTF-8 text");
    }
    return result;
}

std::string utf8(std::wstring_view text)
{
    if (text.empty()) {
        return {};
    }
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::length_error("Windows text is too long to convert");
    }
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (length == 0) {
        lastError("Converting Windows text");
    }
    std::string result(length, '\0');
    if (!WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                             result.data(), length, nullptr, nullptr)) {
        lastError("Converting Windows text");
    }
    return result;
}

std::wstring text(HWND control)
{
    const int length = GetWindowTextLengthW(control);
    std::wstring buffer(static_cast<std::size_t>(length) + 1, L'\0');
    buffer.resize(GetWindowTextW(control, buffer.data(), length + 1));
    return buffer;
}

bool checked(HWND control)
{
    return SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

void setChecked(HWND control, bool value)
{
    SendMessageW(control, BM_SETCHECK, value ? BST_CHECKED : BST_UNCHECKED, 0);
}

void appendLog(HWND control, std::wstring_view message)
{
    if (message.empty()) {
        return;
    }
    std::wstring normalized;
    normalized.reserve(message.size());
    for (std::size_t i = 0; i < message.size(); ++i) {
        if (message[i] == L'\n' && (i == 0 || message[i - 1] != L'\r')) {
            normalized += L'\r';
        }
        normalized += message[i];
    }

    SendMessageW(control, WM_SETREDRAW, FALSE, 0);
    SendMessageW(control, EM_SETREADONLY, FALSE, 0);
    SendMessageW(control, EM_SETSEL, GetWindowTextLengthW(control), -1);
    SendMessageW(control, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(normalized.c_str()));

    constexpr LRESULT maxLines = 5000;
    constexpr int maxCharacters = 1000000;
    const auto lines = SendMessageW(control, EM_GETLINECOUNT, 0, 0);
    const int length = GetWindowTextLengthW(control);
    LRESULT remove = length > maxCharacters ? length - maxCharacters : 0;
    if (lines > maxLines) {
        remove = std::max(remove, SendMessageW(control, EM_LINEINDEX, lines - maxLines, 0));
    }
    if (remove > 0) {
        const auto current = text(control);
        if (static_cast<std::size_t>(remove) < current.size() &&
            current[remove] >= 0xdc00 && current[remove] <= 0xdfff) {
            ++remove;
        }
        SendMessageW(control, EM_SETSEL, 0, remove);
        SendMessageW(control, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(L""));
    }
    SendMessageW(control, EM_SETSEL, GetWindowTextLengthW(control), -1);
    SendMessageW(control, EM_SCROLLCARET, 0, 0);
    SendMessageW(control, EM_SETREADONLY, TRUE, 0);
    SendMessageW(control, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(control, nullptr, TRUE);
}

std::filesystem::path executablePath()
{
    std::wstring path(32768, L'\0');
    const DWORD size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!size || size >= path.size()) {
        lastError("Locating the PyAppExec executable");
    }
    path.resize(size);
    return std::filesystem::path(path);
}

std::vector<std::wstring> commandLineArguments()
{
    int count = 0;
    auto arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!arguments) {
        lastError("Reading the command line");
    }
    std::unique_ptr<wchar_t*, decltype(&LocalFree)> guard(arguments, LocalFree);
    std::vector<std::wstring> result;
    result.reserve(count);
    for (int i = 0; i < count; ++i) {
        result.emplace_back(arguments[i]);
    }
    return result;
}

void showMessage(HWND owner, const std::wstring& title, const std::wstring& instruction,
                 const std::wstring& content, bool error)
{
    const auto icon = error ? TD_ERROR_ICON : TD_INFORMATION_ICON;
    if (FAILED(TaskDialog(owner, nullptr, title.c_str(), instruction.c_str(), content.c_str(),
                          TDCBF_OK_BUTTON, icon, nullptr))) {
        const auto message = instruction + L"\n\n" + content;
        MessageBoxW(owner, message.c_str(), title.c_str(), MB_OK | (error ? MB_ICONERROR : MB_ICONINFORMATION));
    }
}

bool confirm(HWND owner, const std::wstring& title, const std::wstring& instruction,
             const std::wstring& content)
{
    TASKDIALOGCONFIG dialog{};
    dialog.cbSize = sizeof(dialog);
    dialog.hwndParent = owner;
    dialog.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION;
    dialog.dwCommonButtons = TDCBF_YES_BUTTON | TDCBF_NO_BUTTON;
    dialog.pszWindowTitle = title.c_str();
    dialog.pszMainIcon = TD_WARNING_ICON;
    dialog.pszMainInstruction = instruction.c_str();
    dialog.pszContent = content.c_str();
    dialog.nDefaultButton = IDNO;
    int button = IDNO;
    if (FAILED(TaskDialogIndirect(&dialog, &button, nullptr, nullptr))) {
        const auto message = instruction + L"\n\n" + content;
        button = MessageBoxW(owner, message.c_str(), title.c_str(), MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
    }
    return button == IDYES;
}

void showAbout(HWND owner, const std::wstring& title, const std::wstring& description)
{
    const auto url = wide(AppMetadata::kGithub);
    const auto content = description + L"\n\nVersion " + wide(AppMetadata::kVersion) +
        L"\nAuthor: " + wide(AppMetadata::kAuthor) + L"\nLicense: " + wide(AppMetadata::kLicense) +
        L"\nYears: " + wide(AppMetadata::kYears) + L"\n\n<a href=\"" + url + L"\">" + url + L"</a>";
    TASKDIALOGCONFIG dialog{};
    dialog.cbSize = sizeof(dialog);
    dialog.hwndParent = owner;
    dialog.dwFlags = TDF_ENABLE_HYPERLINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_USE_HICON_MAIN;
    dialog.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    dialog.pszWindowTitle = title.c_str();
    dialog.pszMainInstruction = title.c_str();
    dialog.pszContent = content.c_str();
    dialog.hMainIcon = LoadIconW(GetModuleHandleW(nullptr), L"IDI_ICON1");
    if (!dialog.hMainIcon) {
        dialog.hMainIcon = LoadIconW(nullptr, IDI_APPLICATION);
    }
    dialog.pfCallback = aboutCallback;
    if (FAILED(TaskDialogIndirect(&dialog, nullptr, nullptr, nullptr))) {
        showMessage(owner, title, title, description + L"\n\n" + wide(AppMetadata::kVersion) + L"\n" + url);
    }
}

namespace {

std::filesystem::path pickPath(HWND owner, const std::filesystem::path& initial, bool folders)
{
    struct Apartment {
        Apartment()
        {
            if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {
                throw std::runtime_error("Unable to initialize the Windows file picker.");
            }
        }
        ~Apartment() { CoUninitialize(); }
    } apartment;

    IFileOpenDialog* raw = nullptr;
    HRESULT result = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&raw));
    if (FAILED(result)) {
        throw std::runtime_error("Unable to open the Windows file picker.");
    }
    std::unique_ptr<IFileOpenDialog, ReleaseInterface> dialog(raw);
    FILEOPENDIALOGOPTIONS options{};
    if (FAILED(dialog->GetOptions(&options)) ||
        FAILED(dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                                  (folders ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST)))) {
        throw std::runtime_error("Unable to configure the Windows file picker.");
    }
    dialog->SetTitle(folders ? L"Select Python project" : L"Choose a Python interpreter");
    if (!folders) {
        const COMDLG_FILTERSPEC filter{L"Python executable (*.exe)", L"*.exe"};
        dialog->SetFileTypes(1, &filter);
    }
    if (!initial.empty()) {
        IShellItem* folder = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
            std::unique_ptr<IShellItem, ReleaseInterface> guard(folder);
            dialog->SetFolder(folder);
        }
    }
    result = dialog->Show(owner);
    if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
        return {};
    }
    if (FAILED(result)) {
        throw std::runtime_error("The Windows file picker could not be opened.");
    }
    IShellItem* selected = nullptr;
    if (FAILED(dialog->GetResult(&selected))) {
        throw std::runtime_error("Unable to read the selected path.");
    }
    std::unique_ptr<IShellItem, ReleaseInterface> item(selected);
    PWSTR name = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &name))) {
        throw std::runtime_error("Unable to resolve the selected path.");
    }
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(name, CoTaskMemFree);
    return std::filesystem::path(name);
}

} // namespace

std::filesystem::path pickFolder(HWND owner, const std::filesystem::path& initial)
{
    return pickPath(owner, initial, true);
}

std::filesystem::path pickPythonExecutable(HWND owner, const std::filesystem::path& initial)
{
    return pickPath(owner, initial, false);
}

Window::~Window()
{
    if (window_) {
        DestroyWindow(window_);
    }
    releaseFonts();
}

int Window::run(const wchar_t* className, const std::wstring& title,
                int width, int height, int minimumWidth, int minimumHeight)
{
    minimumWidth_ = minimumWidth;
    minimumHeight_ = minimumHeight;
    INITCOMMONCONTROLSEX common{sizeof(common), ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS};
    if (!InitCommonControlsEx(&common)) {
        lastError("Initializing Windows controls");
    }
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = instance;
    windowClass.hIcon = LoadIconW(instance, L"IDI_ICON1");
    windowClass.hIconSm = windowClass.hIcon;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    windowClass.lpszClassName = className;
    if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        lastError("Registering a Windows application window");
    }

    dpi_ = windowDpi(nullptr);
    RECT bounds{0, 0, scale(width), scale(height)};
    constexpr DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    constexpr DWORD extended = WS_EX_APPWINDOW | WS_EX_CONTROLPARENT;
    adjustWindowBounds(bounds, style, FALSE, extended, dpi_);
    const HWND created = CreateWindowExW(extended, className, title.c_str(), style,
                                         CW_USEDEFAULT, CW_USEDEFAULT, bounds.right - bounds.left,
                                         bounds.bottom - bounds.top, nullptr, nullptr, instance, this);
    if (!created) {
        return 1;
    }
    ShowWindow(created, SW_SHOWNORMAL);
    UpdateWindow(created);
    onShown();

    MSG message{};
    int status = 0;
    while ((status = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (!IsDialogMessageW(window_, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    if (status == -1) {
        lastError("Reading Windows messages");
    }
    return result_;
}

HWND Window::addControl(const wchar_t* className, const std::wstring& caption, DWORD style,
                        int id, DWORD extendedStyle, Font font)
{
    const HWND control = CreateWindowExW(extendedStyle, className, caption.c_str(),
        WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, window_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    if (!control) {
        lastError("Creating a Windows control");
    }
    controls_.push_back({control, font});
    const HFONT selected = font == Font::Heading ? headingFont_ :
                           font == Font::Monospace ? monospaceFont_ : normalFont_;
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(selected), TRUE);
    return control;
}

int Window::scale(int value) const
{
    return MulDiv(value, dpi_, 96);
}

void Window::place(HWND control, int x, int y, int width, int height) const
{
    MoveWindow(control, scale(x), scale(y), scale(std::max(0, width)), scale(std::max(0, height)), TRUE);
}

void Window::layoutClient()
{
    if (ready_) {
        RECT client{};
        GetClientRect(window_, &client);
        layout(MulDiv(client.right, 96, dpi_), MulDiv(client.bottom, 96, dpi_));
    }
}

void Window::releaseFonts()
{
    if (normalFont_) {
        DeleteObject(normalFont_);
    }
    if (headingFont_) {
        DeleteObject(headingFont_);
    }
    if (monospaceFont_) {
        DeleteObject(monospaceFont_);
    }
}

void Window::updateFonts()
{
    const HFONT oldNormal = normalFont_;
    const HFONT oldHeading = headingFont_;
    const HFONT oldMono = monospaceFont_;

    normalFont_ = createFont(dpi_, 10, FW_NORMAL, L"Segoe UI");
    headingFont_ = createFont(dpi_, 18, FW_SEMIBOLD, L"Segoe UI");
    monospaceFont_ = createFont(dpi_, 10, FW_NORMAL, L"Consolas");
    for (const auto& control : controls_) {
        const HFONT selected = control.font == Font::Heading ? headingFont_ :
                               control.font == Font::Monospace ? monospaceFont_ : normalFont_;
        SendMessageW(control.window, WM_SETFONT, reinterpret_cast<WPARAM>(selected), TRUE);
    }
    if (oldNormal) {
        DeleteObject(oldNormal);
    }
    if (oldHeading) {
        DeleteObject(oldHeading);
    }
    if (oldMono) {
        DeleteObject(oldMono);
    }
}

LRESULT CALLBACK Window::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    Window* self = reinterpret_cast<Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<Window*>(create->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) {
        return DefWindowProcW(window, message, wParam, lParam);
    }
    try {
        return self->dispatch(message, wParam, lParam);
    } catch (const std::exception& error) {
        try {
            showMessage(window, L"PyAppExec", L"An error occurred", wide(error.what()), true);
        } catch (...) {
            MessageBoxW(window, L"An unexpected error occurred.", L"PyAppExec", MB_OK | MB_ICONERROR);
        }
        if (message == WM_CREATE) {
            self->result_ = 1;
            return -1;
        }
        return 0;
    }
}

LRESULT Window::dispatch(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message) {
        case WM_CREATE:
            dpi_ = windowDpi(window_);
            updateFonts();
            createControls();
            ready_ = true;
            layoutClient();
            return 0;
        case WM_SIZE:
            layoutClient();
            return 0;
        case WM_DPICHANGED: {
            dpi_ = HIWORD(wParam);
            updateFonts();
            const auto* suggested = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(window_, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                         suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
            layoutClient();
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);
            RECT bounds{0, 0, scale(minimumWidth_), scale(minimumHeight_)};
            adjustWindowBounds(bounds, WS_OVERLAPPEDWINDOW, GetMenu(window_) != nullptr, WS_EX_APPWINDOW, dpi_);
            limits->ptMinTrackSize.x = bounds.right - bounds.left;
            limits->ptMinTrackSize.y = bounds.bottom - bounds.top;
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            const auto context = reinterpret_cast<HDC>(wParam);
            const auto control = reinterpret_cast<HWND>(lParam);
            SetTextColor(context, GetSysColor(IsWindowEnabled(control) ? COLOR_WINDOWTEXT : COLOR_GRAYTEXT));
            SetBkColor(context, GetSysColor(COLOR_WINDOW));
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
        }
        case WM_SYSCOLORCHANGE:
            InvalidateRect(window_, nullptr, TRUE);
            break;
        case WM_DESTROY:
            PostQuitMessage(result_);
            return 0;
        case WM_NCDESTROY: {
            ready_ = false;
            const auto result = DefWindowProcW(window_, message, wParam, lParam);
            SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
            window_ = nullptr;
            return result;
        }
        default:
            break;
    }
    return onMessage(message, wParam, lParam);
}

LRESULT Window::onMessage(UINT message, WPARAM wParam, LPARAM lParam)
{
    return DefWindowProcW(window_, message, wParam, lParam);
}

} // namespace win32ui
