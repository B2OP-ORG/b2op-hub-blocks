// Plays external programs in tests. Uses nothing of the app, so that a bug there cannot hide
// itself.
//
// With a file "<own path>.fake" next to it, it prints that file from the second line on and
// exits with the number in the first. Otherwise the first argument says what to do.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <string>

#include <nlohmann/json.hpp>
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

// ── A language server that does what the method names say ────────────────────────────────────

using nlohmann::json;

std::optional<json> readMessage()
{
    std::size_t length = 0;
    std::string line;
    while (std::getline(std::cin, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty())
            break;
        if (line.rfind("Content-Length:", 0) == 0)
            length = static_cast<std::size_t>(std::atol(line.c_str() + 15));
    }
    if (!std::cin)
        return std::nullopt;
    std::string body(length, '\0');
    std::cin.read(body.data(), static_cast<std::streamsize>(length));
    if (!std::cin)
        return std::nullopt;
    return json::parse(body, nullptr, false);
}

void writeMessage(const json& message)
{
    const std::string body = message.dump();
    std::cout << "Content-Length: " << body.size() << "\r\n\r\n" << body << std::flush;
}

/// Requests: test/echo (params back), test/later (answered after the next one),
/// test/slow {ms} (answered late, or with an error when cancelled meanwhile), test/crash,
/// test/garbage (broken output, then an answer), test/ask (asks the client and answers with
/// what it said), test/notify (sends test/note first). Argument: milliseconds before it
/// answers "initialize".
int fakeLanguageServer(int slowStart)
{
    std::optional<json> later;
    std::set<json> cancelled;
    while (const std::optional<json> message = readMessage())
    {
        if (message->is_discarded())
            continue;
        const std::string method = message->value("method", "");
        const json id = message->contains("id") ? (*message)["id"] : json();
        const json params = message->value("params", json());
        const auto answer = [&](const json& result) {
            writeMessage({{"jsonrpc", "2.0"}, {"id", id}, {"result", result}});
            if (later && method != "test/later")
            {
                writeMessage(*later);
                later.reset();
            }
        };
        if (method == "initialize")
        {
            sleepFor(slowStart);
            answer({{"capabilities", {{"positionEncoding", "utf-16"}, {"hoverProvider", true}}},
                    {"serverInfo", {{"name", "fake"}, {"version", "1.0"}}}});
        }
        else if (method == "$/cancelRequest")
            cancelled.insert(params["id"]);
        else if (method == "test/echo")
            answer(params);
        else if (method == "test/later")
            later = json{{"jsonrpc", "2.0"}, {"id", id}, {"result", "later"}};
        else if (method == "test/slow")
        {
            sleepFor(params.value("ms", 100));
            // A cancel that came meanwhile is still unread: look at what is waiting.
            writeMessage({{"jsonrpc", "2.0"}, {"id", id}, {"result", "slow"}});
        }
        else if (method == "test/crash")
            std::exit(3);
        else if (method == "test/garbage")
        {
            std::cout << "this is not a header\r\n\r\nContent-Length: 5\r\n\r\nhello" << std::flush;
            answer("after garbage");
        }
        else if (method == "test/ask")
        {
            writeMessage({{"jsonrpc", "2.0"}, {"id", "s1"}, {"method", "workspace/configuration"},
                          {"params", {{"items", {{{"section", "fake"}}}}}}});
            json said;
            while (const std::optional<json> reply = readMessage())
            {
                if (reply->value("id", json()) == "s1")
                {
                    said = (*reply)["result"];
                    break;
                }
            }
            answer(said);
        }
        else if (method == "test/notify")
        {
            writeMessage({{"jsonrpc", "2.0"}, {"method", "test/note"}, {"params", params}});
            answer(nullptr);
        }
        else if (method == "shutdown")
            answer(nullptr);
        else if (method == "exit")
            return 0;
        else if (!id.is_null())
            writeMessage({{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", -32601}, {"message", "unknown"}}}});
    }
    return 0;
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
    // "<own path>.fake.json": a program with several commands, such as esptool. Its first member
    // whose name is one of the arguments says what to print (pieces, with pauses between) and the
    // exit code; "*" is the rest. Every call adds its arguments as a line to "<own path>.args".
    std::filesystem::path commands = ownPath();
    commands += ".fake.json";
    if (std::ifstream file(commands, std::ios::binary); file)
    {
        const std::vector<std::string> all = arguments(argc, argv);
        {
            std::filesystem::path log = ownPath();
            log += ".args";
            std::ofstream out(log, std::ios::app | std::ios::binary);
            for (std::size_t i = 1; i < all.size(); ++i)
                out << (i > 1 ? " " : "") << all[i];
            out << '\n';
        }
        const nlohmann::json script = nlohmann::json::parse(file, nullptr, false);
        for (const bool rest : {false, true})
            for (const auto& [name, answer] : script.items())
            {
                if (rest ? name != "*" : name == "*" || std::find(all.begin() + 1, all.end(), name) == all.end())
                    continue;
                for (const auto& piece : answer.value("output", nlohmann::json::array()))
                {
                    if (piece.is_number())
                        std::this_thread::sleep_for(std::chrono::milliseconds(piece.get<int>()));
                    else
                        std::cout << piece.get<std::string>() << std::flush;
                }
                return answer.value("exit", 0);
            }
        return 0;
    }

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
    if (command == "echo-messages") // <in> <out>: "got " and what came, until the end
    {
#ifdef _WIN32
        const int in = _open_osfhandle(static_cast<intptr_t>(std::stoull(args.at(2))), _O_RDONLY | _O_BINARY);
        const int out = _open_osfhandle(static_cast<intptr_t>(std::stoull(args.at(3))), _O_WRONLY | _O_BINARY);
        const auto readSome = [](int fd, char* b, unsigned n) { return _read(fd, b, n); };
        const auto writeAll = [](int fd, const char* b, unsigned n) { return _write(fd, b, n); };
#else
        const int in = std::atoi(args.at(2).c_str());
        const int out = std::atoi(args.at(3).c_str());
        const auto readSome = [](int fd, char* b, unsigned n) { return static_cast<int>(::read(fd, b, n)); };
        const auto writeAll = [](int fd, const char* b, unsigned n) { return static_cast<int>(::write(fd, b, n)); };
#endif
        std::cout << "ready\n" << std::flush;
        char buffer[4096];
        for (int size; (size = readSome(in, buffer, sizeof buffer)) > 0;)
        {
            const std::string reply = "got " + std::string(buffer, static_cast<std::size_t>(size));
            writeAll(out, reply.data(), static_cast<unsigned>(reply.size()));
        }
        std::cout << "end\n" << std::flush;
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
    if (command == "fake-lsp")
        return fakeLanguageServer(std::atoi(parameter.c_str()));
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
