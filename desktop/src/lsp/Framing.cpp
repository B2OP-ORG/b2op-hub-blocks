#include "lsp/Framing.h"

#include "base/Strings.h"

#include <charconv>
#include <optional>
#include <utility>

namespace b2op::lsp
{

namespace
{

constexpr std::size_t kMaxBody = 256 * 1024 * 1024;

bool equalsIgnoringCase(std::string_view a, std::string_view b)
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
        if (lower(a[i]) != lower(b[i]))
            return false;
    }
    return true;
}

} // namespace

std::string frame(std::string_view body)
{
    std::string result = "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
    result += body;
    return result;
}

void FrameReader::feed(std::string_view bytes)
{
    m_buffer += bytes;
    parse();
}

std::vector<std::string> FrameReader::take()
{
    return std::exchange(m_ready, {});
}

void FrameReader::parse()
{
    while (true)
    {
        if (m_inBody)
        {
            if (m_buffer.size() < m_bodyLength)
                return;
            m_ready.push_back(m_buffer.substr(0, m_bodyLength));
            m_buffer.erase(0, m_bodyLength);
            m_inBody = false;
            continue;
        }
        const std::size_t end = m_buffer.find("\r\n\r\n");
        if (end == std::string::npos)
        {
            // A server that writes plain text by mistake must not make the buffer grow for ever.
            if (m_buffer.size() > 64 * 1024)
            {
                m_buffer.clear();
                ++m_skipped;
            }
            return;
        }
        std::optional<std::size_t> length;
        for (const std::string_view line : base::split(std::string_view(m_buffer).substr(0, end), '\n'))
        {
            const std::size_t colon = line.find(':');
            if (colon == std::string_view::npos)
                continue;
            const std::string_view name = base::trim(line.substr(0, colon));
            const std::string_view value = base::trim(line.substr(colon + 1));
            std::size_t number = 0;
            const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), number);
            // A header with text before it (output that is not a message) still counts: the
            // name is the end of the line's text.
            const bool isLength = equalsIgnoringCase(name, "content-length") ||
                                  (name.size() > 14 && equalsIgnoringCase(name.substr(name.size() - 14), "content-length"));
            if (isLength && ec == std::errc() && ptr == value.data() + value.size() && number <= kMaxBody)
                length = number;
        }
        m_buffer.erase(0, end + 4);
        if (!length)
        {
            ++m_skipped;
            continue;
        }
        m_bodyLength = *length;
        m_inBody = true;
    }
}

} // namespace b2op::lsp
