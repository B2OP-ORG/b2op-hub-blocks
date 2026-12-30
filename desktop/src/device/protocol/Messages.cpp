#include "device/Messages.h"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <ctime>

namespace b2op::device
{

namespace
{

/// Text up to the next zero byte. Moves `at` behind it. Nothing at the end of the data.
std::optional<std::string> readZeroTerminated(ByteView payload, std::size_t& at)
{
    if (at >= payload.size())
        return std::nullopt;
    const auto begin = payload.begin() + static_cast<std::ptrdiff_t>(at);
    const auto end = std::find(begin, payload.end(), 0);
    at = static_cast<std::size_t>(end - payload.begin()) + 1;
    return std::string(begin, end);
}

void appendZeroTerminated(Bytes& out, std::string_view text)
{
    append(out, asBytes(text));
    out.push_back(0);
}

void appendShortText(Bytes& out, std::string_view text)
{
    out.push_back(static_cast<std::uint8_t>(text.size()));
    append(out, asBytes(text));
}

/// [length][text]
std::optional<std::string> readShortText(ByteView payload, std::size_t& at)
{
    std::optional<RemoteValue> value = readRemoteValue(payload, at, RemoteType::Text);
    if (!value)
        return std::nullopt;
    return std::get<std::string>(std::move(*value));
}

/// As JSON.stringify(): damaged UTF-8 becomes U+FFFD.
std::string inQuotes(std::string_view text)
{
    return nlohmann::json(text).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

} // namespace

// ── HELLO ────────────────────────────────────────────────────────────────────────────────

std::optional<Hello> decodeHello(ByteView payload)
{
    if (payload.empty())
        return std::nullopt;
    const auto printable = [&](std::size_t at) { return payload[at] >= 0x20 && payload[at] < 0x7F; };
    // Before 1.0.0 there was one byte for the version (2 to 4), and the name followed.
    const bool old =
        payload.size() < 4 || (payload[0] >= 2 && payload[0] <= 4 && printable(1) && printable(2) && printable(3));
    Hello hello;
    if (!old)
        hello.version = ProtocolVersion::parse(readBig32(payload, 0));
    std::size_t at = old ? 1 : 4;
    hello.boardName = readZeroTerminated(payload, at).value_or("");
    hello.boardVersion = readZeroTerminated(payload, at).value_or("");
    hello.firmware = readZeroTerminated(payload, at).value_or("");
    hello.deviceName = readZeroTerminated(payload, at).value_or("");
    hello.chipId = readZeroTerminated(payload, at).value_or("");
    std::ranges::transform(hello.chipId, hello.chipId.begin(),
                           [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; });
    const std::optional<std::string> features = readZeroTerminated(payload, at);
    const std::optional<std::string> pins = readZeroTerminated(payload, at);
    if (features && pins)
        hello.caps = BoardCaps{parseFeatureList(*features), parsePinList(*pins)};
    return hello;
}

Bytes encodeHello(const Hello& hello)
{
    Bytes out;
    appendBig(out,
              static_cast<std::uint64_t>(hello.version.major) << 24 |
                  static_cast<std::uint64_t>(hello.version.minor) << 16 |
                  static_cast<std::uint64_t>(hello.version.patch),
              4);
    for (const std::string& text : {hello.boardName, hello.boardVersion, hello.firmware})
        appendZeroTerminated(out, text);
    if (hello.version.minor >= 3)
    {
        appendZeroTerminated(out, hello.deviceName);
        appendZeroTerminated(out, hello.chipId);
    }
    if (hello.version.minor >= 4 && hello.caps)
    {
        appendZeroTerminated(out, formatFeatureList(hello.caps->features));
        appendZeroTerminated(out, formatPinList(hello.caps->pins));
    }
    return out;
}

std::uint64_t localTimeForHub(std::chrono::system_clock::time_point now)
{
    using namespace std::chrono;
    const std::time_t seconds = system_clock::to_time_t(now);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &seconds);
#else
    localtime_r(&seconds, &local);
#endif
    const sys_days day = year(local.tm_year + 1900) / month(static_cast<unsigned>(local.tm_mon + 1)) /
                         std::chrono::day(static_cast<unsigned>(local.tm_mday));
    const auto wall =
        day.time_since_epoch() + hours(local.tm_hour) + minutes(local.tm_min) + std::chrono::seconds(local.tm_sec);
    const auto fraction = duration_cast<milliseconds>(now - system_clock::from_time_t(seconds));
    return static_cast<std::uint64_t>((duration_cast<milliseconds>(wall) + fraction).count());
}

Bytes encodeHelloRequest(std::uint64_t localMilliseconds)
{
    Bytes out;
    appendBig(out, localMilliseconds, 8);
    return out;
}

// ── Files ────────────────────────────────────────────────────────────────────────────────

std::vector<DirEntry> decodeFolder(ByteView payload)
{
    std::vector<DirEntry> entries;
    std::size_t at = 0;
    while (at < payload.size())
    {
        const bool isFolder = payload[at++] != 0;
        std::string name = readZeroTerminated(payload, at).value_or("");
        if (!name.empty())
            entries.push_back({std::move(name), isFolder});
    }
    return entries;
}

Bytes encodeFolder(const std::vector<DirEntry>& entries)
{
    Bytes out;
    for (const DirEntry& entry : entries)
    {
        out.push_back(entry.isFolder ? 1 : 0);
        appendZeroTerminated(out, entry.name);
    }
    return out;
}

std::optional<Bytes> encodeTwoPaths(std::string_view from, std::string_view to)
{
    if (from.size() > 255 || to.size() > 255)
        return std::nullopt;
    Bytes out;
    appendShortText(out, from);
    appendShortText(out, to);
    return out;
}

std::optional<std::pair<std::string, std::string>> decodeTwoPaths(ByteView payload)
{
    std::size_t at = 0;
    std::optional<std::string> from = readShortText(payload, at);
    std::optional<std::string> to = readShortText(payload, at);
    if (!from || !to)
        return std::nullopt;
    return std::pair{std::move(*from), std::move(*to)};
}

// ── Trash ────────────────────────────────────────────────────────────────────────────────

std::optional<TrashPage> decodeTrashPage(ByteView payload)
{
    TrashPage page;
    std::size_t at = 0;
    std::optional<std::string> next = readZeroTerminated(payload, at);
    if (!next)
        return std::nullopt;
    page.next = std::move(*next);
    while (at < payload.size())
    {
        if (payload.size() - at < 9)
            return std::nullopt;
        TrashItem item{
            .isFolder = payload[at] != 0, .time = readBig32(payload, at + 1), .size = readBig32(payload, at + 5)};
        at += 9;
        std::optional<std::string> id = readZeroTerminated(payload, at);
        std::optional<std::string> path = readZeroTerminated(payload, at);
        if (!id || !path)
            return std::nullopt;
        item.id = std::move(*id);
        item.path = std::move(*path);
        page.items.push_back(std::move(item));
    }
    return page;
}

Bytes encodeTrashPage(const TrashPage& page)
{
    Bytes out;
    appendZeroTerminated(out, page.next);
    for (const TrashItem& item : page.items)
    {
        out.push_back(item.isFolder ? 1 : 0);
        appendBig(out, item.time, 4);
        appendBig(out, item.size, 4);
        appendZeroTerminated(out, item.id);
        appendZeroTerminated(out, item.path);
    }
    return out;
}

Bytes encodeTrashRequest(TrashOp op, std::string_view argument)
{
    Bytes out{static_cast<std::uint8_t>(op)};
    append(out, asBytes(argument));
    return out;
}

std::optional<Bytes> encodeTrashRestore(std::string_view id, std::string_view path)
{
    if (id.size() > 255 || path.size() > 255)
        return std::nullopt;
    Bytes out{static_cast<std::uint8_t>(TrashOp::Restore)};
    appendShortText(out, id);
    append(out, asBytes(path));
    return out;
}

// ── Live state ───────────────────────────────────────────────────────────────────────────

namespace
{

constexpr std::uint8_t byteOf(LiveField field)
{
    return static_cast<std::uint8_t>(field);
}

} // namespace

void LiveFrame::merge(const LiveFrame& later)
{
    if (later.buttons)
    {
        const std::uint8_t pressed = buttons ? buttons->pressed : 0;
        buttons = Buttons{later.buttons->held, static_cast<std::uint8_t>(later.buttons->pressed | pressed)};
    }
    if (later.orientation)
        orientation = later.orientation;
    if (later.battery)
        battery = later.battery;
    if (later.motion)
        motion = later.motion;
    for (const auto& [port, type] : later.portTypes)
    {
        portTypes[port] = type;
        // Values of what was there before mean nothing for the new device.
        std::erase_if(portValues, [&](const PortValue& value) { return value.port == port; });
    }
    for (const PortValue& value : later.portValues)
    {
        std::erase_if(portValues,
                      [&](const PortValue& old) { return old.port == value.port && old.mode == value.mode; });
        portValues.push_back(value);
    }
}

std::optional<LiveFrame> decodeLive(ByteView payload)
{
    if (payload.empty() || payload[0] != static_cast<std::uint8_t>(LiveOp::State))
        return std::nullopt;
    LiveFrame frame;
    std::size_t at = 1;
    const auto has = [&](std::size_t count) { return at + count <= payload.size(); };
    while (at < payload.size())
    {
        switch (static_cast<LiveField>(payload[at++]))
        {
        case LiveField::Buttons: {
            if (!has(2))
                return std::nullopt;
            const std::uint8_t before = frame.buttons ? frame.buttons->pressed : 0;
            frame.buttons = LiveFrame::Buttons{payload[at], static_cast<std::uint8_t>(payload[at + 1] | before)};
            at += 2;
            break;
        }
        case LiveField::Orient:
            if (!has(12))
                return std::nullopt;
            frame.orientation =
                Orientation{readFloat(payload, at), readFloat(payload, at + 4), readFloat(payload, at + 8)};
            at += 12;
            break;
        case LiveField::Battery:
            if (!has(4))
                return std::nullopt;
            frame.battery = LiveFrame::Battery{readBig16(payload, at), payload[at + 2], payload[at + 3]};
            at += 4;
            break;
        case LiveField::PortType:
            if (!has(3))
                return std::nullopt;
            frame.portTypes[payload[at]] = readBig16(payload, at + 1);
            at += 3;
            break;
        case LiveField::PortValue: {
            if (!has(3))
                return std::nullopt;
            LiveFrame::PortValue value{payload[at], payload[at + 1], {}};
            const std::size_t count = payload[at + 2];
            at += 3;
            if (!has(4 * count))
                return std::nullopt;
            value.values = decodePortValue(payload.subspan(at, 4 * count));
            at += 4 * count;
            frame.portValues.push_back(std::move(value));
            break;
        }
        case LiveField::Motion: {
            if (!has(25))
                return std::nullopt;
            LiveFrame::Motion motion;
            for (std::size_t i = 0; i < 3; ++i)
            {
                motion.acceleration[i] = readFloat(payload, at + 4 * i);
                motion.rotation[i] = readFloat(payload, at + 12 + 4 * i);
            }
            motion.calibrated = payload[at + 24] != 0;
            frame.motion = motion;
            at += 25;
            break;
        }
        default:
            return frame; // nobody knows how long this field is
        }
    }
    return frame;
}

Bytes encodeLive(const LiveFrame& frame)
{
    Bytes out{static_cast<std::uint8_t>(LiveOp::State)};
    if (frame.buttons)
        out.insert(out.end(), {byteOf(LiveField::Buttons), frame.buttons->held, frame.buttons->pressed});
    if (frame.orientation)
    {
        out.push_back(byteOf(LiveField::Orient));
        for (const float angle : {frame.orientation->pitch, frame.orientation->yaw, frame.orientation->roll})
            appendFloat(out, angle);
    }
    if (frame.battery)
    {
        out.push_back(byteOf(LiveField::Battery));
        appendBig(out, static_cast<std::uint64_t>(frame.battery->millivolts), 2);
        out.push_back(static_cast<std::uint8_t>(frame.battery->percent));
        out.push_back(static_cast<std::uint8_t>(frame.battery->state));
    }
    for (const auto& [port, type] : frame.portTypes)
    {
        out.insert(out.end(), {byteOf(LiveField::PortType), port});
        appendBig(out, type, 2);
    }
    for (const LiveFrame::PortValue& value : frame.portValues)
    {
        out.insert(out.end(), {byteOf(LiveField::PortValue), value.port, value.mode,
                               static_cast<std::uint8_t>(value.values.size())});
        for (const float number : value.values)
            appendFloat(out, number);
    }
    if (frame.motion)
    {
        out.push_back(byteOf(LiveField::Motion));
        for (const float number : frame.motion->acceleration)
            appendFloat(out, number);
        for (const float number : frame.motion->rotation)
            appendFloat(out, number);
        out.push_back(frame.motion->calibrated ? 1 : 0);
    }
    return out;
}

Bytes encodeSessionBegin(std::string_view name)
{
    Bytes out{static_cast<std::uint8_t>(LiveOp::SessionBegin)};
    append(out, asBytes(name));
    return out;
}

Bytes encodeSessionEnd(bool ok, std::string_view message)
{
    constexpr std::size_t longest = 200;
    Bytes out{static_cast<std::uint8_t>(LiveOp::SessionEnd), static_cast<std::uint8_t>(ok ? 1 : 0)};
    append(out, asBytes(message.substr(0, longest)));
    return out;
}

// ── Messages between hubs ────────────────────────────────────────────────────────────────

namespace
{
constexpr std::uint8_t kNetNone = 4;
}

std::optional<NetEvent> decodeNet(ByteView payload)
{
    if (payload.empty())
        return std::nullopt;
    NetEvent event;
    std::size_t at = 0;
    event.received = payload[at++] == 1;
    std::optional<std::string> peer = readShortText(payload, at);
    std::optional<std::string> name = peer ? readShortText(payload, at) : std::nullopt;
    if (!name || at >= payload.size())
        return std::nullopt;
    event.peer = std::move(*peer);
    event.name = std::move(*name);
    const std::uint8_t type = payload[at++];
    if (type == kNetNone)
        return event;
    if (type > static_cast<std::uint8_t>(RemoteType::Text))
        return std::nullopt;
    event.value = readRemoteValue(payload, at, static_cast<RemoteType>(type));
    if (!event.value)
        return std::nullopt;
    return event;
}

Bytes encodeNet(const NetEvent& event)
{
    Bytes out{static_cast<std::uint8_t>(event.received ? 1 : 0)};
    appendShortText(out, event.peer);
    appendShortText(out, event.name);
    if (!event.value)
    {
        out.push_back(kNetNone);
        return out;
    }
    constexpr RemoteType types[] = {RemoteType::Bool, RemoteType::Int, RemoteType::Float, RemoteType::Text};
    out.push_back(static_cast<std::uint8_t>(types[event.value->index()]));
    append(out, encodeRemoteValue(*event.value));
    return out;
}

std::string formatNetValue(const std::optional<RemoteValue>& value)
{
    if (!value)
        return "None";
    if (const auto* flag = std::get_if<bool>(&*value))
        return *flag ? "True" : "False";
    if (const auto* number = std::get_if<std::int32_t>(&*value))
        return fmt::format("{}", *number);
    if (const auto* text = std::get_if<std::string>(&*value))
        return inQuotes(*text);
    const auto number = static_cast<double>(std::get<float>(*value));
    if (number == std::floor(number) && std::abs(number) < 1e15)
        return fmt::format("{:.0f}", number);
    return fmt::format("{}", std::round(number * 1e6) / 1e6);
}

// ── Copies of the Bluetooth traffic ──────────────────────────────────────────────────────

std::string formatEcho(const Frame& frame)
{
    const bool toHub = (frame.flags & flags::kEchoRx) != 0;
    const auto kind = static_cast<Kind>(frame.kind);
    const auto isOneOf = [&](std::initializer_list<Kind> kinds) {
        return std::ranges::find(kinds, kind) != kinds.end();
    };
    const bool isText = isOneOf({Kind::Err, Kind::Stdout, Kind::Stderr, Kind::ProgStart}) ||
                        (toHub && isOneOf({Kind::Run, Kind::Read, Kind::Ls, Kind::Rm, Kind::Mkdir, Kind::Exec}));
    std::string detail;
    if (isText)
        detail = inQuotes(asText(ByteView(frame.payload).first(std::min<std::size_t>(frame.payload.size(), 64))));
    else if (kind == Kind::Data && frame.payload.size() >= 4)
        detail = fmt::format("off={} len={}", readBig32(frame.payload, 0), frame.payload.size() - 4);
    else
        detail = fmt::format("{}B", frame.payload.size());
    const std::optional<std::string_view> name = kindName(frame.kind);
    return fmt::format("[BLE {}] {} seq={:02x} {}", toHub ? "host→hub" : "hub→host",
                       name ? std::string(*name) : fmt::format("0x{:02x}", frame.kind), frame.sequence, detail);
}

// ── Hardware commands ────────────────────────────────────────────────────────────────────

Bytes encodeCommand(Command command, std::initializer_list<std::uint8_t> arguments)
{
    Bytes out{static_cast<std::uint8_t>(command)};
    out.insert(out.end(), arguments);
    return out;
}

std::optional<BatteryReading> decodeBattery(ByteView payload)
{
    if (payload.size() < 3)
        return std::nullopt;
    return BatteryReading{readBig16(payload, 0), payload[2]};
}

std::optional<std::uint8_t> decodeButtons(ByteView payload)
{
    if (payload.empty())
        return std::nullopt;
    return payload[0];
}

std::optional<Orientation> decodeOrientation(ByteView payload)
{
    if (payload.size() < 12)
        return std::nullopt;
    return Orientation{readFloat(payload, 0), readFloat(payload, 4), readFloat(payload, 8)};
}

std::optional<std::uint16_t> decodeDeviceType(ByteView payload)
{
    if (payload.size() < 2)
        return std::nullopt;
    return readBig16(payload, 0);
}

std::vector<float> decodePortValue(ByteView payload)
{
    std::vector<float> values;
    for (std::size_t at = 0; at + 4 <= payload.size(); at += 4)
        values.push_back(readFloat(payload, at));
    return values;
}

} // namespace b2op::device
