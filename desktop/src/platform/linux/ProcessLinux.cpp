#include "ProcessImpl.h"

#include "base/Log.h"

#include <array>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/eventfd.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <system_error>
#include <thread>
#include <unistd.h>
#include <utility>

namespace b2op::base
{

namespace
{

std::string errorText(int error)
{
    return std::generic_category().message(error);
}

class FileDescriptor
{
  public:
    FileDescriptor() = default;
    explicit FileDescriptor(int fd) : m_fd(fd) {}
    FileDescriptor(FileDescriptor&& other) noexcept : m_fd(std::exchange(other.m_fd, -1)) {}
    FileDescriptor& operator=(FileDescriptor&& other) noexcept
    {
        if (this != &other)
        {
            close();
            m_fd = std::exchange(other.m_fd, -1);
        }
        return *this;
    }
    ~FileDescriptor() { close(); }

    void close()
    {
        if (m_fd >= 0)
            ::close(m_fd);
        m_fd = -1;
    }
    int get() const { return m_fd; }
    explicit operator bool() const { return m_fd >= 0; }

  private:
    int m_fd = -1;
};

struct Pipe
{
    FileDescriptor read;
    FileDescriptor write;

    /// Neither end is inherited by accident. posix_spawn's dup2 makes the copies that are.
    bool open()
    {
        int ends[2];
        if (pipe2(ends, O_CLOEXEC) != 0)
            return false;
        read = FileDescriptor(ends[0]);
        write = FileDescriptor(ends[1]);
        return true;
    }
};

/// A descriptor that becomes readable when the process ends. Not through glibc's wrapper, whose
/// header some versions cannot use from C++.
int openPidFd(pid_t pid)
{
    return static_cast<int>(syscall(SYS_pidfd_open, pid, 0));
}

void setNonBlocking(const FileDescriptor& fd)
{
    fcntl(fd.get(), F_SETFL, fcntl(fd.get(), F_GETFL) | O_NONBLOCK);
}

struct LinuxProcess final : Process::Impl
{
    explicit LinuxProcess(pid_t processId) : pid(processId) {}

    ~LinuxProcess() override
    {
        killAll();
        {
            const std::lock_guard lock(mutex);
            stopping = true;
        }
        wake();
        if (thread.joinable())
            thread.join();
        // Only now: until it is reaped, the zombie reserves the process group's number, so
        // killAll() can never hit an unrelated group.
        while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR)
        {
        }
    }

    void wake() override
    {
        const std::uint64_t one = 1;
        [[maybe_unused]] const ssize_t size = ::write(wakeEvent.get(), &one, sizeof one);
    }

    void killAll() override { killpg(pid, SIGKILL); }

    void moveData();
    void readFrom(Stream stream, FileDescriptor& fd);
    void writeInput();
    void writeMessages();
    void readExitCode();

    const pid_t pid;
    FileDescriptor pidFd;
    FileDescriptor wakeEvent;
    FileDescriptor stdinFd;
    FileDescriptor stdoutFd;
    FileDescriptor stderrFd;
    FileDescriptor messagesInFd;  // ours: the program reads it
    FileDescriptor messagesOutFd; // ours: the program writes it
    std::string writing; // only used by the thread
    std::size_t written = 0;
    std::string writingMessages;
    std::size_t writtenMessages = 0;
    std::thread thread;
};

void LinuxProcess::moveData()
{
    // A write to a program that closed its stdin raises SIGPIPE, which would end the app.
    // Blocked, the write just fails. Blocking the rest leaves signals to the main thread.
    sigset_t all;
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, nullptr);

