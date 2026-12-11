#include "device/Board.h"

#include "base/Strings.h"

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <charconv>

namespace b2op::device
{

namespace
{

// The pins in the firmware's generic_esp32s3 and generic_esp32s3_n32r8v boards. GPIO 47 and 48
// of the latter work with 1.8 V.
constexpr std::string_view kEsp32S3Pins =
    "0:ps:BOOT,1:ap:,2:ap:,3:aps:,4:ap:,5:ap:,6:ap:,7:ap:,8:ap:,9:ap:,10:ap:,11:ap:,12:ap:,13:ap:,14:ap:,15:ap:,"
    "16:ap:,17:ap:,18:ap:,21:p:,38:p:,39:p:,40:p:,41:p:,42:p:,43:p:TX0,44:p:RX0,45:ps:,46:ps:,47:p:,48:p:RGB LED";
constexpr std::string_view kEsp32S3N32R8VPins =
    "0:ps:BOOT,1:ap:,2:ap:,3:aps:,4:ap:,5:ap:,6:ap:,7:ap:,8:ap:,9:ap:,10:ap:,11:ap:,12:ap:,13:ap:,14:ap:,15:ap:,"
    "16:ap:,17:ap:,18:ap:,21:p:,38:p:RGB LED,39:p:,40:p:,41:p:,42:p:,43:p:TX0,44:p:RX0,45:ps:,46:ps:,47:p:1.8V,"
    "48:p:1.8V";

/// Without this feature, a board has nothing for the section to show.
std::string_view featureOf(LiveSection section)
{
    switch (section)
    {
    case LiveSection::Battery:
        return "battery";
    case LiveSection::Buttons:
        return "buttons";
    case LiveSection::Orientation:
        return "imu";
    case LiveSection::Ports:
        return "lpf2";
    }
    return {};
}

} // namespace

std::vector<std::string> parseFeatureList(std::string_view text)
{
    std::vector<std::string> features;
    for (const std::string_view part : base::split(text, ','))
    {
        const std::string_view name = base::trim(part);
        if (!name.empty() && std::ranges::find(features, name) == features.end())
            features.emplace_back(name);
    }
    return features;
}

std::vector<BoardPin> parsePinList(std::string_view text)
{
    std::vector<BoardPin> pins;
    for (const std::string_view entry : base::split(text, ','))
    {
        const std::size_t first = entry.find(':');
        const std::string_view number = base::trim(entry.substr(0, first));
        int gpio = -1;
        const auto [rest, error] = std::from_chars(number.data(), number.data() + number.size(), gpio);
        if (error != std::errc{} || rest != number.data() + number.size() || gpio < 0 ||
            std::ranges::find(pins, gpio, &BoardPin::gpio) != pins.end())
            continue;
        const std::string_view after = first == std::string_view::npos ? "" : entry.substr(first + 1);
        const std::size_t second = after.find(':');
        const std::string_view letters = after.substr(0, second);
        pins.push_back({
            .gpio = gpio,
            .adc = letters.contains('a'),
            .pwm = letters.contains('p'),
            .strapping = letters.contains('s'),
            .label = std::string(second == std::string_view::npos ? "" : base::trim(after.substr(second + 1))),
        });
    }
    return pins;
}

std::string formatFeatureList(std::span<const std::string> features)
{
    return fmt::format("{}", fmt::join(features, ","));
}

std::string formatPinList(std::span<const BoardPin> pins)
{
    std::string text;
    for (const BoardPin& pin : pins)
        text += fmt::format("{}{}:{}{}{}:{}", text.empty() ? "" : ",", pin.gpio, pin.adc ? "a" : "", pin.pwm ? "p" : "",
                            pin.strapping ? "s" : "", pin.label);
    return text;
}

bool BoardProfile::has(std::string_view feature) const
{
    return std::ranges::find(features, feature) != features.end();
}

std::string BoardProfile::portName(std::uint8_t index) const
{
    const auto port = std::ranges::find(ports, index, &PortInfo::index);
    return port == ports.end() ? std::string() : port->name;
}

std::span<const BoardProfile> builtInBoards()
{
    static const std::vector<BoardProfile> boards{
        {
            .model = std::string(kB2opHubModel),
            .ports =
                {{"A", 0}, {"B", 1}, {"C", 2}, {"D", 3}, {"E", 4}, {"F", 5}, {"LED", 6}, {"Accel", 7}, {"Gyro", 8}},
            .buttons = {"center", "up", "down", "left", "right"},
            .liveSections = {LiveSection::Battery, LiveSection::Buttons, LiveSection::Orientation, LiveSection::Ports},
            .features = {"lpf2", "lcd", "buttons", "imu", "rgb_led", "power", "battery", "sd", "audio", "net"},
        },
        {
            .model = std::string(kGenericEsp32S3Model),
            .features = {"net"},
            .pins = parsePinList(kEsp32S3Pins),
        },
        {
            .model = "Generic ESP32-S3 N32R8V",
            .features = {"net"},
            .pins = parsePinList(kEsp32S3N32R8VPins),
        },
    };
    return boards;
}

BoardProfile boardProfile(std::string_view model, const BoardCaps& caps)
{
    const std::span<const BoardProfile> boards = builtInBoards();
    const auto known = std::ranges::find(boards, model, &BoardProfile::model);
    BoardProfile profile = known == boards.end() ? boards.front() : *known;
    profile.model = model;
    profile.features = caps.features;
    profile.pins = caps.pins;
    std::erase_if(profile.liveSections, [&](LiveSection section) { return !profile.has(featureOf(section)); });
    return profile;
}

} // namespace b2op::device
