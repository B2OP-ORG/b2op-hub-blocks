#include "device/KnownDevices.h"

#include "base/Json.h"
#include "base/Log.h"

#include <algorithm>

namespace b2op::device
{

namespace
{

constexpr std::size_t kMaxDevices = 50;

template <class Match>
const KnownDevice* findIf(const std::vector<KnownDevice>& devices, Match match)
{
    const auto found = std::ranges::find_if(devices, match);
    return found == devices.end() ? nullptr : &*found;
}

} // namespace

KnownDevices::KnownDevices(std::filesystem::path file) : m_file(std::move(file))
{
    if (m_file.empty() || !std::filesystem::exists(m_file))
        return;
    const base::Result<base::Json> json = base::readJsonFile(m_file);
    if (!json || !json->is_array())
    {
        // Nothing the user would miss: the hubs are known again as soon as they connect.
        base::log::warning("List of known hubs not used: {}", json ? "no list" : json.error().detail);
        return;
    }
    for (const base::Json& entry : *json)
    {
        if (!entry.is_object())
            continue;
        const auto text = [&](const char* name) {
            const auto found = entry.find(name);
            return found != entry.end() && found->is_string() ? found->get<std::string>() : std::string();
        };
        KnownDevice device{.key = text("key"),
                           .chipId = text("chipId"),
                           .name = text("name"),
                           .model = text("model"),
                           .link = text("link") == "ble" ? LinkKind::Bluetooth : LinkKind::Serial,
                           .serialId = text("serialId"),
                           .bleAddress = text("bleAddress")};
        if (const auto seen = entry.find("lastSeen"); seen != entry.end() && seen->is_number_integer())
            device.lastSeen = seen->get<long long>();
        if (!device.key.empty() && !find(device.key))
            m_devices.push_back(std::move(device));
    }
}

const KnownDevice* KnownDevices::find(std::string_view key) const
{
    return findIf(m_devices, [&](const KnownDevice& device) { return device.key == key; });
}

const KnownDevice* KnownDevices::findSerial(std::string_view serialId) const
{
    return findIf(m_devices, [&](const KnownDevice& device) { return device.serialId == serialId; });
}

const KnownDevice* KnownDevices::findBle(std::string_view address) const
{
    return findIf(m_devices, [&](const KnownDevice& device) { return device.bleAddress == address; });
}

void KnownDevices::remember(KnownDevice device)
{
    if (const KnownDevice* old = find(device.key))
    {
        if (device.serialId.empty())
            device.serialId = old->serialId;
        if (device.bleAddress.empty())
            device.bleAddress = old->bleAddress;
    }
    std::erase_if(m_devices, [&](const KnownDevice& old) { return old.key == device.key; });
    // A port or address belongs to the hub that was found there last.
    for (KnownDevice& other : m_devices)
    {
        if (!device.serialId.empty() && other.serialId == device.serialId)
            other.serialId.clear();
        if (!device.bleAddress.empty() && other.bleAddress == device.bleAddress)
            other.bleAddress.clear();
    }
    m_devices.insert(m_devices.begin(), std::move(device));
    if (m_devices.size() > kMaxDevices)
        m_devices.resize(kMaxDevices);
    save();
}

void KnownDevices::rename(std::string_view key, std::string name)
{
    const auto found = std::ranges::find(m_devices, key, &KnownDevice::key);
    if (found == m_devices.end() || found->name == name)
        return;
    found->name = std::move(name);
    save();
}

void KnownDevices::forget(std::string_view key)
{
    if (std::erase_if(m_devices, [&](const KnownDevice& device) { return device.key == key; }) > 0)
        save();
}

void KnownDevices::save() const
{
    if (m_file.empty())
        return;
    base::Json json = base::Json::array();
    for (const KnownDevice& device : m_devices)
    {
        json.push_back({{"key", device.key},
                        {"chipId", device.chipId},
                        {"name", device.name},
                        {"model", device.model},
                        {"link", device.link == LinkKind::Bluetooth ? "ble" : "usb"},
                        {"serialId", device.serialId},
                        {"bleAddress", device.bleAddress},
                        {"lastSeen", device.lastSeen}});
    }
    if (const base::Result<> written = base::writeJsonFile(m_file, json); !written)
        base::log::warning("List of known hubs not saved: {}", written.error().detail);
}

} // namespace b2op::device
