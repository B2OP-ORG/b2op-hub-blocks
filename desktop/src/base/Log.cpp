#include "base/Log.h"

#include "AtomicFile.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <system_error>

namespace b2op::base::log
{

namespace
{

struct State
{
    std::mutex mutex;
    Options options;
    std::FILE* file = nullptr;
    std::uintmax_t size = 0;
};

State& state()
{
    // Never destroyed: threads may still log while the program ends.
    static State* instance = new State;
    return *instance;
}

std::string_view levelName(Level level)
{
    switch (level)
    {
    case Level::Debug:
        return "debug";
    case Level::Info:
        return "info";
    case Level::Warning:
        return "warning";
    default:
        return "error";
    }
}

std::string timestamp()
{
    const auto now = std::chrono::system_clock::now();
    const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
    const auto milliseconds =
        std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &seconds);
#else
    localtime_r(&seconds, &local);
#endif
    return fmt::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:03}", local.tm_year + 1900, local.tm_mon + 1,
                       local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec, milliseconds);
}

std::filesystem::path oldFile(const std::filesystem::path& file, int number)
{
    std::filesystem::path result = file;
    result += fmt::format(".{}", number);
    return result;
}

void closeFile(State& s)
{
    if (s.file)
        std::fclose(s.file);
    s.file = nullptr;
}

void openFile(State& s)
{
    std::error_code error;
    std::filesystem::create_directories(s.options.file.parent_path(), error);
    s.file = detail::openFile(s.options.file, "ab");
    const std::uintmax_t size = std::filesystem::file_size(s.options.file, error);
    s.size = error ? 0 : size;
}

void rotate(State& s)
{
    closeFile(s);
    std::error_code ignored;
    if (s.options.oldFiles <= 0)
        std::filesystem::remove(s.options.file, ignored);
    for (int number = s.options.oldFiles; number > 0; --number)
    {
        const std::filesystem::path from = number == 1 ? s.options.file : oldFile(s.options.file, number - 1);
        std::filesystem::rename(from, oldFile(s.options.file, number), ignored);
    }
    openFile(s);
}

} // namespace

void start(Options options)
{
    State& s = state();
    const std::lock_guard lock(s.mutex);
    closeFile(s);
    s.options = std::move(options);
    if (!s.options.file.empty())
        openFile(s);
}

void stop()
{
    State& s = state();
    const std::lock_guard lock(s.mutex);
    closeFile(s);
}

bool enabled(Level level)
{
    State& s = state();
    const std::lock_guard lock(s.mutex);
    return level >= s.options.stderrLevel || (s.file && level >= s.options.fileLevel);
}

void write(Level level, std::string_view message)
{
    const std::string line = fmt::format("{} [{}] {}\n", timestamp(), levelName(level), message);
    State& s = state();
    const std::lock_guard lock(s.mutex);
    if (level >= s.options.stderrLevel)
        std::fwrite(line.data(), 1, line.size(), stderr);
    if (!s.file || level < s.options.fileLevel)
        return;
    if (s.size > 0 && s.size + line.size() > s.options.maxFileSize)
        rotate(s);
    if (!s.file)
        return;
    std::fwrite(line.data(), 1, line.size(), s.file);
    std::fflush(s.file); // the last lines matter most after a crash
    s.size += line.size();
}

} // namespace b2op::base::log
