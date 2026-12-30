#pragma once

#include "base/Json.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Messages between the app and a live program's Python (src/run/live/py/_host_pipe.py), over
// the process's message pipes: u32 length of the rest, u8 type, u32 request number, u32 length
// of the JSON, the JSON, then raw bytes. All little-endian.
namespace b2op::live
{

enum class MessageType : std::uint8_t
{
    // App → Python
    /// Project folder, entry file, firmware version, ports, the hub's state.
    Start = 1,
    /// What changed on the hub; also button presses, hub messages, remote controls.
    Patch = 2,
    /// The answer to a Call: {ok, value | error}, raw bytes for a binary command.
    Reply = 3,
    /// Asks the program to end (SystemExit at its next hub call or sleep).
    Stop = 4,
    // Python → app
    /// Shims loaded, waiting for Start.
    Ready = 64,
    /// A hub call: {op, arg}; raw bytes for "cmd".
    Call = 65,
    /// The program ended: {ok, error}.
    Done = 66,
};

struct Message
{
    MessageType type = MessageType::Start;
    std::uint32_t number = 0;
    base::Json json;
    std::string raw;
};

std::string encodeMessage(MessageType type, std::uint32_t number, const base::Json& json, std::string_view raw = {});

/// Cuts messages out of a byte stream that arrives in any pieces.
class MessageReader
{
  public:
    /// Adds bytes; complete messages come out of next().
    void feed(std::string_view bytes);
    /// Nothing until a whole message is there. A damaged one sets broken().
    std::optional<Message> next();
    bool broken() const { return m_broken; }

  private:
    std::string m_buffer;
    std::size_t m_read = 0;
    bool m_broken = false;
};

} // namespace b2op::live
