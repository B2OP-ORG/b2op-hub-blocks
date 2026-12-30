#pragma once

#include "device/Bytes.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

// Values of the remote controller (message type Remote, since version 1.2). Both sides share
// one set of numbered slots: the computer defines controls, the program creates messages, and
// either may set any of them. A Clear from the computer removes controls only, one from the
// hub messages only. Ported from src/device/protocol/remote.ts.
namespace b2op::device
{

/// The number is the one in the protocol.
enum class RemoteType : std::uint8_t
{
    Int = 0,
    Float = 1,
    Bool = 2,
    Text = 3,
};

using RemoteValue = std::variant<bool, std::int32_t, float, std::string>;

enum class RemoteOp : std::uint8_t
{
    Define = 1,
    Set = 2,
    Clear = 3,
};

inline constexpr std::size_t kRemoteMaxName = 32;
inline constexpr std::size_t kRemoteMaxText = 255;

struct RemoteDefinition
{
    std::uint8_t id = 0;
    RemoteType type = RemoteType::Int;
    std::string name;
    friend bool operator==(const RemoteDefinition&, const RemoteDefinition&) = default;
};

struct RemoteEntry
{
    std::uint8_t id = 0;
    RemoteValue value;
    friend bool operator==(const RemoteEntry&, const RemoteEntry&) = default;
};

/// What the hub reports.
struct RemoteDefined
{
    std::vector<RemoteDefinition> definitions;
    friend bool operator==(const RemoteDefined&, const RemoteDefined&) = default;
};
struct RemoteChanged
{
    std::vector<RemoteEntry> values;
    friend bool operator==(const RemoteChanged&, const RemoteChanged&) = default;
};
struct RemoteCleared
{
    /// Empty for all messages.
    std::vector<std::uint8_t> ids;
    friend bool operator==(const RemoteCleared&, const RemoteCleared&) = default;
};
using RemoteEvent = std::variant<RemoteDefined, RemoteChanged, RemoteCleared>;

using RemoteTypes = std::map<std::uint8_t, RemoteType>;

/// What a slot contains before anybody sets it.
RemoteValue remoteDefault(RemoteType type);
/// The value in another type, as the hub would store it: rounded, limited, as text.
RemoteValue convertRemoteValue(const RemoteValue& value, RemoteType type);
/// 1 to 32 bytes.
bool isRemoteName(std::string_view name);

/// [id][type][length][name]. The name must be valid.
Bytes encodeRemoteDefinition(const RemoteDefinition& definition);
/// The value alone, in the type it has. A text that is too long is cut between two characters.
Bytes encodeRemoteValue(const RemoteValue& value);
/// [id][value]
Bytes encodeRemoteEntry(const RemoteEntry& entry);

/// Payloads of at most `limit` bytes that start with `op`. No entry is split.
std::vector<Bytes> packRemote(RemoteOp op, const std::vector<Bytes>& entries, std::size_t limit = 480);

/// Message from the hub. `types` has the type of every slot known so far; a value for an
/// unknown one ends the message, because nobody knows how long it is.
std::optional<RemoteEvent> decodeRemote(ByteView payload, const RemoteTypes& types);

/// Reads one value at `at` and moves `at` behind it. Nothing if the data ends too early.
std::optional<RemoteValue> readRemoteValue(ByteView payload, std::size_t& at, RemoteType type);

} // namespace b2op::device
