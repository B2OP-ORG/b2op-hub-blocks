// Bluetooth through BlueZ, the Bluetooth service of Linux. Its D-Bus interface is described in
// doc/org.bluez.*.rst of https://github.com/bluez/bluez.

#include "SdBus.h"

#include "device/ErrorKeys.h"
#include "device/Links.h"

#include "base/Log.h"

#include <fcntl.h>
#include <fmt/format.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>

namespace b2op::device
{

namespace log = base::log;
using namespace std::chrono_literals;
using base::fail;
using base::Result;
using dbus::Library;
using dbus::Message;
using Clock = std::chrono::steady_clock;

namespace
{

constexpr const char* kBluez = "org.bluez";
constexpr const char* kAdapter = "org.bluez.Adapter1";
constexpr const char* kDevice = "org.bluez.Device1";
constexpr const char* kCharacteristic = "org.bluez.GattCharacteristic1";
constexpr const char* kProperties = "org.freedesktop.DBus.Properties";
constexpr const char* kObjectManager = "org.freedesktop.DBus.ObjectManager";

const Library& library()
{
    return *Library::get();
}

// ── Objects of BlueZ ─────────────────────────────────────────────────────────────────────

/// The properties this program needs, of adapters, devices and characteristics.
struct Object
{
    bool isAdapter = false;
    bool isDevice = false;
    bool isCharacteristic = false;

    std::string address;
    std::string name;
    std::string uuid;
    std::optional<int> signal;
    std::map<std::uint16_t, Bytes> manufacturerData;
    std::optional<bool> powered;
    std::optional<bool> connected;
    std::optional<bool> resolved;
    /// A notification.
    std::optional<Bytes> value;
};
using Objects = std::map<std::string, Object>;

std::string readText(sd_bus_message* message)
{
    const char* text = nullptr;
    return library().sd_bus_message_read_basic(message, 's', &text) > 0 && text ? text : "";
}

Bytes readByteArray(sd_bus_message* message)
{
    const void* data = nullptr;
    std::size_t size = 0;
    if (library().sd_bus_message_read_array(message, 'y', &data, &size) < 0)
        return {};
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    return {bytes, bytes + size};
}

/// Calls `entry` for each {key: variant} of a dictionary. It is called inside the variant and
/// reads the value if it wants to.
template <class ReadKey, class Entry>
void readDictionary(sd_bus_message* message, const char* entryType, ReadKey readKey, Entry entry)
{
    const Library& bus = library();
    if (bus.sd_bus_message_enter_container(message, 'a', fmt::format("{{{}}}", entryType).c_str()) < 0)
        return;
    while (bus.sd_bus_message_enter_container(message, 'e', entryType) > 0)
    {
        const auto key = readKey(message);
        const char* contents = nullptr;
        char type = 0;
        if (bus.sd_bus_message_peek_type(message, &type, &contents) > 0 && type == 'v')
        {
            const std::string signature = contents ? contents : "";
            if (!entry(key, signature))
                bus.sd_bus_message_skip(message, "v");
        }
        bus.sd_bus_message_exit_container(message);
    }
    bus.sd_bus_message_exit_container(message);
}

/// a{sv}
void readProperties(sd_bus_message* message, Object& object)
{
    const Library& bus = library();
    readDictionary(message, "sv", readText, [&](const std::string& key, const std::string& signature) {
        const auto inside = [&](auto read) {
            bus.sd_bus_message_enter_container(message, 'v', signature.c_str());
            read();
            bus.sd_bus_message_exit_container(message);
            return true;
        };
        const auto flag = [&](std::optional<bool>& target) {
            return inside([&] {
                int value = 0;
                if (bus.sd_bus_message_read_basic(message, 'b', &value) > 0)
                    target = value != 0;
            });
        };
        if (signature == "s")
        {
            std::string* const target = key == "Address" ? &object.address
                                        : key == "Name"  ? &object.name
                                        : key == "UUID"  ? &object.uuid
                                                         : nullptr;
            return target && inside([&] { *target = readText(message); });
        }
        if (key == "Powered" && signature == "b")
            return flag(object.powered);
        if (key == "Connected" && signature == "b")
            return flag(object.connected);
        if (key == "ServicesResolved" && signature == "b")
            return flag(object.resolved);
        if (key == "RSSI" && signature == "n")
            return inside([&] {
                std::int16_t value = 0;
                if (bus.sd_bus_message_read_basic(message, 'n', &value) > 0)
                    object.signal = value;
            });
        if (key == "Value" && signature == "ay")
            return inside([&] { object.value = readByteArray(message); });
        if (key == "ManufacturerData" && signature == "a{qv}")
            return inside([&] {
                object.manufacturerData.clear();
                const auto readCompany = [&](sd_bus_message* m) {
                    std::uint16_t company = 0;
                    bus.sd_bus_message_read_basic(m, 'q', &company);
                    return company;
                };
                readDictionary(message, "qv", readCompany, [&](std::uint16_t company, const std::string& type) {
                    if (type != "ay")
                        return false;
                    bus.sd_bus_message_enter_container(message, 'v', "ay");
                    object.manufacturerData[company] = readByteArray(message);
                    bus.sd_bus_message_exit_container(message);
                    return true;
                });
            });
        return false;
    });
}

/// a{sa{sv}}: the interfaces of one object with their properties.
void readInterfaces(sd_bus_message* message, Object& object)
{
    const Library& bus = library();
    if (bus.sd_bus_message_enter_container(message, 'a', "{sa{sv}}") < 0)
        return;
    while (bus.sd_bus_message_enter_container(message, 'e', "sa{sv}") > 0)
    {
        const std::string interface = readText(message);
        object.isAdapter = object.isAdapter || interface == kAdapter;
        object.isDevice = object.isDevice || interface == kDevice;
        object.isCharacteristic = object.isCharacteristic || interface == kCharacteristic;
        if (interface == kAdapter || interface == kDevice || interface == kCharacteristic)
            readProperties(message, object);
        else
            bus.sd_bus_message_skip(message, "a{sv}");
        bus.sd_bus_message_exit_container(message);
    }
    bus.sd_bus_message_exit_container(message);
}

// ── Connection to the bus ────────────────────────────────────────────────────────────────

/// A connection to D-Bus, for one thread at a time, with a picture of BlueZ's objects.
class Bus
{
  public:
    /// Called after the picture has changed, with the object and what is new.
    std::function<void(const std::string& path, const Object& changes)> onChange;

