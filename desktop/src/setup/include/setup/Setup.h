#pragma once

#include "base/Paths.h"
#include "base/Result.h"
#include "base/ToolLocator.h"
#include "device/Links.h"

#include <filesystem>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>

namespace b2op::setup
{

/// Something outside the program that one of its functions needs.
enum class Item
{
    /// The program's own files: an incomplete installation.
    Program,
    Python,
    LanguageServer,
    Esptool,
    Bluetooth,
    UsbPorts,
};
std::span<const Item> allItems();
/// Stable names, for translation keys: "python", "usbPorts".
std::string_view itemName(Item item);

struct Finding
{
    enum class State
    {
        Fine,
        /// Missing or not usable; `problem` tells why.
        Problem,
        /// Cannot be told now: no hub is plugged in, so there is no port to try.
        Unknown,
    };
    Item item = Item::Program;
    State state = State::Unknown;
    /// What was found, not translated: version and path, names of ports.
    std::string detail;
    std::optional<base::Error> problem;
};

struct Needs
{
    base::Paths paths;
    base::ToolLocator::Options tools;
    /// Null: not in this build.
    device::Bluetooth* bluetooth = nullptr;
    device::SerialPorts* serial = nullptr;
};

/// Looks at one item. Starts programs to ask for their version, so not for the main thread.
/// Changes nothing on this computer.
Finding check(Item item, const Needs& needs, std::stop_token stop = {});

} // namespace b2op::setup
