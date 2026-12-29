#pragma once

#include "device/Board.h"
#include "device/Bytes.h"
#include "device/Protocol.h"
#include "device/Remote.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// What is inside the frames. Ported from payloads.ts, live.ts, net.ts and cmdHelpers.ts in
// src/device/.
namespace b2op::device
{

// ── HELLO ────────────────────────────────────────────────────────────────────────────────

struct Hello
{
    ProtocolVersion version;
    std::string boardName;
    std::string boardVersion;
    std::string firmware;
    /// Name that the user gave the hub; since 1.3.
    std::string deviceName;
    /// Twelve hexadecimal digits, different for every hub; since 1.3.
    std::string chipId;
    /// Since 1.4.
    std::optional<BoardCaps> caps;
};

/// Nothing for an empty payload. Firmware older than 1.0.0 gives version 0.0.0.
std::optional<Hello> decodeHello(ByteView payload);
Bytes encodeHello(const Hello& hello);

/// Milliseconds since 1970 in local time, which the hub takes for its clock. A hub has no time
/// zones.
std::uint64_t localTimeForHub(std::chrono::system_clock::time_point now = std::chrono::system_clock::now());
Bytes encodeHelloRequest(std::uint64_t localMilliseconds);

// ── Files ────────────────────────────────────────────────────────────────────────────────

struct DirEntry
{
    std::string name;
    bool isFolder = false;
    friend bool operator==(const DirEntry&, const DirEntry&) = default;
};

std::vector<DirEntry> decodeFolder(ByteView payload);
Bytes encodeFolder(const std::vector<DirEntry>& entries);

/// For moving and copying. Nothing if a path has more than 255 bytes.
std::optional<Bytes> encodeTwoPaths(std::string_view from, std::string_view to);
std::optional<std::pair<std::string, std::string>> decodeTwoPaths(ByteView payload);

// ── Trash, since 1.9 ─────────────────────────────────────────────────────────────────────

enum class TrashOp : std::uint8_t
{
    Put = 0x01,
    List = 0x02,
    Restore = 0x03,
    Delete = 0x04,
    Empty = 0x05,
};

/// A deleted file or folder that can be brought back.
struct TrashItem
{
    /// Means something to the hub only.
    std::string id;
    /// Where it was.
    std::string path;
    bool isFolder = false;
    /// When it was deleted: local time in seconds, small if the hub did not know the time.
    std::uint32_t time = 0;
    /// Bytes, of all files in a folder together.
    std::uint32_t size = 0;
    friend bool operator==(const TrashItem&, const TrashItem&) = default;
};

/// A part of the list. The next request continues with `next`; empty at the end.
struct TrashPage
{
    std::vector<TrashItem> items;
    std::string next;
};

std::optional<TrashPage> decodeTrashPage(ByteView payload);
Bytes encodeTrashPage(const TrashPage& page);
/// The argument is a path, an id, or where to continue the list.
Bytes encodeTrashRequest(TrashOp op, std::string_view argument = {});
/// Empty `path`: back to where it was. Nothing if the path or the id has more than 255 bytes.
std::optional<Bytes> encodeTrashRestore(std::string_view id, std::string_view path);

// ── Live state, since 1.7 ────────────────────────────────────────────────────────────────

enum class LiveOp : std::uint8_t
{
    Unwatch = 0x00,
    Watch = 0x01,
    SessionBegin = 0x10,
    SessionEnd = 0x11,
    State = 0x80,
};

struct Orientation
{
    float pitch = 0;
    float yaw = 0;
    float roll = 0;
    friend bool operator==(const Orientation&, const Orientation&) = default;
};

/// A message of the live stream: only what has changed.
struct LiveFrame
{
    struct Buttons
    {
        /// One bit for each button, in the order of BoardProfile::buttons.
        std::uint8_t held = 0;
        /// Pressed since the last message, even if released again.
        std::uint8_t pressed = 0;
        friend bool operator==(const Buttons&, const Buttons&) = default;
    };
    struct Battery
    {
        int millivolts = 0;
        int percent = 0;
        /// 0 unknown, 1 on battery, 2 charging, 3 full.
        int state = 0;
        friend bool operator==(const Battery&, const Battery&) = default;
    };
    struct PortValue
    {
        std::uint8_t port = 0;
        std::uint8_t mode = 0;
        std::vector<float> values;
        friend bool operator==(const PortValue&, const PortValue&) = default;
    };
    /// Only during a live session.
    struct Motion
    {
        /// In thousandths of g.
        std::array<float, 3> acceleration{};
        /// In degrees per second.
        std::array<float, 3> rotation{};
        bool calibrated = false;
        friend bool operator==(const Motion&, const Motion&) = default;
    };

    std::optional<Buttons> buttons;
    std::optional<Orientation> orientation;
    std::optional<Battery> battery;
    /// Type of the device on each port; 0 for none.
    std::map<std::uint8_t, std::uint16_t> portTypes;
    std::vector<PortValue> portValues;
    std::optional<Motion> motion;

    /// Adds a later message. Presses add up, for everything else the newest counts.
    void merge(const LiveFrame& later);
    friend bool operator==(const LiveFrame&, const LiveFrame&) = default;
};

/// Nothing if it is damaged or no state. Fields after an unknown one are left out.
std::optional<LiveFrame> decodeLive(ByteView payload);
Bytes encodeLive(const LiveFrame& frame);
Bytes encodeSessionBegin(std::string_view name);
Bytes encodeSessionEnd(bool ok, std::string_view message);

// ── Messages between hubs, since 1.6 ─────────────────────────────────────────────────────

/// The hubs talk to each other by radio; the computer is only told.
struct NetEvent
{
    bool received = false;
    /// The sender, or the receiver; empty for a message to every hub.
    std::string peer;
    std::string name;
    /// Nothing for Python's None.
    std::optional<RemoteValue> value;
    friend bool operator==(const NetEvent&, const NetEvent&) = default;
};

std::optional<NetEvent> decodeNet(ByteView payload);
Bytes encodeNet(const NetEvent& event);
/// As Python would print it.
std::string formatNetValue(const std::optional<RemoteValue>& value);

// ── Copies of the Bluetooth traffic ──────────────────────────────────────────────────────

/// One line for the console.
std::string formatEcho(const Frame& frame);

// ── Hardware commands ────────────────────────────────────────────────────────────────────

Bytes encodeCommand(Command command, std::initializer_list<std::uint8_t> arguments = {});

struct BatteryReading
{
    int millivolts = 0;
    int percent = 0;
};
// Nothing if the answer is too short.
std::optional<BatteryReading> decodeBattery(ByteView payload);
std::optional<std::uint8_t> decodeButtons(ByteView payload);
std::optional<Orientation> decodeOrientation(ByteView payload);
std::optional<std::uint16_t> decodeDeviceType(ByteView payload);
std::vector<float> decodePortValue(ByteView payload);

} // namespace b2op::device
