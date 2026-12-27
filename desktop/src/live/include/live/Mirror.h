#pragma once

#include "base/Json.h"
#include "device/Board.h"
#include "device/Messages.h"

// The hub's state as a live program reads it (src/run/live/mirror.ts): buttons as bits in the
// order center, up, down, left, right; ports by index 0..5; lists for angles, battery, motion.
namespace b2op::live
{

/// What changed in a live frame, as a mirror patch; presses as button names.
base::Json mirrorPatch(const device::LiveFrame& frame, const device::BoardProfile& profile);
/// The whole state, for the program's start.
base::Json mirrorOf(const device::LiveFrame& state, const device::BoardProfile& profile);

} // namespace b2op::live
