#include "ProcessImpl.h"

#include "base/ErrorKeys.h"
#include "base/Strings.h"

#include <fmt/format.h>

#include <system_error>
#include <utility>

namespace b2op::base
{

void Process::Impl::notify()
{
    changed.notify_all();
    if (onActivity)
        onActivity();
}

void Process::Impl::addOutput(Stream stream, std::string_view data)
{
    {
        const std::lock_guard lock(mutex);
        output(stream).data += data;
    }
    notify();
}

void Process::Impl::endOutput(Stream stream)
{
    {
        const std::lock_guard lock(mutex);
        output(stream).ended = true;
    }
    notify();
}

void Process::Impl::setExitCode(int code)
{
    {
        const std::lock_guard lock(mutex);
        exitCode = code;
    }
    notify();
}

void Process::Impl::dropInput()
{
    const std::lock_guard lock(mutex);
    inputClosed = true;
    input.clear();
}

void Process::Impl::dropMessages()
{
    const std::lock_guard lock(mutex);
    messagesClosed = true;
    messageInput.clear();
}

std::unexpected<Error> startError(const ProcessOptions& options, const std::string& reason)
{
    const std::string program = pathToUtf8(options.program);
    return fail(errors::kProgramStart, fmt::format("{}: {}", program, reason), {{"program", program}});
}

Process::Process(std::unique_ptr<Impl> impl) : m_impl(std::move(impl)) {}

Process::Process(Process&&) noexcept = default;
Process& Process::operator=(Process&&) noexcept = default;
Process::~Process() = default;

Result<Process> Process::start(ProcessOptions options)
{
    const std::string name = pathToUtf8(options.program);
    if (!options.program.has_parent_path())
    {
        const std::vector<std::filesystem::path> programs = findPrograms(name, options.environment);
        if (programs.empty())
            return fail(errors::kProgramNotFound, fmt::format("{} is not in the PATH", name), {{"program", name}});
        options.program = programs.front();
    }
    else if (!isProgram(options.program))
    {
        return fail(errors::kProgramNotFound, fmt::format("{} is not a program", name), {{"program", name}});
    }
    std::error_code error;
    if (!options.workingDirectory.empty() && !std::filesystem::is_directory(options.workingDirectory, error))
        return startError(options, fmt::format("no directory {}", pathToUtf8(options.workingDirectory)));

    Result<std::unique_ptr<Impl>> impl = startProcess(std::move(options));
    if (!impl)
        return fail(std::move(impl.error()));
    return Process(std::move(*impl));
}

void Process::write(std::string_view data)
{
    {
        const std::lock_guard lock(m_impl->mutex);
        if (m_impl->inputClosed || m_impl->closeInput)
            return;
        m_impl->input += data;
    }
    m_impl->wake();
}

void Process::send(std::string_view data)
{
    {
        const std::lock_guard lock(m_impl->mutex);
        if (m_impl->messagesClosed)
            return;
        m_impl->messageInput += data;
    }
    m_impl->wake();
}

void Process::closeInput()
{
    {
        const std::lock_guard lock(m_impl->mutex);
        m_impl->closeInput = true;
    }
    m_impl->wake();
}

std::string Process::take(Stream stream)
{
    const std::lock_guard lock(m_impl->mutex);
    return std::exchange(m_impl->output(stream).data, {});
}

bool Process::waitForData(Stream stream, std::chrono::milliseconds timeout)
{
    std::unique_lock lock(m_impl->mutex);
    const Impl::Output& output = m_impl->output(stream);
    m_impl->changed.wait_for(lock, timeout, [&] { return !output.data.empty() || output.ended; });
    return !output.data.empty();
}

bool Process::atEnd(Stream stream) const
{
    const std::lock_guard lock(m_impl->mutex);
    const Impl::Output& output = m_impl->output(stream);
    return output.ended && output.data.empty();
}

std::optional<int> Process::exitCode() const
{
    const std::lock_guard lock(m_impl->mutex);
    return m_impl->exitCode;
}

std::optional<int> Process::waitForExit(std::chrono::milliseconds timeout)
{
    std::unique_lock lock(m_impl->mutex);
    m_impl->changed.wait_for(lock, timeout, [&] { return m_impl->exitCode.has_value(); });
    return m_impl->exitCode;
}

void Process::kill()
{
    m_impl->killAll();
}

Result<ProcessOutput> runProcess(ProcessOptions options, std::chrono::milliseconds timeout, std::string_view input,
                                 std::stop_token stop)
{
    const std::string name = pathToUtf8(options.program);
    Result<Process> process = Process::start(std::move(options));
    if (!process)
        return fail(std::move(process.error()));
    process->write(input);
    process->closeInput();

    const std::stop_callback onStop(stop, [&] { process->kill(); });
    const std::optional<int> exitCode = process->waitForExit(timeout);
    if (stop.stop_requested())
        return fail(errors::kProgramTimeout, name + " was stopped", {{"program", name}});
    if (!exitCode)
    {
        return fail(errors::kProgramTimeout, fmt::format("{} did not end within {} ms", name, timeout.count()),
                    {{"program", name}});
    }

    ProcessOutput result;
    result.exitCode = *exitCode;
    // The rest is already in the pipes. A program left in the background may keep them open,
    // so do not insist on the end of the stream.
    constexpr std::chrono::milliseconds patience{500};
    const auto collect = [&](Process::Stream stream, std::string& target) {
        while (!process->atEnd(stream) && process->waitForData(stream, patience))
            target += process->take(stream);
    };
    collect(Process::Stream::Output, result.output);
    collect(Process::Stream::Error, result.error);
    return result;
}

std::vector<std::filesystem::path> findPrograms(std::string_view name, const Environment& environment)
{
#ifdef _WIN32
    constexpr char separator = ';';
#else
    constexpr char separator = ':';
#endif
    std::filesystem::path file = pathFromUtf8(name);
#ifdef _WIN32
    if (file.extension() != L".exe") // "python3.12" has no extension, whatever path says
        file += L".exe";
#endif
    std::vector<std::filesystem::path> found;
    const std::string path = environment.get("PATH").value_or("");
    for (const std::string_view entry : split(path, separator))
    {
        const std::filesystem::path directory = pathFromUtf8(entry);
        if (!directory.is_absolute())
            continue;
        if (std::filesystem::path program = directory / file; isProgram(program))
            found.push_back(std::move(program));
    }
    return found;
}

} // namespace b2op::base
