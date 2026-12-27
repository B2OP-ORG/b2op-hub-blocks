#include "live/Bridge.h"

namespace b2op::live
{

namespace
{

void put32(std::string& out, std::uint32_t v)
{
    for (int i = 0; i < 4; ++i)
        out.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
}

std::uint32_t get32(std::string_view in, std::size_t at)
{
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i)
        v |= static_cast<std::uint32_t>(static_cast<unsigned char>(in[at + static_cast<std::size_t>(i)])) << (8 * i);
    return v;
}

/// Larger is a broken stream, not a message.
constexpr std::uint32_t kMaxMessage = 64u << 20;

} // namespace

std::string encodeMessage(MessageType type, std::uint32_t number, const base::Json& json, std::string_view raw)
{
    const std::string text = json.is_null() ? std::string() : json.dump(-1, ' ', false, base::Json::error_handler_t::replace);
    std::string out;
    out.reserve(13 + text.size() + raw.size());
    put32(out, static_cast<std::uint32_t>(9 + text.size() + raw.size()));
    out.push_back(static_cast<char>(type));
    put32(out, number);
    put32(out, static_cast<std::uint32_t>(text.size()));
    out += text;
    out += raw;
    return out;
}

void MessageReader::feed(std::string_view bytes)
{
    // Drop what was read already before it grows.
    if (m_read > 0 && m_read == m_buffer.size())
    {
        m_buffer.clear();
        m_read = 0;
    }
    else if (m_read > (1u << 20))
    {
        m_buffer.erase(0, m_read);
        m_read = 0;
    }
    m_buffer += bytes;
}

std::optional<Message> MessageReader::next()
{
    if (m_broken)
        return std::nullopt;
    const std::string_view rest = std::string_view(m_buffer).substr(m_read);
    if (rest.size() < 4)
        return std::nullopt;
    const std::uint32_t size = get32(rest, 0);
    if (size < 9 || size > kMaxMessage)
    {
        m_broken = true;
        return std::nullopt;
    }
    if (rest.size() < 4 + std::size_t{size})
        return std::nullopt;
    const std::string_view body = rest.substr(4, size);
    Message m;
    m.type = static_cast<MessageType>(static_cast<unsigned char>(body[0]));
    m.number = get32(body, 1);
    const std::uint32_t jsonSize = get32(body, 5);
    if (9 + std::size_t{jsonSize} > body.size())
    {
        m_broken = true;
        return std::nullopt;
    }
    if (jsonSize > 0)
    {
        m.json = base::Json::parse(body.substr(9, jsonSize), nullptr, false);
        if (m.json.is_discarded())
        {
            m_broken = true;
            return std::nullopt;
        }
    }
    m.raw = std::string(body.substr(9 + jsonSize));
    m_read += 4 + size;
    return m;
}

} // namespace b2op::live
