#pragma once

// Translation keys of the errors of the firmware updater. Every key needs a catalog entry.
namespace b2op::firmware::errors
{

inline constexpr const char* kBadCatalog = "desktop.firmware.errors.badCatalog";     // {{url}}
inline constexpr const char* kBadManifest = "desktop.firmware.errors.badManifest";   // {{url}}
inline constexpr const char* kChecksum = "desktop.firmware.errors.checksum";         // {{file}}
inline constexpr const char* kSize = "desktop.firmware.errors.size";                 // {{file}}
inline constexpr const char* kWrongChip = "desktop.firmware.errors.wrongChip";       // {{found}} {{expected}}
inline constexpr const char* kNoChip = "desktop.firmware.errors.noChip";             // {{port}}
inline constexpr const char* kFlashFailed = "desktop.firmware.errors.flashFailed";   // {{error}}
inline constexpr const char* kEsptoolVersion = "desktop.firmware.errors.esptoolVersion"; // {{version}}
inline constexpr const char* kNoWheels = "desktop.firmware.errors.noWheels";         // {{python}}
inline constexpr const char* kNotBack = "desktop.firmware.errors.notBack";           //
inline constexpr const char* kOldVersion = "desktop.firmware.errors.oldVersion";     // {{found}} {{expected}}

} // namespace b2op::firmware::errors
