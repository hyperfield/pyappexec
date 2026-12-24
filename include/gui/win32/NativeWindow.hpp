#ifndef PYAPPEXEC_NATIVE_WINDOW_HPP
#define PYAPPEXEC_NATIVE_WINDOW_HPP

#include <windows.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace win32ui {

std::wstring wide(std::string_view text);
std::string utf8(std::wstring_view text);
std::wstring text(HWND control);
bool checked(HWND control);
void setChecked(HWND control, bool value);
void appendLog(HWND control, std::wstring_view message);
std::filesystem::path executablePath();
std::vector<std::wstring> commandLineArguments();

void showMessage(HWND owner, const std::wstring& title, const std::wstring& instruction,
                 const std::wstring& content, bool error = false);
bool confirm(HWND owner, const std::wstring& title, const std::wstring& instruction,
             const std::wstring& content);
void showAbout(HWND owner, const std::wstring& title, const std::wstring& description);
std::filesystem::path pickFolder(HWND owner, const std::filesystem::path& initial);
std::filesystem::path pickPythonExecutable(HWND owner, const std::filesystem::path& initial);

class Window {
public:
    Window() = default;
    virtual ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;
    int run(const wchar_t* className, const std::wstring& title,
            int width, int height, int minimumWidth, int minimumHeight);

protected:
    enum class Font { Normal, Heading, Monospace };

    HWND handle() const { return window_; }
    HWND addControl(const wchar_t* className, const std::wstring& caption,
                    DWORD style, int id = 0, DWORD extendedStyle = 0, Font font = Font::Normal);
    void place(HWND control, int x, int y, int width, int height) const;
    void layoutClient();
    void setResult(int result) { result_ = result; }

    virtual void createControls() = 0;
    virtual void layout(int width, int height) = 0;
    virtual void onShown() {}
    virtual LRESULT onMessage(UINT message, WPARAM wParam, LPARAM lParam);

private:
    struct Control {
        HWND window;
        Font font;
    };

    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT dispatch(UINT message, WPARAM wParam, LPARAM lParam);
    int scale(int value) const;
    void updateFonts();
    void releaseFonts();

    HWND window_{nullptr};
    HFONT normalFont_{nullptr};
    HFONT headingFont_{nullptr};
    HFONT monospaceFont_{nullptr};
    std::vector<Control> controls_;
    UINT dpi_{96};
    int minimumWidth_{0};
    int minimumHeight_{0};
    int result_{1};
    bool ready_{false};
};

} // namespace win32ui

#endif