    Objects objects;

    /// Opens the bus, reads all objects and follows their changes from then on.
    Result<> open()
    {
        if (!Library::get())
            return fail(errors::kNoBluetooth, "libsystemd is missing");
        sd_bus* bus = nullptr;
        if (const int result = library().sd_bus_open_system(&bus); result < 0)
            return fail(errors::kNoBluetooth, fmt::format("No system bus: {}", std::strerror(-result)));
        m_bus.reset(bus);
        for (const char* interface : {kProperties, kObjectManager})
        {
            sd_bus_slot* slot = nullptr;
            const std::string rule = fmt::format("type='signal',sender='{}',interface='{}'", kBluez, interface);
            if (library().sd_bus_add_match(bus, &slot, rule.c_str(), handleSignal, this) >= 0)
                m_matches.emplace_back(slot);
        }
        const Result<Message> answer = call(method("/", kObjectManager, "GetManagedObjects"));
        if (!answer)
            return fail(answer.error());
        sd_bus_message* const message = answer->get();
        library().sd_bus_message_enter_container(message, 'a', "{oa{sa{sv}}}");
        while (library().sd_bus_message_enter_container(message, 'e', "oa{sa{sv}}") > 0)
        {
            const char* path = nullptr;
            library().sd_bus_message_read_basic(message, 'o', &path);
            readInterfaces(message, objects[path ? path : ""]);
            library().sd_bus_message_exit_container(message);
        }
        return {};
    }

    /// Path of the adapter to use, or why there is none.
    Result<std::string> adapter() const
    {
        bool off = false;
        for (const auto& [path, object] : objects)
        {
            if (!object.isAdapter)
                continue;
            if (object.powered.value_or(false))
                return path;
            off = true;
        }
        if (off)
            return fail(errors::kBluetoothOff, "The adapter has no power");
        return fail(errors::kNoAdapter, "BlueZ knows no adapter");
    }

    std::string deviceWithAddress(std::string_view address) const
    {
        for (const auto& [path, object] : objects)
        {
            if (object.isDevice && object.address == address)
                return path;
        }
        return {};
    }

