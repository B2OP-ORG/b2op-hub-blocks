#include "device/ConsoleLog.h"

#include "base/Strings.h"

#include <algorithm>
#include <charconv>
#include <optional>
#include <utility>

namespace b2op::device
{

namespace
{

constexpr char kEscape = '\x1B';
/// No sequence is longer; what looks like one is dropped.
constexpr std::size_t kMaxEscape = 64;

/// The colours 16 to 255 of terminals.
std::uint32_t paletteColour(int index)
{
    if (index < 16)
        return static_cast<std::uint32_t>(index + 1);
    const auto rgb = [](int r, int g, int b) {
        return ConsoleStyle::kRgb | static_cast<std::uint32_t>(r << 16 | g << 8 | b);
    };
    if (index >= 232)
    {
        const int grey = 8 + (index - 232) * 10;
        return rgb(grey, grey, grey);
    }
    const auto level = [](int step) { return step == 0 ? 0 : 55 + step * 40; };
    const int cube = index - 16;
    return rgb(level(cube / 36), level(cube / 6 % 6), level(cube % 6));
}

/// The sequence without "ESC [" and "m": "1;31".
void applyStyle(ConsoleStyle& style, std::string_view text)
{
    std::vector<int> codes;
    for (const std::string_view part : base::split(text, ';'))
    {
        int code = 0;
        std::from_chars(part.data(), part.data() + part.size(), code);
        codes.push_back(code);
    }
    for (std::size_t i = 0; i < codes.size(); ++i)
    {
        const int code = codes[i];
        const auto between = [&](int first, int last) { return code >= first && code <= last; };
        if (code == 0)
            style = {};
        else if (code == 1)
            style.bold = true;
        else if (code == 22)
            style.bold = false;
        else if (between(30, 37))
            style.colour = static_cast<std::uint32_t>(code - 30 + 1);
        else if (between(90, 97))
            style.colour = static_cast<std::uint32_t>(code - 90 + 9);
        else if (between(40, 47))
            style.background = static_cast<std::uint32_t>(code - 40 + 1);
        else if (between(100, 107))
            style.background = static_cast<std::uint32_t>(code - 100 + 9);
        else if (code == 39)
            style.colour = 0;
        else if (code == 49)
            style.background = 0;
        else if (code == 38 || code == 48)
        {
            std::uint32_t& target = code == 38 ? style.colour : style.background;
            if (i + 2 < codes.size() && codes[i + 1] == 5)
            {
                target = paletteColour(std::clamp(codes[i + 2], 0, 255));
                i += 2;
            }
            else if (i + 4 < codes.size() && codes[i + 1] == 2)
            {
                target = ConsoleStyle::kRgb;
                for (std::size_t part = 0; part < 3; ++part)
                    target |= static_cast<std::uint32_t>(std::clamp(codes[i + 2 + part], 0, 255)) << (16 - 8 * part);
                i += 4;
            }
            else
            {
                return;
            }
        }
    }
}

/// Length of the escape sequence at the start of the text, or nothing if it has no end yet.
std::optional<std::size_t> escapeLength(std::string_view text)
{
    if (text.size() < 2)
        return std::nullopt;
    if (text[1] != '[')
        return 2;
    for (std::size_t i = 2; i < text.size(); ++i)
    {
        if (text[i] >= '@' && text[i] <= '~')
            return i + 1;
    }
    return std::nullopt;
}

} // namespace

ConsoleLine* ConsoleLog::find(std::uint64_t number)
{
    // Numbers have no gaps.
    if (m_lines.empty() || number < m_lines.front().number || number > m_lines.back().number)
        return nullptr;
    return &m_lines[static_cast<std::size_t>(number - m_lines.front().number)];
}

ConsoleLine& ConsoleLog::lineFor(Open& open, const std::string& device)
{
    if (ConsoleLine* line = find(open.line))
        return *line;
    open.line = m_next++;
    m_lines.push_back(
        {.number = open.line, .device = device, .kind = open.kind, .time = std::chrono::system_clock::now()});
    return m_lines.back();
}

void ConsoleLog::put(Open& open, const std::string& device, std::string_view text)
{
    while (!text.empty())
    {
        ConsoleLine& line = lineFor(open, device);
        const ConsoleStyle current = line.spans.empty() ? ConsoleStyle{} : line.spans.back().style;
        if (current != open.style)
            line.spans.push_back({line.text.size(), open.style});
        std::size_t count = std::min(text.size(), kMaxLineLength - line.text.size());
        if (count < text.size())
        {
            while (count > 0 && (static_cast<unsigned char>(text[count]) & 0xC0) == 0x80)
                --count;
        }
        line.text += text.substr(0, count);
        m_size += count;
        text.remove_prefix(count);
        if (!text.empty())
            open.line = 0;
    }
}

void ConsoleLog::append(ConsoleKind kind, std::string_view text, const std::string& device)
{
    if (text.empty())
        return;
    ++m_revision;
    Open& open = m_open[device];
    if (open.kind != kind)
        open = {.kind = kind};

    std::string joined;
    if (!open.escape.empty())
    {
        joined = std::exchange(open.escape, {}) + std::string(text);
        text = joined;
    }
    while (!text.empty())
    {
        if (open.returned && text[0] != '\n' && text[0] != '\r')
        {
            // Only "\r": the program writes over the line, e.g. to show progress.
            if (ConsoleLine* line = find(open.line))
            {
                m_size -= line->text.size();
                line->text.clear();
                line->spans.clear();
            }
        }
        if (text[0] != '\r')
            open.returned = false;

        const std::size_t special = text.find_first_of("\n\r\x1B");
        put(open, device, text.substr(0, special));
        if (special == std::string_view::npos)
            break;
        text.remove_prefix(special);
        if (text[0] == '\n')
        {
            lineFor(open, device); // an empty line is a line
            open.line = 0;
            text.remove_prefix(1);
        }
        else if (text[0] == '\r')
        {
            open.returned = true;
            text.remove_prefix(1);
        }
        else
        {
            const std::optional<std::size_t> length = escapeLength(text);
            if (!length && text.size() < kMaxEscape)
            {
                open.escape = text;
                break;
            }
            const std::string_view sequence = text.substr(0, length.value_or(1));
            if (sequence.size() > 2 && sequence.ends_with('m'))
                applyStyle(open.style, sequence.substr(2, sequence.size() - 3));
            text.remove_prefix(sequence.size());
        }
    }
    trim();
}

void ConsoleLog::note(std::string_view text, const std::string& device, bool error)
{
    m_open[device].line = 0; // never behind half a line of output
    append(error ? ConsoleKind::Error : ConsoleKind::Info, "[" + std::string(text) + "]\n", device);
}

void ConsoleLog::trim()
{
    while (m_lines.size() > kMaxLines || (m_size > kMaxBytes && m_lines.size() > 1))
    {
        m_size -= m_lines.front().text.size();
        m_lines.pop_front();
    }
}

void ConsoleLog::clear()
{
    m_lines.clear();
    m_open.clear();
    m_size = 0;
    ++m_revision;
}

} // namespace b2op::device
