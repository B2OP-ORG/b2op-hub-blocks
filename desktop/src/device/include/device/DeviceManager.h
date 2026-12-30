#pragma once

#include "base/MainQueue.h"
#include "base/Result.h"
#include "device/ConsoleLog.h"
#include "device/KnownDevices.h"
#include "device/Links.h"
#include "device/MockHub.h"
#include "device/Reconnect.h"
#include "device/Session.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace b2op::device
{

/// All hubs: connected, known from earlier, and those that can be found now. Belongs to the
/// main thread; nothing here blocks, except the destructor for a moment.
class DeviceManager
{
  public:
    using Clock = std::chrono::steady_clock;

    struct Needs
    {
        base::MainQueue& queue;
        /// List of known hubs. Empty: not saved.
        std::filesystem::path knownFile;
        /// Null: there are none.
        std::unique_ptr<SerialPorts> serial;
        std::unique_ptr<Bluetooth> bluetooth;
        /// How often to look at the list of ports. That is simpler than the notifications of
        /// each system, and fast enough.
        std::chrono::milliseconds portInterval = std::chrono::seconds(1);
        /// How often to ask whether a connected hub is still there.
        std::chrono::milliseconds pingInterval = std::chrono::seconds(10);
    };
    explicit DeviceManager(Needs needs);
    /// Disconnects. Programs on the hubs go on.
    ~DeviceManager();
    DeviceManager(const DeviceManager&) = delete;
    DeviceManager& operator=(const DeviceManager&) = delete;

    struct Options
    {
        bool autoReconnect = true;
        bool bleEchoOverUsb = false;
        /// Offers hubs that exist only in memory.
        bool simulatedHubs = false;
        friend bool operator==(const Options&, const Options&) = default;
    };
    void setOptions(const Options& options);
    const Options& options() const { return m_options; }

    // ── Connected hubs ───────────────────────────────────────────────────────────────────

    /// In the order of connecting.
    const std::vector<std::unique_ptr<Session>>& sessions() const { return m_sessions; }
    Session* find(std::string_view key) const;
    /// The hub that commands without a choice of their own go to. Null without any hub.
    Session* active() const { return find(m_active); }
    void setActive(std::string_view key);
    /// Name to show. If two hubs have the same name, with the end of the chip id.
    std::string label(std::string_view key) const;

    /// Stops the program on a hub.
    void stopProgram(const std::string& key);
    /// Ends what the user did not want: no automatic reconnection until the user connects the
    /// hub again. Its program is stopped.
    void disconnect(const std::string& key);
    /// An empty name gives the hub its original one. `done` gets the name in use.
    void rename(const std::string& key, const std::string& name,
                std::function<void(base::Result<std::string>)> done = {});
    static constexpr std::size_t kMaxNameBytes = 29;

    // ── Finding and connecting ───────────────────────────────────────────────────────────

    struct Found
    {
        LinkKind link = LinkKind::Serial;
        /// Path of the port, or Bluetooth address.
        std::string address;
        std::string name;
        std::optional<int> signal;
        /// Key of the known hub that was here last, or empty.
        std::string knownKey;
        /// Sure or nearly sure to be a hub.
        bool likely = false;
        Clock::time_point seen{};
    };
    /// What is there now: ports always, hubs over Bluetooth while somebody looks for them.
    std::vector<Found> found() const;
    /// Looks for hubs over Bluetooth until stopScan().
    void startScan();
    void stopScan();
    bool isScanning() const { return m_scan.has_value(); }
    /// The links themselves, for checks. Null if there are none; usable from any thread.
    SerialPorts* serialPorts() const { return m_needs.serial.get(); }
    Bluetooth* bluetooth() const { return m_needs.bluetooth.get(); }
    /// Why Bluetooth does not work, after startScan().
    const std::optional<base::Error>& scanError() const { return m_scanError; }

    using Connected = std::function<void(base::Result<std::string> key)>;
    void connect(const Found& device, Connected done = {});
    /// Connects a hub seen before, if it is known how. False if it has to be looked for.
    bool reconnect(const std::string& key, Connected done = {});
    /// Number of connections being made because the user wants them.
    int connecting() const;
    void cancelConnecting();
    /// Of the last connect() or reconnect().
    const std::optional<base::Error>& connectError() const { return m_connectError; }
    void clearConnectError() { m_connectError.reset(); }

    const KnownDevices& known() const { return m_known; }
    void forget(const std::string& key);
    /// The hub is connected as soon as it can be found.
    bool isAwaited(const std::string& key) const;
    /// Keys of hubs to connect besides the ones whose link broke, e.g. those of a project.
    /// Call reconnectSoon() when the answer changes.
    std::function<std::vector<std::string>()> alsoWanted;
    void reconnectSoon();

    // ── Reports ──────────────────────────────────────────────────────────────────────────

    ConsoleLog& console() { return m_console; }
    /// A hub was connected or has gone.
    std::function<void()> onSessionsChanged;

    /// Key of the hub with this chip id.
    static std::string keyOfChip(std::string_view chipId) { return "chip:" + std::string(chipId); }

  private:
    struct Attempt
    {
        int number = 0;
        /// Started by this program, not by the user.
        bool background = false;
        ReconnectPolicy::Attempt policy;
        std::string serialId;
        std::string bleAddress;
        Connected done;
        std::stop_source stop;
        std::optional<Clock::time_point> deadline;
        std::jthread thread;
    };
    struct Scan
    {
        std::jthread thread;
        std::map<std::string, Found> devices;
    };
    struct Closing
    {
        int number = 0;
        std::jthread thread;
    };
    /// Looks at the list of ports and wakes the main thread when it is time for something.
    class Watcher;

    std::unique_ptr<Transport> transportFor(const Found& device);
    void startAttempt(Attempt attempt, std::unique_ptr<Transport> transport);
    void finishAttempt(int number, const std::shared_ptr<Connection>& connection, const base::Result<>& result);
    void addSession(std::string key, const std::shared_ptr<Connection>& connection, const Attempt& attempt);
    void handleNews(const std::string& key, const HubNews& news);
    void handleEvent(Session& session, const HubEvent& event);
    void removeSession(const std::string& key);
    void linkLost(const std::string& key);
    /// Runs something that takes a while, and is waited for at the end of the program.
    void finishLater(std::move_only_function<void()> work, std::function<void()> then = {});
    void portsChanged(std::vector<SerialPort> ports);
    std::vector<ReconnectPolicy::Candidate> candidates() const;
    std::vector<std::string> wantedKeys() const;
    /// Does what is due and sets the watcher's alarm for the next time.
    void update();
    void applyEcho(Session& session);
    const SerialPort* portWithId(std::string_view id) const;

    Needs m_needs;
    Options m_options;
    KnownDevices m_known;
    ConsoleLog m_console;
    ReconnectPolicy m_policy;
    std::vector<std::unique_ptr<Session>> m_sessions;
    std::string m_active;
    std::vector<SerialPort> m_ports;
    std::optional<Scan> m_scan;
    std::optional<base::Error> m_scanError;
    std::vector<Attempt> m_attempts;
    std::optional<base::Error> m_connectError;
    std::vector<Closing> m_closing;
    int m_nextNumber = 1;
    std::map<std::string, std::shared_ptr<MockHub>> m_simulated;
    /// Functions on the main queue check it: they may come too late.
    std::shared_ptr<DeviceManager*> m_self = std::make_shared<DeviceManager*>(this);
    std::unique_ptr<Watcher> m_watcher;
};

} // namespace b2op::device