    Message method(const std::string& path, const char* interface, const char* name) const
    {
        sd_bus_message* message = nullptr;
        library().sd_bus_message_new_method_call(m_bus.get(), &message, kBluez, path.c_str(), interface, name);
        return Message(message);
    }

    /// Waits for the answer without looking at anything else.
    Result<Message> call(const Message& message, std::chrono::microseconds timeout = 5s) const
    {
        sd_bus_error error = SD_BUS_ERROR_NULL;
        sd_bus_message* answer = nullptr;
        const int result = message ? library().sd_bus_call(m_bus.get(), message.get(),
                                                           static_cast<std::uint64_t>(timeout.count()), &error, &answer)
                                   : -ENOMEM;
        Result<Message> outcome = Message(answer);
        if (result < 0)
            outcome = fail(translate(error.name, error.message ? error.message : std::strerror(-result)));
        library().sd_bus_error_free(&error);
        return outcome;
    }

    /// Nobody waits for an answer.
    void send(const Message& message) const
    {
        library().sd_bus_message_set_expect_reply(message.get(), 0);
        library().sd_bus_send(m_bus.get(), message.get(), nullptr);
        library().sd_bus_flush(m_bus.get());
    }

    /// Waits for the answer and follows changes meanwhile. Gives up after a stop request.
    Result<> callPatiently(const Message& message, const std::stop_token& stop, Clock::duration timeout)
    {
        struct Pending
        {
            bool done = false;
            std::optional<base::Error> error;
        } pending;
        const auto answered = [](sd_bus_message* answer, void* data, sd_bus_error*) {
            auto& self = *static_cast<Pending*>(data);
            self.done = true;
            if (const sd_bus_error* error = library().sd_bus_message_get_error(answer))
                self.error = translate(error->name, error->message);
            return 0;
        };
        sd_bus_slot* slot = nullptr;
        const int sent = library().sd_bus_call_async(
            m_bus.get(), &slot, message.get(), answered, &pending,
            static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(timeout).count()));
        if (sent < 0)
            return fail(errors::kBluetoothFailed, std::strerror(-sent));
        const dbus::Slot guard(slot); // no answer after this function
        while (!pending.done)
        {
            if (stop.stop_requested())
                return fail(errors::kCancelled, "Cancelled");
            if (Result<> processed = process(50ms); !processed)
                return processed;
        }
        if (pending.error)
            return fail(std::move(*pending.error));
        return {};
    }

    /// Handles what has arrived, or waits for it.
    Result<> process(std::chrono::microseconds timeout) const
    {
        int result = 0;
        bool any = false;
        while ((result = library().sd_bus_process(m_bus.get(), nullptr)) > 0)
            any = true;
        if (result == 0 && !any)
            result = library().sd_bus_wait(m_bus.get(), static_cast<std::uint64_t>(timeout.count()));
        if (result < 0 && result != -EINTR)
            return fail(errors::kNoBluetooth, fmt::format("The system bus is gone: {}", std::strerror(-result)));
        return {};
    }

    /// Runs until something is true.
    Result<> waitFor(const std::function<bool()>& condition, const std::stop_token& stop, Clock::duration timeout,
                     base::Error late) const
    {
        const Clock::time_point end = Clock::now() + timeout;
        while (!condition())
        {
            if (stop.stop_requested())
                return fail(errors::kCancelled, "Cancelled");
            if (Clock::now() >= end)
                return fail(std::move(late));
            if (Result<> processed = process(50ms); !processed)
                return processed;
        }
        return {};
    }

    sd_bus* get() const { return m_bus.get(); }

  private:
    static base::Error translate(const char* name, const char* message)
    {
        const std::string_view code = name ? name : "";
        const std::string detail = fmt::format("{}: {}", code, message ? message : "");
        const auto is = [&](std::initializer_list<std::string_view> codes) {
            return std::ranges::find(codes, code) != codes.end();
        };
        const char* key = errors::kBluetoothFailed;
        if (is({"org.freedesktop.DBus.Error.ServiceUnknown", "org.freedesktop.DBus.Error.NameHasNoOwner"}))
            key = errors::kNoBluetooth;
        else if (is({"org.bluez.Error.NotReady"}))
            key = errors::kBluetoothOff;
        else if (is({"org.freedesktop.DBus.Error.AccessDenied"}))
            key = errors::kBluetoothDenied;
        else if (is({"org.freedesktop.DBus.Error.UnknownObject"}))
            key = errors::kHubNotFound;
        else if (is({"org.bluez.Error.NotConnected"}) || detail.ends_with("Not connected"))
            key = errors::kLost;
        return {key, detail, {}};
    }

