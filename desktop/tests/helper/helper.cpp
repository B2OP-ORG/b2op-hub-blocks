// Plays external programs in tests. Uses nothing of the app, so that a bug there cannot hide
// itself.
//
// With a file "<own path>.fake" next to it, it prints that file from the second line on and
// exits with the number in the first. Otherwise the first argument says what to do.

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>

#include <fcntl.h>
#include <io.h>
#include <shellapi.h>
#else
#include <csignal>
#include <unistd.h>
#endif

namespace
{

#ifdef _WIN32
std::string toUtf8(const std::wstring& wide)
{
    const int size =
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string text(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), text.data(), size, nullptr, nullptr);
    return text;
}

std::vector<std::string> arguments(int, char**)
{
    int count = 0;
    wchar_t** const wide = CommandLineToArgvW(GetCommandLineW(), &count);
    std::vector<std::string> result;
    for (int i = 0; i < count; ++i)
        result.push_back(toUtf8(wide[i]));
    LocalFree(wide);
    return result;
}

std::filesystem::path ownPath()
{
    wchar_t file[4096];
    GetModuleFileNameW(nullptr, file, 4096);
    return file;
}

std::string environmentVariable(const std::string& name)
{
    wchar_t value[4096];
    const std::wstring wide(name.begin(), name.end());
    const DWORD size = GetEnvironmentVariableW(wide.c_str(), value, 4096);
    return size ? toUtf8(std::wstring(value, size)) : "(unset)";
}

void startChild(const std::filesystem::path& program, const std::string& marker)
{
    std::wstring line = L"\"" + program.native() + L"\" touch-later \"";
    const int size = MultiByteToWideChar(CP_UTF8, 0, marker.data(), static_cast<int>(marker.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, marker.data(), static_cast<int>(marker.size()), wide.data(), size);
    line += wide + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION started{};
    if (!CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &started))
        std::exit(99);
}

std::filesystem::path toPath(const std::string& text)
{
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}
#else
std::vector<std::string> arguments(int argc, char** argv)
{
    return {argv, argv + argc};
}

std::filesystem::path ownPath()
{
    return std::filesystem::read_symlink("/proc/self/exe");
}

std::string environmentVariable(const std::string& name)
{
    const char* const value = std::getenv(name.c_str());
    return value ? value : "(unset)";
}

void startChild(const std::filesystem::path& program, const std::string& marker)
{
    const pid_t pid = fork();
    if (pid < 0)
        std::exit(99);
    if (pid == 0)
    {
        execl(program.c_str(), program.c_str(), "touch-later", marker.c_str(), nullptr);
        _exit(99);
    }
}

std::filesystem::path toPath(const std::string& text)
{
    return text;
}
#endif

void sleepFor(int milliseconds)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}

int playFake(std::ifstream& script)
{
    std::string exitCode;
    std::getline(script, exitCode);
    std::cout << std::string(std::istreambuf_iterator<char>(script), {}) << std::flush;
    return std::atoi(exitCode.c_str());
}

} // namespace

int main(int argc, char** argv)
{
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
#endif
    std::filesystem::path scriptFile = ownPath();
    scriptFile += ".fake";
    if (std::ifstream script(scriptFile, std::ios::binary); script)
        return playFake(script);

    const std::vector<std::string> args = arguments(argc, argv);
    const std::string command = args.size() > 1 ? args[1] : "";
    const std::string parameter = args.size() > 2 ? args[2] : "";

    if (command == "exit")
        return std::atoi(parameter.c_str());
    if (command == "echo-arguments")
    {
        for (std::size_t i = 2; i < args.size(); ++i)
            std::cout << '[' << args[i] << "]\n";
        return 0;
    }
    if (command == "echo-input") // until the end of stdin
    {
        char buffer[4096];
        while (const std::size_t size = std::fread(buffer, 1, sizeof buffer, stdin))
            std::fwrite(buffer, 1, size, stdout);
        return 0;
    }
    if (command == "answer-lines")
    {
        std::cout << "ready\n" << std::flush;
        for (std::string line; std::getline(std::cin, line);)
            std::cout << "got " << line << '\n' << std::flush;
        return 0;
    }
    if (command == "flood") // this many bytes on both streams, alternating
    {
        const std::string out(1000, 'o');
        const std::string err(1000, 'e');
        for (int sent = 0; sent < std::atoi(parameter.c_str()); sent += 1000)
        {
            std::fwrite(out.data(), 1, out.size(), stdout);
            std::fwrite(err.data(), 1, err.size(), stderr);
        }
        return 0;
    }
    if (command == "variable")
    {
        std::cout << environmentVariable(parameter);
        return 0;
    }
    if (command == "directory")
    {
        const std::u8string directory = std::filesystem::current_path().u8string();
        std::cout << std::string(directory.begin(), directory.end());
        return 0;
    }
    if (command == "close-input") // then keep running
    {
        std::fclose(stdin);
#ifdef _WIN32
        CloseHandle(GetStdHandle(STD_INPUT_HANDLE));
#endif
        std::cout << "closed" << std::flush;
        sleepFor(60'000);
        return 0;
    }
    if (command == "sleep")
    {
        sleepFor(std::atoi(parameter.c_str()));
        return 0;
    }
    if (command == "parent" || command == "parent-leaves") // its child creates the file later
    {
        startChild(ownPath(), parameter);
        std::cout << "started" << std::flush;
        if (command == "parent")
            sleepFor(60'000);
        return 0;
    }
    if (command == "touch-later")
    {
        sleepFor(1500);
        std::ofstream(toPath(parameter)) << "still here";
        return 0;
    }
#ifndef _WIN32
    if (command == "signal")
    {
        std::raise(std::atoi(parameter.c_str()));
        return 0;
    }
#endif
    std::cerr << "unknown command\n";
    return 98;
}
