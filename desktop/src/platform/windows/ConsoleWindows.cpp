#include "app/Console.h"

#include "base/Strings.h"

#include <windows.h>

#include <shellapi.h>

namespace b2op::app
{

namespace
{

bool isUsable(HANDLE handle)
{
    return handle && handle != INVALID_HANDLE_VALUE && GetFileType(handle) != FILE_TYPE_UNKNOWN;
}

/// Our own console handles, used where the program was started without redirection.
void redirect(DWORD which)
{
    if (isUsable(GetStdHandle(which)))
        return;
    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    const HANDLE console = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                       &inheritable, OPEN_EXISTING, 0, nullptr);
    if (console != INVALID_HANDLE_VALUE)
        SetStdHandle(which, console);
}

void print(DWORD which, std::string_view text)
{
    const HANDLE handle = GetStdHandle(which);
    if (!isUsable(handle))
        return;
    DWORD written = 0;
    DWORD mode = 0;
    if (GetConsoleMode(handle, &mode))
    {
        // Independent of the console's code page.
        const std::wstring wide = base::toWide(text);
        WriteConsoleW(handle, wide.data(), static_cast<DWORD>(wide.size()), &written, nullptr);
        return;
    }
    while (!text.empty() && WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &written, nullptr))
        text.remove_prefix(written);
}

} // namespace

std::vector<std::string> programArguments(int, char**)
{
    int count = 0;
    wchar_t** const wide = CommandLineToArgvW(GetCommandLineW(), &count);
    std::vector<std::string> arguments;
    for (int i = 1; wide && i < count; ++i)
        arguments.push_back(base::fromWide(wide[i]));
    LocalFree(wide);
    return arguments;
}

void attachConsole()
{
    if (isUsable(GetStdHandle(STD_OUTPUT_HANDLE)) && isUsable(GetStdHandle(STD_ERROR_HANDLE)))
        return;
    if (!AttachConsole(ATTACH_PARENT_PROCESS))
        return; // started from the desktop
    redirect(STD_OUTPUT_HANDLE);
    redirect(STD_ERROR_HANDLE);
}

void printOut(std::string_view text)
{
    print(STD_OUTPUT_HANDLE, text);
}

void printError(std::string_view text)
{
    print(STD_ERROR_HANDLE, text);
}

void showFatalError(const std::string& title, const std::string& text)
{
    MessageBoxW(nullptr, base::toWide(text).c_str(), base::toWide(title).c_str(), MB_OK | MB_ICONERROR);
}

} // namespace b2op::app
