#pragma once

#include "device/ErrorKeys.h"
#include "device/Links.h"
#include "device/MockHub.h"

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace b2op::test
{

/// A simulated hub behind a link that claims to be another kind.
class FakeTransport final : public device::Transport
{
  public:
    FakeTransport(device::LinkKind kind, std::string name, std::shared_ptr<device::MockHub> hub)
        : m_kind(kind), m_name(std::move(name)), m_inner(hub ? std::make_unique<device::MockTransport>(hub) : nullptr)
    {
    }
    device::LinkKind kind() const override { return m_kind; }
    std::string name() const override { return m_name; }
    base::Result<> open(Callbacks callbacks, std::stop_token stop) override
    {
        if (!m_inner)
        {
            // As if it was out of range: takes time, and can be given up.
            for (int i = 0; i < 20 && !stop.stop_requested(); ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            return base::fail(device::errors::kHubNotFound, "Nobody is there");
        }
        return m_inner->open(std::move(callbacks), std::move(stop));
    }
    void close() override
    {
        if (m_inner)
            m_inner->close();
    }
    base::Result<> write(device::ByteView bytes) override { return m_inner->write(bytes); }
    bool hasFastWrite() const override { return m_kind == device::LinkKind::Bluetooth; }
    base::Result<> writeFast(device::ByteView bytes) override { return m_inner->writeFast(bytes); }
    std::size_t maxPayload() const override { return m_inner->maxPayload(); }

  private:
    device::LinkKind m_kind;
    std::string m_name;
    std::unique_ptr<device::MockTransport> m_inner;
};

/// What is plugged in and what is in range, changed by the test.
struct FakeWorld
{
    void plug(const std::string& path, std::shared_ptr<device::MockHub> hub, std::string serial = "S1")
    {
        const std::lock_guard lock(mutex);
        device::SerialPort port{.path = path, .product = "USB " + path, .vendorId = 0x303A, .productId = 0x1001};
        port.serialNumber = std::move(serial);
        ports[path] = {port, std::move(hub)};
    }
    void unplug(const std::string& path)
    {
        std::shared_ptr<device::MockHub> hub;
        {
            const std::lock_guard lock(mutex);
            hub = ports[path].second;
            ports.erase(path);
        }
        if (hub)
            hub->breakLink();
    }
    void setInRange(const std::string& address, std::shared_ptr<device::MockHub> hub)
    {
        const std::lock_guard lock(mutex);
        inRange[address] = std::move(hub);
    }

    std::mutex mutex;
    std::map<std::string, std::pair<device::SerialPort, std::shared_ptr<device::MockHub>>> ports;
    std::map<std::string, std::shared_ptr<device::MockHub>> inRange;
    std::optional<base::Error> bluetoothError;
    /// Ports that may not be opened, by path.
    std::map<std::string, base::Error> portErrors;
    std::atomic<int> opened = 0;
    std::atomic<int> scans = 0;
};

class FakeSerialPorts final : public device::SerialPorts
{
  public:
    explicit FakeSerialPorts(std::shared_ptr<FakeWorld> world) : m_world(std::move(world)) {}
    std::vector<device::SerialPort> list() override
    {
        const std::lock_guard lock(m_world->mutex);
        std::vector<device::SerialPort> result;
        for (const auto& [path, port] : m_world->ports)
            result.push_back(port.first);
        return result;
    }
    base::Result<> check(const device::SerialPort& port) override
    {
        const std::lock_guard lock(m_world->mutex);
        const auto denied = m_world->portErrors.find(port.path);
        return denied == m_world->portErrors.end() ? base::Result<>{} : std::unexpected(denied->second);
    }
    std::unique_ptr<device::Transport> transport(const device::SerialPort& port) override
    {
        const std::lock_guard lock(m_world->mutex);
        ++m_world->opened;
        const auto found = m_world->ports.find(port.path);
        return std::make_unique<FakeTransport>(device::LinkKind::Serial, port.path,
                                               found == m_world->ports.end() ? nullptr : found->second.second);
    }

  private:
    std::shared_ptr<FakeWorld> m_world;
};

class FakeBluetooth final : public device::Bluetooth
{
  public:
    explicit FakeBluetooth(std::shared_ptr<FakeWorld> world) : m_world(std::move(world)) {}
    base::Result<> check(std::stop_token) override
    {
        return m_world->bluetoothError ? base::Result<>(std::unexpected(*m_world->bluetoothError)) : base::Result<>{};
    }
    base::Result<> scan(std::function<void(const device::BleDevice&)> found, std::stop_token stop) override
    {
        ++m_world->scans;
        if (m_world->bluetoothError)
            return std::unexpected(*m_world->bluetoothError);
        while (!stop.stop_requested())
        {
            {
                const std::lock_guard lock(m_world->mutex);
                for (const auto& [address, hub] : m_world->inRange)
                {
                    if (hub)
                        found({address, hub->name(), -60});
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return {};
    }
    std::unique_ptr<device::Transport> transport(const std::string& address, const std::string& name) override
    {
        const std::lock_guard lock(m_world->mutex);
        ++m_world->opened;
        const auto found = m_world->inRange.find(address);
        return std::make_unique<FakeTransport>(device::LinkKind::Bluetooth, name,
                                               found == m_world->inRange.end() ? nullptr : found->second);
    }

  private:
    std::shared_ptr<FakeWorld> m_world;
};

} // namespace b2op::test
