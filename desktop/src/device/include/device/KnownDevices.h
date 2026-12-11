#pragma once

#include "base/Result.h"
#include "device/Transport.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace b2op::device
{

/// A hub that was connected before.
struct KnownDevice
{
    std::string key;
    std::string chipId;
    /// What the user calls it.
    std::string name;
    /// "B2OP Hub"
    std::string model;
    /// How it was connected last.
    LinkKind link = LinkKind::Serial;
    /// SerialPort::id(), or empty.
    std::string serialId;
    /// Bluetooth address, or empty.
    std::string bleAddress;
    /// Seconds since 1970.
    long long lastSeen = 0;
};

/// The list of them in the app's data folder, newest first. Written at every change.
class KnownDevices
{
  public:
    /// No file: kept in memory only.
    explicit KnownDevices(std::filesystem::path file);

    const std::vector<KnownDevice>& all() const { return m_devices; }
    const KnownDevice* find(std::string_view key) const;
    const KnownDevice* findSerial(std::string_view serialId) const;
    const KnownDevice* findBle(std::string_view address) const;

    /// Moves it to the front. Addresses that are empty keep their old value, so that a hub
    /// used over both links is found over both.
    void remember(KnownDevice device);
    void rename(std::string_view key, std::string name);
    void forget(std::string_view key);

  private:
    void save() const;

    std::filesystem::path m_file;
    std::vector<KnownDevice> m_devices;
};

} // namespace b2op::device
