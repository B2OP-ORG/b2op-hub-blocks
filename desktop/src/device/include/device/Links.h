#pragma once

#include "base/Result.h"
#include "device/Transport.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

// Where devices are found: serial ports and Bluetooth. Both have an implementation for each
// system in src/platform/, and tests bring their own.
namespace b2op::device
{

struct SerialPort
{
    /// What opens it: "/dev/ttyACM0", "COM3".
    std::string path;
    /// What the USB device calls itself, or empty.
    std::string product;
    std::uint16_t vendorId = 0;
    std::uint16_t productId = 0;
    /// Of the USB device. Unique for a chip with its own USB, but every copy of some
    /// USB-serial converters has the same.
    std::string serialNumber;
    /// Which socket it is plugged into.
    std::string location;

    /// The chip's own USB: certainly an ESP32.
    bool isEspressif() const { return vendorId == 0x303A; }
    /// Recognizes the same device when it is plugged in again.
    std::string id() const;

    friend bool operator==(const SerialPort&, const SerialPort&) = default;
};

class SerialPorts
{
  public:
    virtual ~SerialPorts() = default;
    /// Ports of USB devices, sorted by path. Fast enough to call it every second. From any
    /// thread.
    virtual std::vector<SerialPort> list() = 0;
    /// Whether this user may open the port; it is not opened, so a hub on it notices nothing.
    virtual base::Result<> check(const SerialPort& port) = 0;
    virtual std::unique_ptr<Transport> transport(const SerialPort& port) = 0;
};

std::unique_ptr<SerialPorts> systemSerialPorts();

/// A hub that says over Bluetooth that it is there.
struct BleDevice
{
    /// "AA:BB:CC:DD:EE:FF"
    std::string address;
    std::string name;
    /// In dBm, about -30 (close) to -100 (far away).
    std::optional<int> signal;

    friend bool operator==(const BleDevice&, const BleDevice&) = default;
};

class Bluetooth
{
  public:
    virtual ~Bluetooth() = default;
    /// Whether this computer has Bluetooth and it is switched on. Blocking, but short.
    virtual base::Result<> check(std::stop_token stop) = 0;
    /// Looks for hubs until a stop is requested. Calls `found` from some thread for each one,
    /// again when something changes. Returns early only with an error.
    virtual base::Result<> scan(std::function<void(const BleDevice& device)> found, std::stop_token stop) = 0;
    /// `name` is only for messages. Opening it looks for the device if necessary.
    virtual std::unique_ptr<Transport> transport(const std::string& address, const std::string& name) = 0;
};

std::unique_ptr<Bluetooth> systemBluetooth();

/// Service of the hub, a serial line over Bluetooth ("Nordic UART").
inline constexpr std::string_view kBleService = "6e400001-b5a3-f393-e0a9-e50e24dcca9e";
/// Characteristic that takes what is sent to the hub.
inline constexpr std::string_view kBleToHub = "6e400002-b5a3-f393-e0a9-e50e24dcca9e";
/// Characteristic that notifies about what the hub sends.
inline constexpr std::string_view kBleFromHub = "6e400003-b5a3-f393-e0a9-e50e24dcca9e";

/// Bytes that fit into one write when both sides have agreed on packets of `mtu` bytes. Three are
/// for the protocol, and no value is longer than 512 bytes, however large the packets are.
constexpr std::size_t blePayload(std::size_t mtu)
{
    return mtu < 23 + 1 ? 20 : mtu > 515 ? 512 : mtu - 3;
}

/// Whether an advertisement is that of a hub. Since version 1.3 hubs have data of their own in
/// it (company 0xFFFF, "B2"), because the user chooses the name; older ones have a fixed name.
bool isHubAdvertisement(std::string_view name, const std::map<std::uint16_t, Bytes>& manufacturerData);

} // namespace b2op::device
