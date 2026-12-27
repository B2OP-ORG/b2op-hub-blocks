#include "live/Mirror.h"

#include "base/JsValue.h"

#include <algorithm>
#include <array>

namespace b2op::live
{

using base::Json;

namespace
{

/// The bit of each button in the program's mirror (src/device/protocol.ts LIVE_BUTTONS).
constexpr std::array<std::string_view, 5> kLiveButtons{"center", "up", "down", "left", "right"};
constexpr int kPortSlots = 6;

int liveBit(std::string_view name)
{
    const auto it = std::ranges::find(kLiveButtons, name);
    return it == kLiveButtons.end() ? -1 : static_cast<int>(it - kLiveButtons.begin());
}

Json numbers(std::initializer_list<double> values)
{
    Json out = Json::array();
    for (const double v : values)
        out.push_back(base::jsonNumber(v));
    return out;
}

Json valuesOf(const std::vector<float>& values)
{
    Json out = Json::array();
    for (const float v : values)
        out.push_back(base::jsonNumber(static_cast<double>(v)));
    return out;
}

/// Bits of the board's buttons in the program's order; names of the pressed ones.
std::pair<int, Json> buttonsOf(const device::LiveFrame::Buttons& b, const device::BoardProfile& profile)
{
    int bits = 0;
    Json presses = Json::array();
    for (std::size_t i = 0; i < profile.buttons.size() && i < 8; ++i)
    {
        const int bit = liveBit(profile.buttons[i]);
        if (bit < 0)
            continue;
        if (b.held & (1u << i))
            bits |= 1 << bit;
        if (b.pressed & (1u << i))
            presses.push_back(profile.buttons[i]);
    }
    return {bits, presses};
}

Json motionOf(const device::LiveFrame::Motion& m)
{
    return numbers({m.acceleration[0], m.acceleration[1], m.acceleration[2], m.rotation[0], m.rotation[1], m.rotation[2], m.calibrated ? 1.0 : 0.0});
}

} // namespace

Json mirrorPatch(const device::LiveFrame& frame, const device::BoardProfile& profile)
{
    Json out = Json::object();
    if (frame.buttons)
    {
        auto [bits, presses] = buttonsOf(*frame.buttons, profile);
        out["buttons"] = bits;
        if (!presses.empty())
            out["presses"] = std::move(presses);
    }
    if (frame.orientation)
        out["orientation"] = numbers({frame.orientation->pitch, frame.orientation->yaw, frame.orientation->roll});
    if (frame.battery)
        out["battery"] = Json::array({frame.battery->millivolts, frame.battery->percent, frame.battery->state});
    if (frame.motion)
        out["motion"] = motionOf(*frame.motion);
    if (!frame.portTypes.empty())
    {
        Json types = Json::array();
        for (const auto& [port, type] : frame.portTypes)
            if (port < kPortSlots)
                types.push_back(Json::array({port, type}));
        out["portTypes"] = std::move(types);
    }
    if (!frame.portValues.empty())
    {
        Json values = Json::array();
        for (const device::LiveFrame::PortValue& v : frame.portValues)
            if (v.port < kPortSlots)
                values.push_back(Json::array({v.port, v.mode, valuesOf(v.values)}));
        out["portValues"] = std::move(values);
    }
    return out;
}

Json mirrorOf(const device::LiveFrame& state, const device::BoardProfile& profile)
{
    Json out = {{"buttons", 0}, {"orientation", nullptr}, {"battery", nullptr}, {"motion", nullptr}, {"remote", nullptr}};
    if (state.buttons)
        out["buttons"] = buttonsOf(*state.buttons, profile).first;
    if (state.orientation)
        out["orientation"] = numbers({state.orientation->pitch, state.orientation->yaw, state.orientation->roll});
    if (state.battery)
        out["battery"] = Json::array({state.battery->millivolts, state.battery->percent, state.battery->state});
    if (state.motion)
        out["motion"] = motionOf(*state.motion);
    Json ports = Json::array();
    for (int i = 0; i < kPortSlots; ++i)
    {
        Json port = {{"known", false}, {"type", 0}, {"values", Json::object()}};
        if (const auto t = state.portTypes.find(static_cast<std::uint8_t>(i)); t != state.portTypes.end())
        {
            port["known"] = true;
            port["type"] = t->second;
        }
        for (const device::LiveFrame::PortValue& v : state.portValues)
            if (v.port == i)
                port["values"][std::to_string(v.mode)] = valuesOf(v.values);
        ports.push_back(std::move(port));
    }
    out["ports"] = std::move(ports);
    return out;
}

} // namespace b2op::live
