#pragma once

#include "base/Result.h"

#include <systemd/sd-bus.h>

#include <chrono>
#include <memory>
#include <string>
#include <utility>

// D-Bus through libsystemd, which is loaded when it is needed: the program also starts on
// systems without it, and only Bluetooth is missing there.
namespace b2op::device::dbus
{

#define B2OP_SD_BUS_FUNCTIONS(X)                                                                                       \
    X(sd_bus_open_system)                                                                                              \
    X(sd_bus_flush_close_unref)                                                                                        \
    X(sd_bus_get_fd)                                                                                                   \
    X(sd_bus_get_events)                                                                                               \
    X(sd_bus_process)                                                                                                  \
    X(sd_bus_wait)                                                                                                     \
    X(sd_bus_call)                                                                                                     \
    X(sd_bus_call_async)                                                                                               \
    X(sd_bus_send)                                                                                                     \
    X(sd_bus_flush)                                                                                                    \
    X(sd_bus_message_set_expect_reply)                                                                                 \
    X(sd_bus_add_match)                                                                                                \
    X(sd_bus_error_free)                                                                                               \
    X(sd_bus_message_new_method_call)                                                                                  \
    X(sd_bus_message_unref)                                                                                            \
    X(sd_bus_message_append)                                                                                           \
    X(sd_bus_message_append_array)                                                                                     \
    X(sd_bus_message_read)                                                                                             \
    X(sd_bus_message_read_basic)                                                                                       \
    X(sd_bus_message_read_array)                                                                                       \
    X(sd_bus_message_enter_container)                                                                                  \
    X(sd_bus_message_exit_container)                                                                                   \
    X(sd_bus_message_peek_type)                                                                                        \
    X(sd_bus_message_skip)                                                                                             \
    X(sd_bus_message_get_path)                                                                                         \
    X(sd_bus_message_get_member)                                                                                       \
    X(sd_bus_message_get_error)                                                                                        \
    X(sd_bus_slot_unref)

struct Library
{
#define B2OP_POINTER(name) decltype(&::name) name = nullptr;
    B2OP_SD_BUS_FUNCTIONS(B2OP_POINTER)
#undef B2OP_POINTER

    /// Null if it is not there or too old.
    static const Library* get();
};

struct FreeBus
{
    void operator()(sd_bus* bus) const { Library::get()->sd_bus_flush_close_unref(bus); }
};
struct FreeMessage
{
    void operator()(sd_bus_message* message) const { Library::get()->sd_bus_message_unref(message); }
};
struct FreeSlot
{
    void operator()(sd_bus_slot* slot) const { Library::get()->sd_bus_slot_unref(slot); }
};
using BusPointer = std::unique_ptr<sd_bus, FreeBus>;
using Message = std::unique_ptr<sd_bus_message, FreeMessage>;
using Slot = std::unique_ptr<sd_bus_slot, FreeSlot>;

} // namespace b2op::device::dbus
