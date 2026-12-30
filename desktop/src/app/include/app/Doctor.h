#pragma once

#include "base/Paths.h"
#include "base/ToolLocator.h"
#include "device/Links.h"

#include <string>

namespace b2op::app
{

/// Text for --doctor, meant to be pasted into problem reports: English, plain columns.
/// `bluetooth` and `serial` may be null.
std::string doctorReport(const base::Paths& paths, const base::ToolLocator::Options& tools, device::Bluetooth* bluetooth = nullptr,
                         device::SerialPorts* serial = nullptr);

} // namespace b2op::app
