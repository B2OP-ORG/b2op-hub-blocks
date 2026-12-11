#include "device/Remote.h"

#include <fmt/format.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

namespace b2op::device
{

namespace
{

std::string toText(const RemoteValue& value)
{
    if (const auto* flag = std::get_if<bool>(&value))
        return *flag ? "true" : "false";
    if (const auto* number = std::get_if<std::int32_t>(&value))
        return fmt::format("{}", *number);
    if (const auto* number = std::get_if<float>(&value))
        return fmt::format("{}", *number);
    return std::get<std::string>(value);
}

/// 0 for what is no number.
double toNumber(const RemoteValue& value)
{
    if (const auto* flag = std::get_if<bool>(&value))
        return *flag ? 1 : 0;
    if (const auto* number = std::get_if<std::int32_t>(&value))
        return *number;
    if (const auto* number = std::get_if<float>(&value))
        return std::isfinite(*number) ? static_cast<double>(*number) : 0;
    const std::string& text = std::get<std::string>(value);
    double number = 0;
    const auto [rest, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    return error == std::errc{} && rest == text.data() + text.size() && std::isfinite(number) ? number : 0;
}

} // namespace

RemoteValue remoteDefault(RemoteType type)
{
    switch (type)
    {
    case RemoteType::Int:
        return std::int32_t{0};
    case RemoteType::Float:
        return 0.0f;
    case RemoteType::Bool:
        return false;
    case RemoteType::Text:
        break;
    }
    return std::string();
}

RemoteValue convertRemoteValue(const RemoteValue& value, RemoteType type)
{
    using Limits = std::numeric_limits<std::int32_t>;
    switch (type)
    {
    case RemoteType::Int:
        // Halves go up, as in JavaScript.
        return static_cast<std::int32_t>(std::clamp(
            std::floor(toNumber(value) + 0.5), static_cast<double>(Limits::min()), static_cast<double>(Limits::max())));
    case RemoteType::Float:
        return static_cast<float>(toNumber(value));
    case RemoteType::Bool:
        if (const auto* text = std::get_if<std::string>(&value))
            return !text->empty();
        return toNumber(value) != 0;
    case RemoteType::Text:
        break;
    }
    return toText(value);
}

bool isRemoteName(std::string_view name)
{
    return !name.empty() && name.size() <= kRemoteMaxName;
}

Bytes encodeRemoteDefinition(const RemoteDefinition& definition)
{
    Bytes out{definition.id, static_cast<std::uint8_t>(definition.type),
              static_cast<std::uint8_t>(definition.name.size())};
    append(out, asBytes(definition.name));
    return out;
}

Bytes encodeRemoteValue(const RemoteValue& value)
{
    Bytes out;
    if (const auto* flag = std::get_if<bool>(&value))
    {
        out.push_back(*flag ? 1 : 0);
    }
    else if (const auto* number = std::get_if<std::int32_t>(&value))
    {
        appendBig(out, static_cast<std::uint32_t>(*number), 4);
    }
    else if (const auto* fraction = std::get_if<float>(&value))
    {
        appendFloat(out, *fraction);
    }
    else
    {
        const std::string& text = std::get<std::string>(value);
        std::size_t size = std::min(text.size(), kRemoteMaxText);
        if (size < text.size())
        {
            while (size > 0 && (static_cast<unsigned char>(text[size]) & 0xC0) == 0x80)
                --size;
        }
        out.push_back(static_cast<std::uint8_t>(size));
        append(out, asBytes(std::string_view(text).substr(0, size)));
    }
    return out;
}

Bytes encodeRemoteEntry(const RemoteEntry& entry)
{
    Bytes out{entry.id};
    append(out, encodeRemoteValue(entry.value));
    return out;
}

std::vector<Bytes> packRemote(RemoteOp op, const std::vector<Bytes>& entries, std::size_t limit)
{
    std::vector<Bytes> payloads;
    for (const Bytes& entry : entries)
    {
        if (payloads.empty() || (payloads.back().size() > 1 && payloads.back().size() + entry.size() > limit))
            payloads.push_back({static_cast<std::uint8_t>(op)});
        append(payloads.back(), entry);
    }
    return payloads;
}

std::optional<RemoteValue> readRemoteValue(ByteView payload, std::size_t& at, RemoteType type)
{
    const std::size_t left = payload.size() - std::min(at, payload.size());
    switch (type)
    {
    case RemoteType::Bool:
        if (left < 1)
            return std::nullopt;
        return payload[at++] != 0;
    case RemoteType::Int:
    case RemoteType::Float:
        if (left < 4)
            return std::nullopt;
        at += 4;
        if (type == RemoteType::Int)
            return static_cast<std::int32_t>(readBig32(payload, at - 4));
        return readFloat(payload, at - 4);
    case RemoteType::Text: {
        if (left < 1 || left < 1u + payload[at])
            return std::nullopt;
        const std::size_t size = payload[at];
        at += 1 + size;
        return std::string(asText(payload.subspan(at - size, size)));
    }
    }
    return std::nullopt;
}

std::optional<RemoteEvent> decodeRemote(ByteView payload, const RemoteTypes& types)
{
    if (payload.empty())
        return std::nullopt;
    std::size_t at = 1;
    switch (static_cast<RemoteOp>(payload[0]))
    {
    case RemoteOp::Define: {
        RemoteDefined event;
        while (at + 3 <= payload.size())
        {
            const std::uint8_t id = payload[at];
            const std::uint8_t type = payload[at + 1];
            const std::size_t size = payload[at + 2];
            at += 3;
            if (type > static_cast<std::uint8_t>(RemoteType::Text) || at + size > payload.size())
                break;
            event.definitions.push_back(
                {id, static_cast<RemoteType>(type), std::string(asText(payload.subspan(at, size)))});
            at += size;
        }
        return event;
    }
    case RemoteOp::Set: {
        RemoteChanged event;
        while (at < payload.size())
        {
            const std::uint8_t id = payload[at++];
            const auto type = types.find(id);
            if (type == types.end())
                break;
            std::optional<RemoteValue> value = readRemoteValue(payload, at, type->second);
            if (!value)
                break;
            event.values.push_back({id, std::move(*value)});
        }
        return event;
    }
    case RemoteOp::Clear:
        return RemoteCleared{{payload.begin() + 1, payload.end()}};
    }
    return std::nullopt;
}

} // namespace b2op::device
