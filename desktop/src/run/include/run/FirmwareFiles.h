#pragma once

#include <set>
#include <string>
#include <string_view>

// Files the firmware build puts on the flash file system. Boards without an SD card keep one
// project in / next to them; replacing or opening that project leaves them alone. Ported from
// src/device/firmwareFs.ts; the list is src/device/firmwareFs.json, built in.
namespace b2op::run
{

/// Absolute paths on the hub: "/lib/mpu6050.mpy", …
const std::set<std::string, std::less<>>& firmwareFiles();
/// Folders holding firmware files at any depth: "/lib", "/lib/dfrobot", …
const std::set<std::string, std::less<>>& firmwareFolders();

bool isFirmwareFile(std::string_view path);
/// The folder must stay; only other things in it may go.
bool holdsFirmwareFiles(std::string_view folder);

} // namespace b2op::run