    static int handleSignal(sd_bus_message* message, void* data, sd_bus_error*)
    {
        static_cast<Bus*>(data)->handleSignal(message);
        return 0;
    }

    void handleSignal(sd_bus_message* message)
    {
        const std::string_view member = library().sd_bus_message_get_member(message);
        if (member == "PropertiesChanged")
        {
            const char* path = library().sd_bus_message_get_path(message);
            const std::string interface = readText(message);
            if (interface != kAdapter && interface != kDevice && interface != kCharacteristic)
                return;
            Object changes;
            readProperties(message, changes);
            apply(path, changes);
        }
        else if (member == "InterfacesAdded")
        {
            const char* path = nullptr;
            library().sd_bus_message_read_basic(message, 'o', &path);
            Object changes;
            readInterfaces(message, changes);
            apply(path, changes);
        }
        else if (member == "InterfacesRemoved")
        {
            const char* path = nullptr;
            library().sd_bus_message_read_basic(message, 'o', &path);
            // Interfaces come and go one by one. Only these are the object itself.
            bool gone = false;
            library().sd_bus_message_enter_container(message, 'a', "s");
            for (std::string name = readText(message); !name.empty(); name = readText(message))
                gone = gone || name == kAdapter || name == kDevice || name == kCharacteristic;
            if (!gone)
                return;
            objects[path] = {.connected = false}; // the entry stays, because somebody may look at it
            if (onChange)
                onChange(path, {.connected = false});
        }
    }

    void apply(const std::string& path, const Object& changes)
    {
        Object& object = objects[path];
        object.isAdapter |= changes.isAdapter;
        object.isDevice |= changes.isDevice;
        object.isCharacteristic |= changes.isCharacteristic;
        const auto take = [](auto& old, const auto& now) {
            if (now != std::remove_cvref_t<decltype(now)>{})
                old = now;
        };
        take(object.address, changes.address);
        take(object.name, changes.name);
        take(object.uuid, changes.uuid);
        take(object.signal, changes.signal);
        take(object.manufacturerData, changes.manufacturerData);
        take(object.powered, changes.powered);
        take(object.connected, changes.connected);
        take(object.resolved, changes.resolved);
        if (onChange)
            onChange(path, changes);
    }

    dbus::BusPointer m_bus;
    std::vector<dbus::Slot> m_matches;
};

/// Looks for devices as long as the bus is open.
Result<> startDiscovery(Bus& bus, const std::string& adapter)
{
    const Message filter = bus.method(adapter, kAdapter, "SetDiscoveryFilter");
    library().sd_bus_message_append(filter.get(), "a{sv}", 2, "Transport", "s", "le", "DuplicateData", "b", 1);
    if (const Result<Message> set = bus.call(filter); !set)
        log::debug("Bluetooth: no filter: {}", set.error().detail);
    const Result<Message> started = bus.call(bus.method(adapter, kAdapter, "StartDiscovery"));
    if (!started)
        return fail(started.error());
    return {};
}

// ── Transport ────────────────────────────────────────────────────────────────────────────

/// BlueZ ends a connection two seconds after the request. Nobody should have to wait for that,
/// except somebody who wants to connect the same hub again: the old request would end the new
/// connection.
class RecentDisconnects
{
  public:
    static void add(const std::string& address)
    {
        const std::lock_guard lock(s_mutex);
        s_times[address] = Clock::now();
    }
    static bool contains(const std::string& address)
    {
        const std::lock_guard lock(s_mutex);
        const auto time = s_times.find(address);
        return time != s_times.end() && Clock::now() - time->second < 4s;
    }

  private:
    static inline std::mutex s_mutex;
    static inline std::map<std::string, Clock::time_point> s_times;
};

class BleTransport final : public Transport
{
  public:
    BleTransport(std::string address, std::string name) : m_address(std::move(address)), m_name(std::move(name)) {}
    ~BleTransport() override { close(); }

