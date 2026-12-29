#pragma once

#include "device/Bytes.h"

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

// Name and number of every message type and of every hardware command (the first byte of a Cmd
// message). The feature table below is indexed by them, so a new one is missing in no version
// by accident: see protocol/Features.cpp.
#define B2OP_KINDS(X)                                                                                                  \
    X(HelloReq, 0x01, "HELLO_REQ")                                                                                     \
    X(Ping, 0x10, "PING")                                                                                              \
    X(MtuReq, 0x11, "MTU_REQ")                                                                                         \
    X(Run, 0x12, "RUN")                                                                                                \
    X(Stop, 0x13, "STOP")                                                                                              \
    X(Upload, 0x14, "UPLOAD")                                                                                          \
    X(Read, 0x15, "READ")                                                                                              \
    X(Ls, 0x16, "LS")                                                                                                  \
    X(Mv, 0x17, "MV")                                                                                                  \
    X(Cp, 0x18, "CP")                                                                                                  \
    X(Rm, 0x19, "RM")                                                                                                  \
    X(Mkdir, 0x1A, "MKDIR")                                                                                            \
    X(Abort, 0x1B, "ABORT")                                                                                            \
    X(EchoBle, 0x1C, "ECHO_BLE")                                                                                       \
    X(Remote, 0x1D, "REMOTE")                                                                                          \
    X(Trash, 0x1E, "TRASH")                                                                                            \
    X(Hello, 0x20, "HELLO")                                                                                            \
    X(Ok, 0x21, "OK")                                                                                                  \
    X(Err, 0x22, "ERR")                                                                                                \
    X(Ack, 0x23, "ACK")                                                                                                \
    X(Progress, 0x24, "PROGRESS")                                                                                      \
    X(Data, 0x25, "DATA")                                                                                              \
    X(Stdout, 0x30, "STDOUT")                                                                                          \
    X(Stderr, 0x31, "STDERR")                                                                                          \
    X(ProgEnd, 0x32, "PROG_END")                                                                                       \
    X(ProgStart, 0x33, "PROG_START")                                                                                   \
    X(Exec, 0x34, "EXEC")                                                                                              \
    X(Cmd, 0x35, "CMD")                                                                                                \
    X(Net, 0x36, "NET")                                                                                                \
    X(Live, 0x37, "LIVE")

#define B2OP_COMMANDS(X)                                                                                               \
    X(MotorStartPower, 0x01, "MOTOR_START_POWER")                                                                      \
    X(MotorStartSpeed, 0x02, "MOTOR_START_SPEED")                                                                      \
    X(MotorStartSpeedTime, 0x03, "MOTOR_START_SPEED_TIME")                                                             \
    X(MotorStartSpeedDeg, 0x04, "MOTOR_START_SPEED_DEG")                                                               \
    X(MotorGotoAbsPos, 0x05, "MOTOR_GOTO_ABS_POS")                                                                     \
    X(MotorPresetEncoder, 0x06, "MOTOR_PRESET_ENCODER")                                                                \
    X(MotorSetAccTime, 0x07, "MOTOR_SET_ACC_TIME")                                                                     \
    X(MotorSetDecTime, 0x08, "MOTOR_SET_DEC_TIME")                                                                     \
    X(PortSetRgb, 0x09, "PORT_SET_RGB")                                                                                \
    X(PortSetRgbIdx, 0x0A, "PORT_SET_RGB_IDX")                                                                         \
    X(PortSetMode, 0x0B, "PORT_SET_MODE")                                                                              \
    X(PortWriteData, 0x0C, "PORT_WRITE_DATA")                                                                          \
    X(PortGetValue, 0x10, "PORT_GET_VALUE")                                                                            \
    X(PortGetDeviceType, 0x11, "PORT_GET_DEVICE_TYPE")                                                                 \
    X(PortForceDeviceType, 0x12, "PORT_FORCE_DEVICE_TYPE")                                                             \
    X(HubGetBattery, 0x20, "HUB_GET_BATTERY")                                                                          \
    X(HubGetButtons, 0x21, "HUB_GET_BUTTONS")                                                                          \
    X(HubGetOrientation, 0x22, "HUB_GET_ORIENTATION")                                                                  \
    X(HubSetName, 0x23, "HUB_SET_NAME")                                                                                \
    X(GpioWrite, 0x24, "GPIO_WRITE")                                                                                   \
    X(GpioRead, 0x25, "GPIO_READ")                                                                                     \
    X(NeopixelWrite, 0x26, "NEOPIXEL_WRITE")

#define B2OP_ENUMERATOR(name, number, text) name = number,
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

namespace flags
{
/// The hub does not answer.
inline constexpr std::uint8_t kNoAck = 0x01;
/// On USB: a copy of what goes over Bluetooth (EchoBle is on).
inline constexpr std::uint8_t kEcho = 0x02;
/// With kEcho: the copied frame went to the hub.
inline constexpr std::uint8_t kEchoRx = 0x04;
/// Exec of one expression; the answer is its repr().
inline constexpr std::uint8_t kEval = 0x08;
/// Always zero in version 1.
inline constexpr std::uint8_t kReserved = 0xF0;
} // namespace flags

/// Sequence number of what the hub sends on its own.
inline constexpr std::uint8_t kUnsolicited = 0xFF;

/// File bytes in one Data frame of an upload. The hub has 2 KiB for a frame.
inline constexpr std::size_t kUploadChunk = 1024;
/// Bytes that may be on their way past the hub's last progress report (one per 4 KiB).
inline constexpr std::size_t kUploadWindow = 4096;
/// What a Data frame has besides file bytes: start byte, length, number, flags, type, offset.
inline constexpr std::size_t kDataFrameOverhead = 1 + 2 + 3 + 4;
/// Below this, uploads without acknowledgement are not worth it.
inline constexpr std::size_t kMinFastUploadChunk = 64;

// ── Frames ───────────────────────────────────────────────────────────────────────────────

inline constexpr std::uint8_t kFrameStart = 0x7E;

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
