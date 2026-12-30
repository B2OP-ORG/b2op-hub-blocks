#pragma once

#include "base/Result.h"

// Translation keys of the errors this module reports, see base/ErrorKeys.h.
namespace b2op::device::errors
{

// The connection
inline constexpr const char* kLost = "desktop.deviceErrors.lost";
inline constexpr const char* kNoAnswer = "desktop.deviceErrors.noAnswer";
inline constexpr const char* kNoHello = "desktop.deviceErrors.noHello";
inline constexpr const char* kNoBoardCaps = "deviceErrors.noBoardCaps";
inline constexpr const char* kHubTooOld = "desktop.deviceErrors.hubTooOld"; // {{version}} {{needed}}
inline constexpr const char* kAppTooOld = "desktop.deviceErrors.appTooOld"; // {{version}}
inline constexpr const char* kAlreadyConnected = "runs.alreadyConnected";   // {{name}}
/// Stopped by the user: nothing to complain about.
inline constexpr const char* kCancelled = "desktop.deviceErrors.cancelled";

// Requests
/// {{message}} is the hub's own text.
inline constexpr const char* kHub = "desktop.deviceErrors.hub";
inline constexpr const char* kUnsupported = "desktop.deviceErrors.unsupported"; // {{feature}}
inline constexpr const char* kBadAnswer = "desktop.deviceErrors.badAnswer";
inline constexpr const char* kIncomplete = "desktop.deviceErrors.incomplete";
inline constexpr const char* kPathTooLong = "desktop.deviceErrors.pathTooLong";
inline constexpr const char* kNameTooLong = "deviceErrors.nameTooLong"; // {{max}}
inline constexpr const char* kOutsideCard = "desktop.deviceErrors.outsideCard";
/// A program on the hub has the file open, or one in the folder.
inline constexpr const char* kFileInUse = "desktop.deviceErrors.fileInUse";
/// There is something with this name already.
inline constexpr const char* kNameTaken = "desktop.deviceErrors.nameTaken";
/// The file, or the item of the trash.
inline constexpr const char* kFileGone = "desktop.deviceErrors.fileGone";
inline constexpr const char* kNoCard = "desktop.deviceErrors.noCard";
inline constexpr const char* kHubFull = "desktop.deviceErrors.hubFull";

// Serial ports
inline constexpr const char* kPortDenied = "desktop.deviceErrors.portDenied"; // {{port}}
inline constexpr const char* kPortBusy = "desktop.deviceErrors.portBusy";     // {{port}}
inline constexpr const char* kPortGone = "desktop.deviceErrors.portGone";     // {{port}}
inline constexpr const char* kPortFailed = "desktop.deviceErrors.portFailed"; // {{port}}

// Bluetooth
inline constexpr const char* kNoBluetooth = "desktop.deviceErrors.noBluetooth";
inline constexpr const char* kNoAdapter = "desktop.deviceErrors.noAdapter";
inline constexpr const char* kBluetoothOff = "desktop.deviceErrors.bluetoothOff";
inline constexpr const char* kBluetoothDenied = "desktop.deviceErrors.bluetoothDenied";
inline constexpr const char* kBluetoothFailed = "desktop.deviceErrors.bluetoothFailed";
inline constexpr const char* kNotInBuild = "desktop.deviceErrors.notInBuild";
inline constexpr const char* kHubNotFound = "desktop.deviceErrors.hubNotFound";
inline constexpr const char* kNoHubService = "desktop.deviceErrors.noHubService";

inline bool isCancelled(const base::Error& error)
{
    return error.key == kCancelled;
}

/// The device answered, but this program cannot work with it. Trying again does not help.
inline bool isRefusal(const base::Error& error)
{
    return error.key == kNoHello || error.key == kNoBoardCaps || error.key == kHubTooOld || error.key == kAppTooOld;
}

} // namespace b2op::device::errors