    LinkKind kind() const override { return LinkKind::Bluetooth; }
    std::string name() const override { return m_name; }
    bool hasFastWrite() const override { return true; }
    std::size_t maxPayload() const override { return m_payload; }
    void setMaxPayload(std::size_t bytes) override { m_payload = blePayload(bytes + 3); }

    Result<> open(Callbacks callbacks, std::stop_token stop) override
    {
        if (Result<> opened = m_bus.open(); !opened)
            return opened;
        Result<std::string> adapter = m_bus.adapter();
        if (!adapter)
            return fail(std::move(adapter.error()));
        if (Result<> found = findDevice(*adapter, stop); !found)
            return found;

        if (RecentDisconnects::contains(m_address))
        {
            const auto gone = [&] { return !m_bus.objects[m_device].connected.value_or(false); };
            (void)m_bus.waitFor(gone, stop, 4s, {});
        }

        // BlueZ remembers the services of a hub that was switched off and on, and they do not
        // work any more. The first attempt clears them.
        Result<> connected = connect(stop);
        if (!connected && !errors::isCancelled(connected.error()) && connected.error().key != errors::kNoHubService)
        {
            log::debug("Bluetooth: {}, trying again", connected.error().detail);
            releaseAndDisconnect();
            for (int i = 0; i < 10 && !stop.stop_requested(); ++i)
                (void)m_bus.process(50ms);
            connected = connect(stop);
        }
        if (!connected)
        {
            releaseAndDisconnect();
            return connected;
        }
        if (m_name.empty() || m_name == m_address)
            m_name = m_bus.objects[m_device].name;
        log::debug("Bluetooth: connected, {} bytes per write, {} for writing, {} for reading", m_payload.load(),
                   m_writeSocket >= 0 ? "socket" : "D-Bus", m_notifySocket >= 0 ? "socket" : "D-Bus");

        m_wake = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        m_open = true;
        m_thread = std::jthread(
            [this, callbacks = std::move(callbacks)](const std::stop_token& stopping) { read(callbacks, stopping); });
        return {};
    }

    void close() override
    {
        if (!m_thread.joinable())
            return;
        m_thread.request_stop();
        const std::uint64_t one = 1;
        (void)!::write(m_wake, &one, sizeof one);
        m_thread.join();
        m_open = false;
        const std::lock_guard lock(m_mutex);
        releaseAndDisconnect(false);
        ::close(m_wake);
    }

    Result<> write(ByteView bytes) override
    {
        while (!bytes.empty())
        {
            const ByteView piece = bytes.first(std::min(bytes.size(), m_payload ? m_payload.load() : blePayload(0)));
            if (Result<> written = writePiece(piece, true); !written)
                return written;
            bytes = bytes.subspan(piece.size());
        }
        return {};
    }

    Result<> writeFast(ByteView bytes) override { return writePiece(bytes, false); }

    void useAcknowledgedWrites() override
    {
        // While BlueZ has given the socket away, it does not write in any other way.
        const std::lock_guard lock(m_mutex);
        closeSocket(m_writeSocket);
    }

  private:
    static void closeSocket(int& number)
    {
        if (number >= 0)
            ::close(number);
        number = -1;
    }

    Result<> findDevice(const std::string& adapter, const std::stop_token& stop)
    {
        m_device = m_bus.deviceWithAddress(m_address);
        if (!m_device.empty())
            return {};
        if (Result<> started = startDiscovery(m_bus, adapter); !started)
            return started;
        const Result<> found = m_bus.waitFor([&] { return !(m_device = m_bus.deviceWithAddress(m_address)).empty(); },
                                             stop, 10s, {errors::kHubNotFound, m_address + " was not found", {}});
        // Connecting works better when the adapter does nothing else.
        (void)m_bus.call(m_bus.method(adapter, kAdapter, "StopDiscovery"));
        return found;
    }

