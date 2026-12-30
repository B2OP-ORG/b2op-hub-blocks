#include "device/Protocol.h"

#include <fmt/format.h>

#include <algorithm>

namespace b2op::device
{

std::optional<std::string_view> kindName(std::uint8_t kind)
{
    switch (kind)
    {
#define B2OP_NAME(name, number, text, since)                                                                           \
    case number:                                                                                                       \
        return text;
        B2OP_KINDS(B2OP_NAME)
    default:
        return std::nullopt;
    }
}

std::optional<std::string_view> commandName(std::uint8_t command)
{
    switch (command)
    {
        B2OP_COMMANDS(B2OP_NAME)
#undef B2OP_NAME
    default:
        return std::nullopt;
    }
}

ProtocolVersion ProtocolVersion::parse(std::uint32_t number)
{
    return {static_cast<int>(number >> 24), static_cast<int>(number >> 16 & 0xFF), static_cast<int>(number & 0xFFFF)};
}

std::string ProtocolVersion::toString() const
{
    return fmt::format("{}.{}.{}", major, minor, patch);
}

// The minor version that introduced each message, compared below with what the firmware says (the
// last value in the generated lists). There is no `default` in these functions: a new message that
// has no entry here does not compile. Whoever adds it also looks at what the app does with it.

namespace
{

constexpr int kNever = -1;

constexpr int introducedIn(Kind kind)
{
    switch (kind)
    {
    case Kind::HelloReq:
    case Kind::Ping:
    case Kind::MtuReq:
    case Kind::Run:
    case Kind::Stop:
    case Kind::Upload:
    case Kind::Read:
    case Kind::Ls:
    case Kind::Mv:
    case Kind::Cp:
    case Kind::Rm:
    case Kind::Mkdir:
    case Kind::Abort:
    case Kind::EchoBle:
    case Kind::Hello:
    case Kind::Ok:
    case Kind::Err:
    case Kind::Ack:
    case Kind::Progress:
    case Kind::Data:
    case Kind::Stdout:
    case Kind::Stderr:
    case Kind::ProgEnd:
    case Kind::ProgStart:
    case Kind::Exec:
    case Kind::Cmd:
        return 0;
    case Kind::Remote: // values of the remote controller, messages of the program
        return 2;
    case Kind::Net: // messages between hubs
        return 6;
    case Kind::Live: // stream of the hub's state, sessions for programs on the computer
        return 7;
    case Kind::Trash: // deleted files that can be brought back
        return 9;
    }
    return kNever;
}

constexpr int introducedIn(Command command)
{
    switch (command)
    {
    case Command::MotorStartPower:
    case Command::MotorStartSpeed:
    case Command::MotorStartSpeedTime:
    case Command::MotorStartSpeedDeg:
    case Command::MotorGotoAbsPos:
    case Command::MotorPresetEncoder:
    case Command::MotorSetAccTime:
    case Command::MotorSetDecTime:
    case Command::PortSetRgb:
    case Command::PortSetRgbIdx:
    case Command::PortSetMode:
    case Command::PortWriteData:
    case Command::PortGetValue:
    case Command::PortGetDeviceType:
    case Command::PortForceDeviceType:
    case Command::HubGetBattery:
    case Command::HubGetButtons:
    case Command::HubGetOrientation:
        return 0;
    case Command::HubSetName:
        return 3;
    case Command::GpioWrite:
    case Command::GpioRead:
    case Command::NeopixelWrite:
        return 7;
    }
    return kNever;
}

constexpr int introducedIn(Capability capability)
{
    switch (capability)
    {
    case Capability::FastUpload:
        return 1;
    case Capability::ExecEval:
        return 7;
    case Capability::PagedLs:
        return 8;
    }
    return kNever;
}

#define B2OP_CHECK_KIND(name, number, text, since)                                                                     \
    static_assert(introducedIn(Kind::name) == since,                                                                   \
                  "Features.cpp and the firmware differ: since when a hub has " text);
B2OP_KINDS(B2OP_CHECK_KIND)
#undef B2OP_CHECK_KIND
#define B2OP_CHECK_COMMAND(name, number, text, since)                                                                  \
    static_assert(introducedIn(Command::name) == since,                                                                \
                  "Features.cpp and the firmware differ: since when a hub has " text);
B2OP_COMMANDS(B2OP_CHECK_COMMAND)
#undef B2OP_CHECK_COMMAND

constexpr int kNewestMinor = 9;

} // namespace

int Features::newestMinor()
{
    return kNewestMinor;
}

const Features& Features::of(ProtocolVersion version)
{
    static const std::vector<Features> all = [] {
        std::vector<Features> features;
        for (int minor = 0; minor <= kNewestMinor; ++minor)
            features.push_back(Features(minor));
        return features;
    }();
    return all[static_cast<std::size_t>(std::clamp(version.minor, 0, kNewestMinor))];
}

bool Features::has(Kind kind) const
{
    return m_minor >= introducedIn(kind);
}

bool Features::has(Command command) const
{
    return m_minor >= introducedIn(command);
}

bool Features::has(Capability capability) const
{
    return m_minor >= introducedIn(capability);
}

bool Features::hasCommand(std::uint8_t command) const
{
    return !commandName(command) || has(static_cast<Command>(command));
}

} // namespace b2op::device