    while (stdoutFd || stderrFd || pidFd || messagesOutFd)
    {
        {
            const std::lock_guard lock(mutex);
            if (stopping)
                return;
            if (written == writing.size())
            {
                writing = std::exchange(input, {});
                written = 0;
            }
            if (writtenMessages == writingMessages.size())
            {
                writingMessages = std::exchange(messageInput, {});
                writtenMessages = 0;
            }
            if (writing.empty() && closeInput && stdinFd)
            {
                stdinFd.close();
                inputClosed = true;
            }
        }

        // Negative descriptors are skipped. Errors are reported even without any event asked
        // for, which is how a closed stdin is noticed while there is nothing to write.
        std::array<pollfd, 7> polled{{
            {wakeEvent.get(), POLLIN, 0},
            {pidFd.get(), POLLIN, 0},
            {stdoutFd.get(), POLLIN, 0},
            {stderrFd.get(), POLLIN, 0},
            {stdinFd.get(), static_cast<short>(writing.empty() ? 0 : POLLOUT), 0},
            {messagesOutFd.get(), POLLIN, 0},
            {messagesInFd.get(), static_cast<short>(writingMessages.empty() ? 0 : POLLOUT), 0},
        }};
        if (poll(polled.data(), polled.size(), -1) < 0)
        {
            if (errno == EINTR)
                continue;
            log::error("poll: {}", errorText(errno));
            return;
        }
        if (polled[0].revents)
        {
            std::uint64_t count = 0;
            [[maybe_unused]] const ssize_t size = ::read(wakeEvent.get(), &count, sizeof count);
        }
        if (polled[2].revents)
            readFrom(Stream::Output, stdoutFd);
        if (polled[3].revents)
            readFrom(Stream::Error, stderrFd);
        if (polled[4].revents & POLLOUT)
            writeInput();
        else if (polled[4].revents)
        {
            stdinFd.close();
            dropInput();
        }
        if (polled[5].revents)
            readFrom(Stream::Messages, messagesOutFd);
        if (polled[6].revents & POLLOUT)
            writeMessages();
        else if (polled[6].revents)
        {
            messagesInFd.close();
            writingMessages.clear();
            writtenMessages = 0;
            dropMessages();
        }
        if (polled[1].revents)
            readExitCode();
    }
}

void LinuxProcess::readFrom(Stream stream, FileDescriptor& fd)
{
    std::array<char, 64 * 1024> buffer;
    const ssize_t size = ::read(fd.get(), buffer.data(), buffer.size());
    if (size > 0)
    {
        addOutput(stream, {buffer.data(), static_cast<std::size_t>(size)});
    }
    else if (size == 0 || (errno != EAGAIN && errno != EINTR))
    {
        fd.close();
        endOutput(stream);
    }
}

void LinuxProcess::writeInput()
{
    const ssize_t size = ::write(stdinFd.get(), writing.data() + written, writing.size() - written);
    if (size >= 0)
    {
        written += static_cast<std::size_t>(size);
    }
    else if (errno != EAGAIN && errno != EINTR)
    {
        stdinFd.close();
        writing.clear();
        written = 0;
        dropInput();
    }
}

void LinuxProcess::writeMessages()
{
    const ssize_t size = ::write(messagesInFd.get(), writingMessages.data() + writtenMessages, writingMessages.size() - writtenMessages);
    if (size >= 0)
    {
        writtenMessages += static_cast<std::size_t>(size);
    }
    else if (errno != EAGAIN && errno != EINTR)
    {
        messagesInFd.close();
        writingMessages.clear();
        writtenMessages = 0;
        dropMessages();
    }
}

void LinuxProcess::readExitCode()
{
    siginfo_t info{};
    // WNOWAIT leaves the zombie for the destructor.
    if (waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOWAIT | WNOHANG) != 0 || info.si_pid == 0)
        return;
    pidFd.close();
    setExitCode(info.si_code == CLD_EXITED ? info.si_status : 128 + info.si_status);
}

/// posix_spawn's attribute objects, released on every way out.
struct SpawnSettings
{
    SpawnSettings()
    {
        posix_spawn_file_actions_init(&actions);
        posix_spawnattr_init(&attributes);
    }
    ~SpawnSettings()
    {
        posix_spawn_file_actions_destroy(&actions);
        posix_spawnattr_destroy(&attributes);
    }
    SpawnSettings(const SpawnSettings&) = delete;
    SpawnSettings& operator=(const SpawnSettings&) = delete;

    posix_spawn_file_actions_t actions{};
    posix_spawnattr_t attributes{};
};

std::vector<char*> pointers(std::vector<std::string>& texts)
{
    std::vector<char*> result;
    result.reserve(texts.size() + 1);
    for (std::string& text : texts)
        result.push_back(text.data());
    result.push_back(nullptr);
    return result;
}

} // namespace

