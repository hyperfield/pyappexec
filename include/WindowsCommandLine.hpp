#ifndef PYAPPEXEC_WINDOWS_COMMAND_LINE_HPP
#define PYAPPEXEC_WINDOWS_COMMAND_LINE_HPP

#include <string>

namespace WindowsCommandLine {

// Quote an argument for the Windows C runtime command-line parser.
inline std::wstring quoteWindowsArgument(const std::wstring& value)
{
    std::wstring result = L"\"";
    std::size_t slashes = 0;
    for (wchar_t ch : value) {
        if (ch == L'\\') {
            ++slashes;
            continue;
        }
        if (ch == L'"') {
            result.append(slashes * 2 + 1, L'\\');
        } else {
            result.append(slashes, L'\\');
        }
        slashes = 0;
        result.push_back(ch);
    }
    result.append(slashes * 2, L'\\');
    result.push_back(L'"');
    return result;
}

} // namespace WindowsCommandLine

#endif
