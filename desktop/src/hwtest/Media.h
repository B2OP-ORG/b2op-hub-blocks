#pragma once

#include "device/Bytes.h"

namespace b2op::hwtest
{

/// A WAV file with a tone, 8 kHz, 16 bits, mono.
device::Bytes toneFile(double hertz, int milliseconds);
/// A MIDI file with three notes, less than a second long.
device::Bytes notesFile();
/// A video that fits the hub's screen: red, green and blue for 0.2 s each, without sound.
/// Compressed with gzip, which the hub's Python can open.
device::Bytes videoFileCompressed();

} // namespace b2op::hwtest
