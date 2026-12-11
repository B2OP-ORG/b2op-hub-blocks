#pragma once

#include "base/Result.h"
#include "device/Bytes.h"

#include <cstddef>
#include <functional>
#include <stop_token>
#include <string>

namespace b2op::device
{

enum class LinkKind
{
    Serial,
    Bluetooth,
    Simulated,
};

/// A link to a device that moves bytes. It has a thread of its own for what arrives.
class Transport
{
  public:
    struct Callbacks
    {
        /// Bytes as they arrive, in pieces of any size.
        std::function<void(ByteView bytes)> data;
        /// The link broke. Called at most once, and not for close().
        std::function<void()> lost;
    };

    virtual ~Transport() = default;
    Transport() = default;
    Transport(const Transport&) = delete;
    Transport& operator=(const Transport&) = delete;

    virtual LinkKind kind() const = 0;
    /// What the system calls the device: "ttyUSB0", the name in the advertisement.
    virtual std::string name() const = 0;

    /// The link may begin with old data. USB-serial converters such as the CP2102 keep what a
    /// board sent while nobody had the port open, and some send it over and over, much faster
    /// than the board could, until the board sends something new.
    virtual bool mayReplay() const { return false; }

    /// Blocks. The callbacks may be called before it returns, from the transport's thread.
    virtual base::Result<> open(Callbacks callbacks, std::stop_token stop) = 0;
    /// After this, no callback runs any more. Not allowed inside a callback.
    virtual void close() = 0;

    /// Blocks until the bytes are on their way. They arrive complete and in order.
    virtual base::Result<> write(ByteView bytes) = 0;

    /// Whether writeFast() exists.
    virtual bool hasFastWrite() const { return false; }
    /// Bluetooth write without acknowledgement: much faster, but the piece may get lost or
    /// overtake others. It must be a whole frame of at most maxPayload() bytes, because the
    /// hub cannot put pieces of a frame back in order.
    virtual base::Result<> writeFast(ByteView bytes) { return write(bytes); }

    /// The fast way loses data on this link: write() should not use it either.
    virtual void useAcknowledgedWrites() {}

    /// Longest writeFast(), or 0 if the system does not tell.
    virtual std::size_t maxPayload() const { return 0; }
    /// What the hub says instead.
    virtual void setMaxPayload(std::size_t) {}
};

} // namespace b2op::device
