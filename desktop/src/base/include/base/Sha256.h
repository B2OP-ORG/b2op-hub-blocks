#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace b2op::base
{

/// SHA-256 (FIPS 180-4), for content-addressed files such as the original images of a
/// project. Public-domain style implementation of our own.
class Sha256
{
  public:
    Sha256();
    void update(std::string_view bytes);
    std::array<std::uint8_t, 32> finish();

  private:
    void block(const std::uint8_t* data);

    std::array<std::uint32_t, 8> m_state;
    std::array<std::uint8_t, 64> m_buffer{};
    std::size_t m_buffered = 0;
    std::uint64_t m_length = 0;
};

/// Lower-case hexadecimal, 64 characters.
std::string sha256Hex(std::string_view bytes);

} // namespace b2op::base
