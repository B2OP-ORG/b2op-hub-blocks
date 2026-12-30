#pragma once

#include "device/Bytes.h"
#include "device/ProtocolIds.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The hub protocol, version 1: message types, frames and the feature table. The firmware's
// docs/source/hub/protocol.rst is the authority; the web app's version is
// src/device/protocol/.
namespace b2op::device
{

// ── Message types ────────────────────────────────────────────────────────────────────────

// The lists are generated (ProtocolIds.h). The feature table below is indexed by these numbers, so
// a new one is missing in no version by accident: see protocol/Features.cpp.
#define B2OP_ENUMERATOR(name, number, text, since) name = number,
enum class Kind : std::uint8_t
{
    B2OP_KINDS(B2OP_ENUMERATOR)
};
enum class Command : std::uint8_t
{
    B2OP_COMMANDS(B2OP_ENUMERATOR)
};
#undef B2OP_ENUMERATOR

/// Name in the protocol's documentation, or nothing for a number that is no message type.
std::optional<std::string_view> kindName(std::uint8_t kind);
std::optional<std::string_view> commandName(std::uint8_t command);

/// File bytes in one Data frame of an upload. The hub has 2 KiB for a frame.
inline constexpr std::size_t kUploadChunk = 1024;
/// Bytes that may be on their way past the hub's last progress report (one per 4 KiB).
inline constexpr std::size_t kUploadWindow = 4096;
/// What a Data frame has besides file bytes: start byte, length, number, flags, type, offset.
inline constexpr std::size_t kDataFrameOverhead = 1 + 2 + 3 + 4;
/// Below this, uploads without acknowledgement are not worth it.
inline constexpr std::size_t kMinFastUploadChunk = 64;

// ── Frames ───────────────────────────────────────────────────────────────────────────────

/// Up to five bytes, seven bits in each, lowest first.
Bytes encodeVarint(std::uint32_t value);
/// Value and the position after it, or nothing if the data ends too early.
std::optional<std::pair<std::uint32_t, std::size_t>> decodeVarint(ByteView bytes, std::size_t at);

Bytes makeFrame(std::uint8_t kind, std::uint8_t sequence, std::uint8_t flags, ByteView payload = {});
inline Bytes makeFrame(Kind kind, std::uint8_t sequence, std::uint8_t flags, ByteView payload = {})
{
    return makeFrame(static_cast<std::uint8_t>(kind), sequence, flags, payload);
}

struct Frame
{
    std::uint8_t kind = 0;
    std::uint8_t sequence = 0;
    std::uint8_t flags = 0;
    Bytes payload;

    friend bool operator==(const Frame&, const Frame&) = default;
};

/// Finds frames in a stream of bytes, in pieces of any size and with garbage between them:
/// boards with a USB-serial chip also send the text of their boot loader.
class FrameParser
{
  public:
    using Handler = std::function<void(const Frame& frame)>;
    explicit FrameParser(Handler handler) : m_handler(std::move(handler)) {}

    void feed(ByteView bytes);
    /// Forgets a frame that has only partly arrived.
    void reset();
    /// Takes the bytes of a frame whose end does not come for what they are: garbage with a
    /// start byte, perhaps with real frames in it.
    void giveUp();
    bool insideFrame() const { return m_state != State::Idle; }
    /// Counts the start bytes, to tell one frame from the next.
    unsigned started() const { return m_started; }

    /// Four times what a hub sends. A longer frame is garbage that looks like one.
    static constexpr std::uint32_t kMaxPayload = 8 * 1024;

  private:
    enum class State
    {
        Idle,
        Header,
        Payload,
    };
    void feedHeader(std::uint8_t byte);
    void finish();

    Handler m_handler;
    State m_state = State::Idle;
    /// Everything after the start byte, to look through it again if it was no frame.
    Bytes m_header;
    Frame m_frame;
    std::size_t m_missing = 0;
    unsigned m_started = 0;
};

// ── Versions and features ────────────────────────────────────────────────────────────────

struct ProtocolVersion
{
    int major = 0;
    int minor = 0;
    int patch = 0;

    /// The number in HELLO: major, minor, and two bytes for patch. 0 stands for firmware
    /// older than 1.0.0, which did not have it.
    static ProtocolVersion parse(std::uint32_t number);
    std::string toString() const;
    friend auto operator<=>(const ProtocolVersion&, const ProtocolVersion&) = default;
};

inline constexpr int kProtocolMajor = 1;
/// 1.4 is the first that tells the board's features and pins.
inline constexpr int kMinProtocolMinor = 4;

/// What may be used beyond the messages themselves.
enum class Capability
{
    /// Upload data may go as one Bluetooth write without acknowledgement per frame (1.1).
    FastUpload,
    /// Exec understands flags::kEval (1.7).
    ExecEval,
    /// Ls gives a folder in pages; without it the hub cuts the list at 2 KiB (1.8).
    PagedLs,
};

class Features
{
  public:
    /// What a hub with this version has. A newer minor version than this program knows has at
    /// least what the newest known one has.
    static const Features& of(ProtocolVersion version);
    static int newestMinor();

    bool has(Kind kind) const;
    bool has(Command command) const;
    bool has(Capability capability) const;
    /// Unknown numbers are not blocked: the hub may know them.
    bool hasCommand(std::uint8_t command) const;

  private:
    explicit Features(int minor) : m_minor(minor) {}
    int m_minor;
};

} // namespace b2op::device
