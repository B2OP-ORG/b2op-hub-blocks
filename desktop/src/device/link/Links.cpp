#include "device/Links.h"

#include <fmt/format.h>

namespace b2op::device
{

std::string SerialPort::id() const
{
    const std::string device = fmt::format("usb:{:04x}:{:04x}:{}", vendorId, productId, serialNumber);
    return isEspressif() && !serialNumber.empty() ? device : device + "@" + location;
}

bool isHubAdvertisement(std::string_view name, const std::map<std::uint16_t, Bytes>& manufacturerData)
{
    const auto data = manufacturerData.find(0xFFFF);
    return (data != manufacturerData.end() && asText(data->second).starts_with("B2")) || name.starts_with("B2OP") ||
           name.starts_with("Hub");
}

} // namespace b2op::device
