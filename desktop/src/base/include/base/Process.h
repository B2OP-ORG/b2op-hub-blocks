#pragma once

#include "base/Environment.h"
#include "base/Result.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace b2op::base
{

/// In ProcessOptions::arguments with `messages`: replaced by the program's end of the message
/// pipe it reads from and of the one it writes to (descriptor 3 and 4 on Linux, handle numbers on
/// Windows), also inside a longer argument.
inline constexpr std::string_view kMessagesInArgument = "{messages-in}";
inline constexpr std::string_view kMessagesOutArgument = "{messages-out}";

struct ProcessOptions
{
    /// A path, or just a name to look up in the PATH of `environment`.
    std::filesystem::path program;
    /// Passed exactly as given. There is no shell that would interpret them.
    std::vector<std::string> arguments;
    /// Empty for the current directory.
    std::filesystem::path workingDirectory;
    Environment environment = Environment::forExternalPrograms();
    /// Called from an internal thread when output arrived, an output ended or the program
    /// ended. Post to the MainQueue from here; do not destroy the Process.
    std::function<void()> onActivity;
    /// Two more pipes besides stdin, stdout and stderr, for messages between the app and the
    /// program: send() and Stream::Messages. See kMessagesInArgument.
    bool messages = false;
};

/// A running program with separate pipes for stdin, stdout and stderr.
///
/// An internal thread moves the data, so no function here blocks unless it takes a timeout,
/// and a program that writes a lot never stalls because nobody reads. Destroying the object
/// ends the program together with all programs it started.
class Process
{
  public:
    enum class Stream
    {
        Output,
        Error,
        /// What the program writes to its message pipe (ProcessOptions::messages).
        Messages,
    };

    static Result<Process> start(ProcessOptions options);

    Process(Process&&) noexcept;
    Process& operator=(Process&&) noexcept;
    ~Process();

    /// Queues data for the program's stdin. Ignored once the program closed it.
    void write(std::string_view data);
    /// Closes stdin after everything queued has been written.
    void closeInput();
    /// Queues data for the program's message pipe (ProcessOptions::messages). Ignored once the
    /// program closed it.
    void send(std::string_view data);

    /// Everything received since the last call.
    std::string take(Stream stream);
    /// Waits until take() has something to return. False after the timeout or at the end.
    bool waitForData(Stream stream, std::chrono::milliseconds timeout);
    /// The stream was closed and everything has been taken.
    bool atEnd(Stream stream) const;

    /// Exit code, or nothing while the program runs. On Linux a program ended by a signal has
    /// 128 + signal number, as in a shell. Output may still arrive after the end.
    std::optional<int> exitCode() const;
    std::optional<int> waitForExit(std::chrono::milliseconds timeout);

    /// Ends the program and everything it started, without asking.
    void kill();

    struct Impl;

  private:
    explicit Process(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m_impl;
};

struct ProcessOutput
{
    int exitCode = 0;
    std::string output;
    std::string error;
};

/// Runs a program to its end and collects what it wrote. Blocks, so not for the main thread.
/// After the timeout, or when a stop is requested, the program is ended and the result is an
/// error.
Result<ProcessOutput> runProcess(ProcessOptions options, std::chrono::milliseconds timeout, std::string_view input = {},
                                 std::stop_token stop = {});

/// All programs of this name in the PATH of `environment`, best first. On Windows ".exe" is
/// added to names without an extension. Relative PATH entries are ignored.
std::vector<std::filesystem::path> findPrograms(std::string_view name, const Environment& environment);

/// Whether the file exists and may be started directly.
bool isProgram(const std::filesystem::path& file);

} // namespace b2op::base
