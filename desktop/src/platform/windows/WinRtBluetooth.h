#pragma once

// The headers for Bluetooth through the Windows Runtime, as COM interfaces. CMake compiles this
// file to find out whether the compiler has all of them.

// clang-format off
#ifdef __MINGW32__
// Two definitions of the same thing in MinGW's windows.foundation.h: "boolean" and "BYTE" are
// one type. Nothing here needs either of them.
#define ____FIReference_1_boolean_INTERFACE_DEFINED__
#endif
#include <windows.h>
#include <roapi.h>
#include <winstring.h>
#include <robuffer.h>
#include <windows.devices.bluetooth.h>
#include <windows.devices.bluetooth.advertisement.h>
#include <windows.devices.bluetooth.genericattributeprofile.h>
#include <windows.devices.radios.h>
#include <windows.storage.streams.h>
#include <wrl/client.h>
// clang-format on
