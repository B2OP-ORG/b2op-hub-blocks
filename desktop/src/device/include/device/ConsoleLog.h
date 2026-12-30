#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace b2op::device
{

enum class ConsoleKind
{
    Output,
    Error,
    /// From this program, not from the hub.
    Info,
    /// What the user typed.
    Input,
};

/// Look of text after an ANSI escape sequence.
struct ConsoleStyle
{
    /// 0 for the normal colour, 1 to 16 for the usual colours of terminals, or
    /// kRgb | 0xRRGGBB.
    std::uint32_t colour = 0;
    std::uint32_t background = 0;
    bool bold = false;

    static constexpr std::uint32_t kRgb = 0xFF000000;
    friend bool operator==(const ConsoleStyle&, const ConsoleStyle&) = default;
};

struct ConsoleLine
{
    struct Span
    {
        /// Position in the text where the style begins.
        std::size_t begin = 0;
        ConsoleStyle style;
        friend bool operator==(const Span&, const Span&) = default;
    };

    /// Counts up and is never used again.
    std::uint64_t number = 0;
    /// Key of the device, or empty.
    std::string device;
    ConsoleKind kind = ConsoleKind::Output;
    std::chrono::system_clock::time_point time;
    /// Without escape sequences and line break.
    std::string text;
    /// Only where the style is not the normal one from the beginning.
    std::vector<Span> spans;
};

/// The text of the console, in lines. Keeps the newest ones.
class ConsoleLog
{
  public:
    /// Adds text, which may end in the middle of a line, a character or an escape sequence:
    /// the next text of the same device and kind goes on there.
    void append(ConsoleKind kind, std::string_view text, const std::string& device = {});
    /// A whole line from this program: "[text]".
    void note(std::string_view text, const std::string& device = {}, bool error = false);
    void clear();

    const std::deque<ConsoleLine>& lines() const { return m_lines; }
    /// Grows with every change.
    std::uint64_t revision() const { return m_revision; }
    /// Bytes of all lines together.
    std::size_t size() const { return m_size; }

    static constexpr std::size_t kMaxLines = 10'000;
    static constexpr std::size_t kMaxBytes = 4 * 1024 * 1024;
    /// A program that never prints a line break gets one.
    static constexpr std::size_t kMaxLineLength = 4096;

  private:
    struct Open
    {
        /// Number of the line that is not finished, or 0.
        std::uint64_t line = 0;
        ConsoleKind kind = ConsoleKind::Output;
        ConsoleStyle style;
        /// Beginning of an escape sequence.
        std::string escape;
        /// A "\r" that may be the first half of a line break.
        bool returned = false;
    };
    ConsoleLine* find(std::uint64_t number);
    ConsoleLine& lineFor(Open& open, const std::string& device);
    void put(Open& open, const std::string& device, std::string_view text);
    void trim();

    std::deque<ConsoleLine> m_lines;
    std::map<std::string, Open> m_open;
    std::uint64_t m_next = 1;
    std::uint64_t m_revision = 0;
    std::size_t m_size = 0;
};

} // namespace b2op::device
