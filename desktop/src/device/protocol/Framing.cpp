#include "device/Protocol.h"

#include <algorithm>

namespace b2op::device
{

namespace
{

constexpr std::size_t kMaxVarint = 5;
/// Number, flags and type.
constexpr std::size_t kFixedHeader = 3;

} // namespace

Bytes encodeVarint(std::uint32_t value)
{
    Bytes out;
    while (value > 0x7F && out.size() < kMaxVarint - 1)
    {
        out.push_back(static_cast<std::uint8_t>(value | 0x80));
        value >>= 7;
    }
    out.push_back(static_cast<std::uint8_t>(value));
    return out;
}

std::optional<std::pair<std::uint32_t, std::size_t>> decodeVarint(ByteView bytes, std::size_t at)
{
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < kMaxVarint && at + i < bytes.size(); ++i)
    {
        const std::uint8_t byte = bytes[at + i];
        const bool last = i == kMaxVarint - 1; // whatever its highest bit says
        value |= static_cast<std::uint32_t>(last ? byte : byte & 0x7F) << (7 * i);
        if (last || !(byte & 0x80))
            return std::pair{value, at + i + 1};
    }
    return std::nullopt;
}

Bytes makeFrame(std::uint8_t kind, std::uint8_t sequence, std::uint8_t flags, ByteView payload)
{
    Bytes frame{kFrameStart};
    append(frame, encodeVarint(static_cast<std::uint32_t>(payload.size())));
    frame.insert(frame.end(), {sequence, flags, kind});
    append(frame, payload);
    return frame;
}

void FrameParser::reset()
{
    m_state = State::Idle;
    m_header.clear();
    m_frame = {};
    m_missing = 0;
}

void FrameParser::giveUp()
{
    Bytes again = std::move(m_header);
    append(again, m_frame.payload);
    reset();
    feed(again);
}

void FrameParser::feed(ByteView bytes)
{
    std::size_t at = 0;
    while (at < bytes.size())
    {
        switch (m_state)
        {
        case State::Idle: {
            const auto start = std::find(bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.end(), kFrameStart);
            if (start == bytes.end())
                return;
            at = static_cast<std::size_t>(start - bytes.begin()) + 1;
            m_state = State::Header;
            m_header.clear();
            ++m_started;
            break;
        }
        case State::Header:
            feedHeader(bytes[at++]);
            break;
        case State::Payload: {
            const std::size_t count = std::min(m_missing, bytes.size() - at);
            append(m_frame.payload, bytes.subspan(at, count));
            at += count;
            m_missing -= count;
            if (m_missing == 0)
                finish();
            break;
        }
        }
    }
}

void FrameParser::feedHeader(std::uint8_t byte)
{
    m_header.push_back(byte);
    const auto length = decodeVarint(m_header, 0);
    if (!length)
        return;
    const auto [size, fixed] = *length;
    const bool hasFlags = m_header.size() > fixed + 1;
    const bool hasKind = m_header.size() > fixed + 2;
    if (size > kMaxPayload || (hasFlags && (m_header[fixed + 1] & flags::kReserved)) ||
        (hasKind && m_header[fixed + 2] == 0))
    {
        // The start byte was part of something else. The real one may be among the bytes that
        // were taken for a header: a "~" right before a frame gives flags 5 and type 0.
        giveUp();
        return;
    }
    if (m_header.size() < fixed + kFixedHeader)
        return;
    m_frame = {.kind = m_header[fixed + 2], .sequence = m_header[fixed], .flags = m_header[fixed + 1]};
    m_frame.payload.reserve(size);
    m_missing = size;
    m_state = State::Payload;
    if (size == 0)
        finish();
}

void FrameParser::finish()
{
    const Frame frame = std::move(m_frame);
    reset(); // first, because the handler may call reset() too
    m_handler(frame);
}

} // namespace b2op::device