    Result<> connect(const std::stop_token& stop)
    {
        log::debug("Bluetooth: connecting {}", m_device);
        Object& device = m_bus.objects[m_device];
        if (!device.connected.value_or(false))
            device.resolved = false; // what is known is from the last time
        if (const Result<> connected = m_bus.callPatiently(m_bus.method(m_device, kDevice, "Connect"), stop, 20s);
            !connected)
        {
            // The usual answer for a device that is not there has no code of its own.
            base::Error error = connected.error();
            if (error.key == errors::kBluetoothFailed)
                error.key = errors::kHubNotFound;
            return fail(std::move(error));
        }
        const auto resolved = [&] { return device.resolved.value_or(false); };
        if (Result<> ready = m_bus.waitFor(resolved, stop, 10s,
                                           {errors::kBluetoothFailed, "The services are not found in time", {}});
            !ready)
            return ready;

        m_toHub.clear();
        m_fromHub.clear();
        for (const auto& [path, object] : m_bus.objects)
        {
            if (!object.isCharacteristic || !path.starts_with(m_device + "/"))
                continue;
            if (object.uuid == kBleToHub)
                m_toHub = path;
            else if (object.uuid == kBleFromHub)
                m_fromHub = path;
        }
        if (m_toHub.empty() || m_fromHub.empty())
            return fail(errors::kNoHubService, "The device has no Nordic UART service");

        // The sockets keep packets in order, which calls over D-Bus do not promise.
        m_payload = 0;
        if (!acquire(m_fromHub, "AcquireNotify", m_notifySocket))
        {
            const Result<Message> started = m_bus.call(m_bus.method(m_fromHub, kCharacteristic, "StartNotify"));
            if (!started)
                return fail(started.error());
        }
        acquire(m_toHub, "AcquireWrite", m_writeSocket);
        if (!device.connected.value_or(false))
            return fail(errors::kBluetoothFailed, "The link broke at once");
        return {};
    }

    bool acquire(const std::string& characteristic, const char* method, int& target)
    {
        const Message request = m_bus.method(characteristic, kCharacteristic, method);
        library().sd_bus_message_append(request.get(), "a{sv}", 0);
        const Result<Message> answer = m_bus.call(request);
        if (!answer)
        {
            log::debug("Bluetooth: {}: {}", method, answer.error().detail);
            if (answer.error().key == errors::kLost)
                m_bus.objects[m_device].connected = false;
            return false;
        }
        int number = -1;
        std::uint16_t mtu = 0;
        if (library().sd_bus_message_read(answer->get(), "hq", &number, &mtu) < 0)
            return false;
        // The message closes its own copy.
        target = ::fcntl(number, F_DUPFD_CLOEXEC, 3);
        if (mtu > 0)
            m_payload = blePayload(mtu);
        return target >= 0;
    }

    /// Also ends an attempt to connect that is still going on. BlueZ takes two seconds for it.
    void releaseAndDisconnect(bool wait = true)
    {
        closeSocket(m_notifySocket);
        closeSocket(m_writeSocket);
        if (m_device.empty() || !m_bus.get())
            return;
        const Message request = m_bus.method(m_device, kDevice, "Disconnect");
        if (wait)
            (void)m_bus.call(request, 3s);
        else
            m_bus.send(request);
        RecentDisconnects::add(m_address);
        m_bus.objects[m_device].resolved.reset();
    }

    Result<> writePiece(ByteView piece, bool acknowledged)
    {
        const std::lock_guard lock(m_mutex);
        if (!m_open)
            return fail(errors::kLost, "Not connected");
        if (m_writeSocket >= 0)
        {
            while (true)
            {
                if (::send(m_writeSocket, piece.data(), piece.size(), MSG_NOSIGNAL | MSG_DONTWAIT) >= 0)
                    return {};
                if (errno != EAGAIN && errno != EINTR)
                    return fail(errors::kLost, std::strerror(errno));
                constexpr int milliseconds = 3000;
                pollfd ready{m_writeSocket, POLLOUT, 0};
                if (::poll(&ready, 1, milliseconds) == 0)
                    return fail(errors::kNoAnswer, "BlueZ takes no data");
            }
        }
        // The thread that reads has the other connection to itself.
        if (!m_writeBus)
        {
            m_writeBus = std::make_unique<Bus>();
            if (Result<> opened = m_writeBus->open(); !opened)
                return opened;
        }
        const Message request = m_writeBus->method(m_toHub, kCharacteristic, "WriteValue");
        library().sd_bus_message_append_array(request.get(), 'y', piece.data(), piece.size());
        library().sd_bus_message_append(request.get(), "a{sv}", 1, "type", "s", acknowledged ? "request" : "command");
        // The hub may be out of buffers for a moment.
        for (const auto pause : {20ms, 50ms, 100ms})
        {
            const Result<Message> answer = m_writeBus->call(request);
            if (answer)
                return {};
            log::debug("Bluetooth: write: {}", answer.error().detail);
            std::this_thread::sleep_for(pause);
        }
        const Result<Message> answer = m_writeBus->call(request);
        if (!answer)
            return fail(answer.error());
        return {};
    }

