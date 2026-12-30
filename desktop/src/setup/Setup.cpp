#include "setup/Setup.h"

#include "base/BuildInfo.h"
#include "base/ErrorKeys.h"
#include "base/Files.h"
#include "base/Json.h"
#include "base/Strings.h"
#include "device/ErrorKeys.h"

#include <array>
#include <system_error>
#include <utility>

namespace b2op::setup
{

namespace fs = std::filesystem;
using State = Finding::State;

namespace
{

Finding checkProgram(const base::Paths& paths)
{
    const auto missing = [](const fs::path& what) {
        const std::string name = base::pathToUtf8(what);
        return Finding{Item::Program, State::Problem, name, base::Error{base::errors::kFileRead, name, {{"file", name}}}};
    };
    if (!paths.resources)
        return missing("resources");
    std::error_code ec;
    for (const char* folder : {"generated", "fonts", "stubs", "guides", "examples"})
    {
        if (!fs::is_directory(*paths.resources / folder, ec))
            return missing(*paths.resources / folder);
    }
    const base::Result<base::Json> version = base::readJsonFile(*paths.resources / "generated" / "version.json");
    if (!version || !version->is_object() || version->value("version", "") != base::appVersion())
        return missing(*paths.resources / "generated" / "version.json");
    return {Item::Program, State::Fine, std::string(base::appVersion()) + "  " + base::pathToUtf8(*paths.resources), {}};
}

Finding checkTool(Item item, base::Tool tool, const Needs& needs, const std::stop_token& stop)
{
    base::ToolLookup found = base::ToolLocator(needs.tools).locate(tool, stop);
    if (!found.tool)
        return {item, State::Problem, {}, std::move(found.tool.error())};
    return {item, State::Fine, found.tool->version.toString() + "  " + base::pathToUtf8(found.tool->program), {}};
}

Finding checkEsptool(const Needs& needs, const std::stop_token& stop)
{
    Finding own = checkTool(Item::Esptool, base::Tool::Esptool, needs, stop);
    std::error_code ec;
    // A path in the settings is final, as in firmware::findEsptool().
    const auto chosen = needs.tools.settings.find(base::Tool::Esptool);
    const bool isChosen = chosen != needs.tools.settings.end() && !chosen->second.empty();
    if (own.state == State::Fine || isChosen || !needs.paths.tools || !fs::is_regular_file(*needs.paths.tools / "esptool-wheels" / "index.json", ec))
        return own;
    // The one that comes with the program runs with the user's Python.
    Finding python = checkTool(Item::Esptool, base::Tool::Python, needs, stop);
    if (python.state == State::Fine)
        python.detail = base::pathToUtf8(*needs.paths.tools / "esptool-wheels");
    return python;
}

Finding checkBluetooth(device::Bluetooth* bluetooth, const std::stop_token& stop)
{
    if (!bluetooth)
        return {Item::Bluetooth, State::Problem, {}, base::Error{device::errors::kNoBluetooth, "not in this build", {}}};
    if (base::Result<> usable = bluetooth->check(stop); !usable)
        return {Item::Bluetooth, State::Problem, {}, std::move(usable.error())};
    return {Item::Bluetooth, State::Fine, {}, {}};
}

Finding checkUsbPorts(device::SerialPorts* serial)
{
    Finding result{Item::UsbPorts, State::Unknown, {}, {}};
    if (!serial)
        return result;
    for (const device::SerialPort& port : serial->list())
    {
        result.detail += (result.detail.empty() ? "" : ", ") + port.path + (port.product.empty() ? "" : " (" + port.product + ")");
        base::Result<> usable = serial->check(port);
        if (!usable && !result.problem)
            result.problem = std::move(usable.error());
        result.state = result.problem ? State::Problem : State::Fine;
    }
    return result;
}

} // namespace

std::span<const Item> allItems()
{
    static constexpr std::array items{Item::Program, Item::Python, Item::LanguageServer, Item::Esptool, Item::Bluetooth, Item::UsbPorts};
    return items;
}

std::string_view itemName(Item item)
{
    switch (item)
    {
    case Item::Program:
        return "program";
    case Item::Python:
        return "python";
    case Item::LanguageServer:
        return "languageServer";
    case Item::Esptool:
        return "esptool";
    case Item::Bluetooth:
        return "bluetooth";
    case Item::UsbPorts:
        break;
    }
    return "usbPorts";
}

Finding check(Item item, const Needs& needs, std::stop_token stop)
{
    switch (item)
    {
    case Item::Program:
        return checkProgram(needs.paths);
    case Item::Python:
        return checkTool(item, base::Tool::Python, needs, stop);
    case Item::LanguageServer:
        return checkTool(item, base::Tool::Ty, needs, stop);
    case Item::Esptool:
        return checkEsptool(needs, stop);
    case Item::Bluetooth:
        return checkBluetooth(needs.bluetooth, stop);
    case Item::UsbPorts:
        break;
    }
    return checkUsbPorts(needs.serial);
}

} // namespace b2op::setup
