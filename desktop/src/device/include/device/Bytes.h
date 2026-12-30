#pragma once

#include <bit>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Binary data and how numbers are stored in it. The hub protocol sends integers with the
// highest byte first, but floating-point numbers with the lowest byte first.
namespace b2op::device
{

using Bytes = std::vector<std::uint8_t>;
using ByteView = std::span<const std::uint8_t>;

inline ByteView asBytes(std::string_view text)
{
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

inline std::string_view asText(ByteView bytes)
{
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

inline void append(Bytes& out, ByteView bytes)
{
    out.insert(out.end(), bytes.begin(), bytes.end());
}

/// The lowest `size` bytes of `value`, highest first.
inline void appendBig(Bytes& out, std::uint64_t value, int size)
{
    for (int shift = (size - 1) * 8; shift >= 0; shift -= 8)
        out.push_back(static_cast<std::uint8_t>(value >> shift));
}

inline void appendFloat(Bytes& out, float value)
{
    const auto bits = std::bit_cast<std::uint32_t>(value);
    for (int shift = 0; shift < 32; shift += 8)
        out.push_back(static_cast<std::uint8_t>(bits >> shift));
}

// The caller checks that enough bytes are there.

inline std::uint16_t readBig16(ByteView bytes, std::size_t at)
{
    return static_cast<std::uint16_t>(bytes[at] << 8 | bytes[at + 1]);
}

inline std::uint32_t readBig32(ByteView bytes, std::size_t at)
{
    return static_cast<std::uint32_t>(readBig16(bytes, at)) << 16 | readBig16(bytes, at + 2);
}

inline float readFloat(ByteView bytes, std::size_t at)
{
    std::uint32_t bits = 0;
    for (std::size_t i = 0; i < 4; ++i)
        bits |= static_cast<std::uint32_t>(bytes[at + i]) << (8 * i);
    return std::bit_cast<float>(bits);
}

} // namespace b2op::device
