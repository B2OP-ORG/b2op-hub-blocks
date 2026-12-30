#pragma once

#include "base/Process.h"

#include <condition_variable>
#include <mutex>
#include <string>

namespace b2op::base
{

/// State shared between the Process object and the thread that moves its data. The system's
/// part derives from this; its destructor ends the program and joins the thread.
struct Process::Impl
{
    using Stream = Process::Stream;

    struct Output
    {
        std::string data;
        bool ended = false;
    };

    virtual ~Impl() = default;

    /// Makes the thread look at `input`, `closeInput` and `stopping` again.
    virtual void wake() = 0;
    virtual void killAll() = 0;

    Output& output(Stream stream) { return stream == Stream::Output ? out : stream == Stream::Error ? err : messages; }

    // For the thread: each changes the state, wakes waiting threads and reports activity.
    void addOutput(Stream stream, std::string_view data);
    void endOutput(Stream stream);
    void setExitCode(int code);
    void dropInput();
    void dropMessages();

    mutable std::mutex mutex;
    std::condition_variable changed;
    std::string input;
    bool closeInput = false;
    bool inputClosed = false;
    bool stopping = false;
    Output out;
    Output err;
    Output messages;
    /// For the message pipe; never closed before the end.
    std::string messageInput;
    bool messagesClosed = false;
    std::optional<int> exitCode;
    std::function<void()> onActivity;

  private:
    void notify();
};

/// Starts options.program, which is a path to an existing program here.
Result<std::unique_ptr<Process::Impl>> startProcess(ProcessOptions options);

/// Error for a program that exists but did not start.
std::unexpected<Error> startError(const ProcessOptions& options, const std::string& reason);

} // namespace b2op::base
