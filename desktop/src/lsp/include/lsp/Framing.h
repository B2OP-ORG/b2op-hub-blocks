#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// The base protocol: messages with a "Content-Length" header.
namespace b2op::lsp
{

/// Header plus body.
std::string frame(std::string_view body);

/// Cuts a byte stream into message bodies.
class FrameReader
{
  public:
    /// Bytes as they arrived. Whole bodies come out of take().
    void feed(std::string_view bytes);
    std::vector<std::string> take();
    /// Header blocks that made no sense and were skipped, since the start.
    std::size_t skipped() const { return m_skipped; }

  private:
    void parse();

    std::string m_buffer;
    std::size_t m_bodyLength = 0;
    bool m_inBody = false;
    std::vector<std::string> m_ready;
    std::size_t m_skipped = 0;
};

} // namespace b2op::lsp
