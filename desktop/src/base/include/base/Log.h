#pragma once

#include <fmt/format.h>

#include <cstdint>
#include <filesystem>
#include <string_view>
#include <utility>

// Log to stderr and to a file. Usable from every thread, also before start().
//
// Project contents and device names are private: log them at debug level only, which the
// file does not record by default.
namespace b2op::base::log
{

enum class Level
{
    Debug,
    Info,
    Warning,
    Error,
    Off,
};

struct Options
{
    /// Empty for no log file.
    std::filesystem::path file;
    Level fileLevel = Level::Info;
    Level stderrLevel = Level::Warning;
    /// A full file is renamed to "<name>.1", the one before to "<name>.2", …
    std::uintmax_t maxFileSize = 1024 * 1024;
    int oldFiles = 2;
};

void start(Options options);
/// Closes the file; later messages go to stderr only.
void stop();

bool enabled(Level level);
void write(Level level, std::string_view message);

template <class... Args>
void debug(fmt::format_string<Args...> format, Args&&... args)
{
    if (enabled(Level::Debug))
        write(Level::Debug, fmt::format(format, std::forward<Args>(args)...));
}

template <class... Args>
void info(fmt::format_string<Args...> format, Args&&... args)
{
    if (enabled(Level::Info))
        write(Level::Info, fmt::format(format, std::forward<Args>(args)...));
}

template <class... Args>
void warning(fmt::format_string<Args...> format, Args&&... args)
{
    if (enabled(Level::Warning))
        write(Level::Warning, fmt::format(format, std::forward<Args>(args)...));
}

template <class... Args>
void error(fmt::format_string<Args...> format, Args&&... args)
{
    if (enabled(Level::Error))
        write(Level::Error, fmt::format(format, std::forward<Args>(args)...));
}

} // namespace b2op::base::log