Result<std::unique_ptr<Process::Impl>> startProcess(ProcessOptions options)
{
    Pipe in;
    Pipe out;
    Pipe err;
    FileDescriptor wakeEvent(eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
    if (!wakeEvent || !in.open() || !out.open() || !err.open())
        return startError(options, errorText(errno));
    setNonBlocking(in.write);
    setNonBlocking(out.read);
    setNonBlocking(err.read);

    // The message pipes become the program's descriptors 3 and 4. Their own copies get numbers
    // above every target first, so no dup2 below overwrites a source still needed.
    Pipe toProgram;
    Pipe fromProgram;
    FileDescriptor theirIn;
    FileDescriptor theirOut;
    if (options.messages)
    {
        if (!toProgram.open() || !fromProgram.open())
            return startError(options, errorText(errno));
        theirIn = FileDescriptor(fcntl(toProgram.read.get(), F_DUPFD_CLOEXEC, 100));
        theirOut = FileDescriptor(fcntl(fromProgram.write.get(), F_DUPFD_CLOEXEC, 100));
        if (!theirIn || !theirOut)
            return startError(options, errorText(errno));
        toProgram.read.close();
        fromProgram.write.close();
        setNonBlocking(toProgram.write);
        setNonBlocking(fromProgram.read);
        for (std::string& argument : options.arguments)
        {
            for (std::size_t at = argument.find(kMessagesInArgument); at != std::string::npos; at = argument.find(kMessagesInArgument))
                argument.replace(at, kMessagesInArgument.size(), "3");
            for (std::size_t at = argument.find(kMessagesOutArgument); at != std::string::npos; at = argument.find(kMessagesOutArgument))
                argument.replace(at, kMessagesOutArgument.size(), "4");
        }
    }

    SpawnSettings settings;
    posix_spawn_file_actions_adddup2(&settings.actions, in.read.get(), STDIN_FILENO);
    posix_spawn_file_actions_adddup2(&settings.actions, out.write.get(), STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&settings.actions, err.write.get(), STDERR_FILENO);
    if (options.messages)
    {
        posix_spawn_file_actions_adddup2(&settings.actions, theirIn.get(), 3);
        posix_spawn_file_actions_adddup2(&settings.actions, theirOut.get(), 4);
    }
    if (!options.workingDirectory.empty())
        posix_spawn_file_actions_addchdir_np(&settings.actions, options.workingDirectory.c_str());

    // Its own process group, so that kill() reaches everything it starts, and default signal
    // handling whatever the app has set up.
    sigset_t none;
    sigemptyset(&none);
    sigset_t defaults;
    sigemptyset(&defaults);
    for (const int signal : {SIGPIPE, SIGINT, SIGQUIT, SIGTERM, SIGHUP, SIGCHLD})
        sigaddset(&defaults, signal);
    posix_spawnattr_setflags(&settings.attributes,
                             POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    posix_spawnattr_setpgroup(&settings.attributes, 0);
    posix_spawnattr_setsigmask(&settings.attributes, &none);
    posix_spawnattr_setsigdefault(&settings.attributes, &defaults);

    // Absolute, because the program is started from the new working directory.
    std::error_code pathError;
    const std::filesystem::path program = std::filesystem::absolute(options.program, pathError);
    if (pathError)
        return startError(options, pathError.message());

    std::vector<std::string> arguments{program.native()};
    arguments.insert(arguments.end(), options.arguments.begin(), options.arguments.end());
    std::vector<std::string> variables;
    for (const auto& [name, value] : options.environment.variables())
        variables.push_back(name + "=" + value);

    pid_t pid = -1;
    const int spawnError = posix_spawn(&pid, program.c_str(), &settings.actions, &settings.attributes,
                                       pointers(arguments).data(), pointers(variables).data());
    if (spawnError != 0)
        return startError(options, errorText(spawnError));

    // From here on the destructor ends the program, whatever goes wrong.
    auto process = std::make_unique<LinuxProcess>(pid);
    process->pidFd = FileDescriptor(openPidFd(pid));
    const int pidFdError = errno;
    process->wakeEvent = std::move(wakeEvent);
    process->stdinFd = std::move(in.write);
    process->stdoutFd = std::move(out.read);
    process->stderrFd = std::move(err.read);
    process->messagesInFd = std::move(toProgram.write);
    process->messagesOutFd = std::move(fromProgram.read);
    if (!options.messages)
    {
        process->messagesClosed = true;
        process->messages.ended = true;
    }
    if (!process->pidFd)
        return startError(options, "pidfd_open: " + errorText(pidFdError));
    process->onActivity = std::move(options.onActivity);
    process->thread = std::thread(&LinuxProcess::moveData, process.get());
    return process;
}

} // namespace b2op::base
