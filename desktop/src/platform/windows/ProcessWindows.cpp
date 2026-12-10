#include "ProcessImpl.h"

#include "CommandLine.h"
#include "base/Log.h"
#include "base/Strings.h"

#include <windows.h>

#include <fmt/format.h>

#include <array>
#include <atomic>
#include <memory>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace b2op::base
{

namespace
{

std::string errorText(DWORD error)
{
    return std::system_category().message(static_cast<int>(error));
}

class Handle
{
  public:
    Handle() = default;
    explicit Handle(HANDLE handle) : m_handle(handle == INVALID_HANDLE_VALUE ? nullptr : handle) {}
    Handle(Handle&& other) noexcept : m_handle(std::exchange(other.m_handle, nullptr)) {}
    Handle& operator=(Handle&& other) noexcept
    {
        if (this != &other)
        {
            close();
            m_handle = std::exchange(other.m_handle, nullptr);
        }
        return *this;
    }
    ~Handle() { close(); }

    void close()
    {
        if (m_handle)
            CloseHandle(m_handle);
        m_handle = nullptr;
    }
    HANDLE get() const { return m_handle; }
    explicit operator bool() const { return m_handle != nullptr; }

  private:
    HANDLE m_handle = nullptr;
};

/// Our end is asynchronous, which anonymous pipes do not offer; the program's end is an
/// ordinary one.
struct Pipe
{
    Handle ours;
    Handle theirs;

    bool open(bool weRead)
    {
        static std::atomic<unsigned> counter = 0;
        const std::wstring name =
            toWide(fmt::format(R"(\\.\pipe\b2op-hub-editor-{}-{})", GetCurrentProcessId(), counter++));
        ours = Handle(CreateNamedPipeW(name.c_str(),
                                       (weRead ? PIPE_ACCESS_INBOUND : PIPE_ACCESS_OUTBOUND) | FILE_FLAG_OVERLAPPED |
                                           FILE_FLAG_FIRST_PIPE_INSTANCE,
                                       PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                       64 * 1024, 64 * 1024, 0, nullptr));
        if (!ours)
            return false;
        SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        theirs = Handle(CreateFileW(name.c_str(), weRead ? GENERIC_WRITE : GENERIC_READ, 0, &inheritable, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr));
        return static_cast<bool>(theirs);
    }
};

/// One direction of data with at most one operation under way.
struct Channel
{
    Handle pipe;
    Handle event{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    OVERLAPPED operation{};
    bool pending = false;

    void prepare()
    {
        operation = {};
        operation.hEvent = event.get();
        ResetEvent(event.get());
    }
    void cancel()
    {
        if (!pending)
            return;
        // The system writes to our memory until the operation has really ended.
        CancelIoEx(pipe.get(), &operation);
        DWORD size = 0;
        GetOverlappedResult(pipe.get(), &operation, &size, TRUE);
        pending = false;
    }
};

struct WindowsProcess final : Process::Impl
{
    ~WindowsProcess() override
    {
        killAll();
        {
            const std::lock_guard lock(mutex);
            stopping = true;
        }
        wake();
        if (thread.joinable())
            thread.join();
    }

    void wake() override { SetEvent(wakeEvent.get()); }
    void killAll() override { TerminateJobObject(job.get(), 1); }

    void moveData();
    void startRead(Stream stream);
    void finishRead(Stream stream);
    void startWrite();
    void finishWrite();

    struct Reader : Channel
    {
        std::vector<char> buffer = std::vector<char>(64 * 1024);
    };
    Reader& reader(Stream stream) { return stream == Stream::Output ? stdoutReader : stderrReader; }

    Handle job;
    Handle process;
    Handle wakeEvent{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    Channel stdinWriter;
    Reader stdoutReader;
    Reader stderrReader;
    std::string writing; // only used by the thread
    std::size_t written = 0;
    std::thread thread;
};

void WindowsProcess::moveData()
{
    startRead(Stream::Output);
    startRead(Stream::Error);
    bool running = true;
    while (running || stdoutReader.pipe || stderrReader.pipe)
    {
        {
            const std::lock_guard lock(mutex);
            if (stopping)
                break;
            if (!stdinWriter.pending && written == writing.size())
            {
                writing = std::exchange(input, {});
                written = 0;
                if (writing.empty() && closeInput && stdinWriter.pipe)
                {
                    stdinWriter.pipe.close();
                    inputClosed = true;
                }
            }
        }
        if (stdinWriter.pipe && !stdinWriter.pending && written < writing.size())
        {
            startWrite();
            continue; // it may have finished at once
        }

        std::array<HANDLE, 5> handles{wakeEvent.get()};
        DWORD count = 1;
        for (const Channel* channel :
             {static_cast<const Channel*>(&stdoutReader), static_cast<const Channel*>(&stderrReader),
              static_cast<const Channel*>(&stdinWriter)})
        {
            if (channel->pending)
                handles[count++] = channel->event.get();
        }
        if (running)
            handles[count++] = process.get();
        const DWORD ready = WaitForMultipleObjects(count, handles.data(), FALSE, INFINITE);
        if (ready == WAIT_FAILED)
        {
            log::error("WaitForMultipleObjects: {}", errorText(GetLastError()));
            break;
        }
        const HANDLE signaled = handles[ready - WAIT_OBJECT_0];
        if (signaled == stdoutReader.event.get())
            finishRead(Stream::Output);
        else if (signaled == stderrReader.event.get())
            finishRead(Stream::Error);
        else if (signaled == stdinWriter.event.get())
            finishWrite();
        else if (signaled == process.get())
        {
            running = false;
            DWORD code = 0;
            GetExitCodeProcess(process.get(), &code);
            setExitCode(static_cast<int>(code));
        }
    }
    stdoutReader.cancel();
    stderrReader.cancel();
    stdinWriter.cancel();
}

void WindowsProcess::startRead(Stream stream)
{
    Reader& r = reader(stream);
    r.prepare();
    // Also when it finishes at once, the event is set and the result is fetched there.
    if (ReadFile(r.pipe.get(), r.buffer.data(), static_cast<DWORD>(r.buffer.size()), nullptr, &r.operation) ||
        GetLastError() == ERROR_IO_PENDING)
    {
        r.pending = true;
        return;
    }
    r.pipe.close(); // ERROR_BROKEN_PIPE: closed by the program
    endOutput(stream);
}

void WindowsProcess::finishRead(Stream stream)
{
    Reader& r = reader(stream);
    DWORD size = 0;
    const BOOL success = GetOverlappedResult(r.pipe.get(), &r.operation, &size, TRUE);
    r.pending = false;
    if (!success)
    {
        r.pipe.close();
        endOutput(stream);
        return;
    }
    if (size > 0)
        addOutput(stream, {r.buffer.data(), size});
    startRead(stream);
}

void WindowsProcess::startWrite()
{
    stdinWriter.prepare();
    const DWORD size = static_cast<DWORD>(std::min<std::size_t>(writing.size() - written, 64 * 1024));
    if (WriteFile(stdinWriter.pipe.get(), writing.data() + written, size, nullptr, &stdinWriter.operation) ||
        GetLastError() == ERROR_IO_PENDING)
    {
        stdinWriter.pending = true;
        return;
    }
    stdinWriter.pipe.close();
    writing.clear();
    written = 0;
    dropInput();
}

void WindowsProcess::finishWrite()
{
    DWORD size = 0;
    const BOOL success = GetOverlappedResult(stdinWriter.pipe.get(), &stdinWriter.operation, &size, TRUE);
    stdinWriter.pending = false;
    if (success)
    {
        written += size;
        return;
    }
    stdinWriter.pipe.close();
    writing.clear();
    written = 0;
    dropInput();
}

/// Restricts inheritance to the three pipe ends. Without it, a program started at the same
/// moment by another thread would keep our pipes open.
class InheritedHandles
{
  public:
    bool set(std::array<HANDLE, 3> handles)
    {
        m_handles = handles;
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        m_memory.resize(size);
        auto* const list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(m_memory.data());
        if (!InitializeProcThreadAttributeList(list, 1, 0, &size))
            return false;
        m_list = list;
        return UpdateProcThreadAttribute(m_list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, m_handles.data(),
                                         sizeof(HANDLE) * m_handles.size(), nullptr, nullptr);
    }
    ~InheritedHandles()
    {
        if (m_list)
            DeleteProcThreadAttributeList(m_list);
    }
    LPPROC_THREAD_ATTRIBUTE_LIST list() const { return m_list; }

  private:
    std::array<HANDLE, 3> m_handles{};
    std::vector<std::byte> m_memory;
    LPPROC_THREAD_ATTRIBUTE_LIST m_list = nullptr;
};

} // namespace

Result<std::unique_ptr<Process::Impl>> startProcess(ProcessOptions options)
{
    const auto lastError = [&] { return startError(options, errorText(GetLastError())); };

    Pipe in;
    Pipe out;
    Pipe err;
    if (!in.open(false) || !out.open(true) || !err.open(true))
        return lastError();

    auto impl = std::make_unique<WindowsProcess>();
    // Closing the job ends all programs in it, also when the app itself crashes.
    impl->job = Handle(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!impl->job ||
        !SetInformationJobObject(impl->job.get(), JobObjectExtendedLimitInformation, &limits, sizeof limits))
        return lastError();

    InheritedHandles inherited;
    if (!inherited.set({in.theirs.get(), out.theirs.get(), err.theirs.get()}))
        return lastError();

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof startup;
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = in.theirs.get();
    startup.StartupInfo.hStdOutput = out.theirs.get();
    startup.StartupInfo.hStdError = err.theirs.get();
    startup.lpAttributeList = inherited.list();

    std::error_code pathError;
    const std::filesystem::path program = std::filesystem::absolute(options.program, pathError);
    if (pathError)
        return startError(options, pathError.message());
    std::wstring commandLine = toWide(windowsCommandLine(pathToUtf8(program), options.arguments));
    // Environment sorts by name without regard to case, as the block must be.
    std::wstring variables;
    for (const auto& [name, value] : options.environment.variables())
    {
        variables += toWide(name + "=" + value);
        variables += L'\0';
    }
    variables += L'\0';

    PROCESS_INFORMATION started{};
    if (!CreateProcessW(program.c_str(), commandLine.data(), nullptr, nullptr, TRUE,
                        CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
                        variables.data(), options.workingDirectory.empty() ? nullptr : options.workingDirectory.c_str(),
                        &startup.StartupInfo, &started))
        return lastError();
    impl->process = Handle(started.hProcess);
    const Handle mainThread(started.hThread);
    // Suspended until it is in the job, so that it cannot start anything outside.
    if (!AssignProcessToJobObject(impl->job.get(), impl->process.get()))
    {
        const std::string reason = errorText(GetLastError());
        TerminateProcess(impl->process.get(), 1);
        return startError(options, reason);
    }
    ResumeThread(mainThread.get());

    impl->stdinWriter.pipe = std::move(in.ours);
    impl->stdoutReader.pipe = std::move(out.ours);
    impl->stderrReader.pipe = std::move(err.ours);
    impl->onActivity = std::move(options.onActivity);
    impl->thread = std::thread(&WindowsProcess::moveData, impl.get());
    return impl;
}

} // namespace b2op::base