    void read(const Callbacks& callbacks, const std::stop_token& stop)
    {
        bool lost = false;
        m_bus.onChange = [&](const std::string& path, const Object& changes) {
            if (path == m_device && changes.connected == false)
                lost = true;
            if (path == m_fromHub && changes.value && m_notifySocket < 0)
                callbacks.data(*changes.value);
        };
        std::uint8_t buffer[1024];
        while (!stop.stop_requested() && !lost)
        {
            if (!m_bus.process(0us))
                break;
            const int events = library().sd_bus_get_events(m_bus.get());
            pollfd wait[] = {{library().sd_bus_get_fd(m_bus.get()), static_cast<short>(std::max(events, 0)), 0},
                             {m_wake, POLLIN, 0},
                             {m_notifySocket, POLLIN, 0}}; // ignored by poll() if it is -1
            if (::poll(wait, 3, 1000) < 0 && errno != EINTR)
                break;
            if (!wait[2].revents)
                continue;
            const ssize_t count = ::recv(m_notifySocket, buffer, sizeof buffer, MSG_DONTWAIT);
            if (count > 0)
                callbacks.data({buffer, static_cast<std::size_t>(count)});
            else if (count == 0 || (errno != EAGAIN && errno != EINTR))
                break;
        }
        m_bus.onChange = nullptr;
        if (stop.stop_requested())
            return;
        m_open = false;
        callbacks.lost();
    }

    const std::string m_address;
    std::string m_name;
    Bus m_bus;
    std::string m_device;
    std::string m_toHub;
    std::string m_fromHub;
    std::atomic<std::size_t> m_payload = 0;
    int m_notifySocket = -1;
    int m_wake = -1;
    std::atomic<bool> m_open = false;

    std::mutex m_mutex; // for writing
    int m_writeSocket = -1;
    std::unique_ptr<Bus> m_writeBus;
    std::jthread m_thread;
};

// ── Scan ─────────────────────────────────────────────────────────────────────────────────

class LinuxBluetooth final : public Bluetooth
{
  public:
    Result<> check(std::stop_token) override
    {
        Bus bus;
        if (Result<> opened = bus.open(); !opened)
            return opened;
        if (Result<std::string> adapter = bus.adapter(); !adapter)
            return fail(std::move(adapter.error()));
        return {};
    }

    Result<> scan(std::function<void(const BleDevice&)> found, std::stop_token stop) override
    {
        Bus bus;
        if (Result<> opened = bus.open(); !opened)
            return opened;
        const Result<std::string> adapter = bus.adapter();
        if (!adapter)
            return fail(adapter.error());
        bool off = false;
        bus.onChange = [&](const std::string& path, const Object& changes) {
            if (path == *adapter && (changes.powered == false || changes.connected == false))
                off = true;
            // BlueZ also knows devices that are not here now. Those that are have a signal.
            if (!changes.signal)
                return;
            const Object& object = bus.objects[path];
            if (object.isDevice && isHubAdvertisement(object.name, object.manufacturerData))
                found({object.address, object.name, changes.signal});
        };
        if (Result<> started = startDiscovery(bus, *adapter); !started)
            return started;
        // A hub that another program looks at at the moment is in the picture already.
        for (const auto& [path, object] : Objects(bus.objects))
        {
            if (object.isDevice && object.signal && isHubAdvertisement(object.name, object.manufacturerData))
                found({object.address, object.name, object.signal});
        }
        while (!stop.stop_requested())
        {
            if (off)
                return fail(errors::kBluetoothOff, "The adapter was switched off");
            if (Result<> processed = bus.process(100ms); !processed)
                return processed;
        }
        (void)bus.call(bus.method(*adapter, kAdapter, "StopDiscovery"), 1s);
        return {};
    }

    std::unique_ptr<Transport> transport(const std::string& address, const std::string& name) override
    {
        return std::make_unique<BleTransport>(address, name);
    }
};

} // namespace

std::unique_ptr<Bluetooth> systemBluetooth()
{
    return std::make_unique<LinuxBluetooth>();
}

} // namespace b2op::device
