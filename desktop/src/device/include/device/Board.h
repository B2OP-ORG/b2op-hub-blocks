#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// What a board has and how it is laid out. Ported from src/device/boards.ts and
// src/device/protocol/boardCaps.ts.
namespace b2op::device
{

/// A GPIO that a program may use. Every one of them can be a digital input or output.
struct BoardPin
{
    int gpio = 0;
    bool adc = false;
    bool pwm = false;
    /// Read by the chip at a reset, to choose how it starts.
    bool strapping = false;
    /// Short name, or empty.
    std::string label;

    friend bool operator==(const BoardPin&, const BoardPin&) = default;
};

/// What the hub tells about its board.
struct BoardCaps
{
    /// "lpf2", "lcd", "buttons", "imu", "rgb_led", "power", "battery", "sd", "audio", "net",
    /// "live", or something newer.
    std::vector<std::string> features;
    std::vector<BoardPin> pins;

    friend bool operator==(const BoardCaps&, const BoardCaps&) = default;
};

/// "lpf2,lcd,…", without repetitions.
std::vector<std::string> parseFeatureList(std::string_view text);
/// "gpio:capabilities:label,…". Entries that make no sense are left out.
std::vector<BoardPin> parsePinList(std::string_view text);
std::string formatFeatureList(std::span<const std::string> features);
std::string formatPinList(std::span<const BoardPin> pins);

/// Groups of live values in the inspector, in this order.
enum class LiveSection
{
    Battery,
    Buttons,
    Orientation,
    Ports,
};

struct PortInfo
{
    /// "A", "LED", …
    std::string name;
    /// Number in commands and in the live stream.
    std::uint8_t index = 0;
};

/// Physical layout of a board model, with what the connected device says it has.
struct BoardProfile
{
    /// As in HELLO, e.g. "B2OP Hub".
    std::string model;
    std::vector<PortInfo> ports;
    /// Names of the buttons, in the order of their bits.
    std::vector<std::string> buttons;
    std::vector<LiveSection> liveSections;
    std::vector<std::string> features;
    std::vector<BoardPin> pins;

    bool has(std::string_view feature) const;
    /// Empty for an unknown port.
    std::string portName(std::uint8_t index) const;
};

inline constexpr std::string_view kB2opHubModel = "B2OP Hub";
inline constexpr std::string_view kGenericEsp32S3Model = "Generic ESP32-S3";

/// The models this program was built with.
std::span<const BoardProfile> builtInBoards();
/// Layout for a model with the capabilities that a device reported. An unknown model, such as
/// a prototype, gets the layout of the B2OP hub.
BoardProfile boardProfile(std::string_view model, const BoardCaps& caps);

} // namespace b2op::device
