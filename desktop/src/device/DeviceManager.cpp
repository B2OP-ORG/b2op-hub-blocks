#include "device/DeviceManager.h"

#include "Connection.h"
#include "base/Log.h"
#include "base/Strings.h"
#include "i18n/Translations.h"

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <set>

namespace b2op::device
{

namespace log = base::log;
using namespace std::chrono_literals;
using i18n::tr;

namespace
{

/// A hub that has not been heard for so long is out of range or off.
constexpr auto kForgetFound = 15s;
/// For connecting a hub over Bluetooth in the background. An attempt to reach an absent one
/// keeps the adapter from doing anything else.
constexpr auto kBackgroundLimit = 8s;

long long secondsNow()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

} // namespace

// ── Watcher ──────────────────────────────────────────────────────────────────────────────

class DeviceManager::Watcher
{
  public:
    Watcher(const Needs& needs, std::weak_ptr<DeviceManager*> manager)
        : m_queue(needs.queue), m_serial(needs.serial.get()), m_interval(needs.portInterval),
          m_manager(std::move(manager)), m_thread([this](const std::stop_token& stop) { loop(stop); })
    {
    }

    void setAlarm(std::optional<Clock::time_point> alarm)
    {
        {
            const std::lock_guard lock(m_mutex);
            if (m_alarm == alarm)
                return;
            m_alarm = alarm;
            m_changed = true;
        }
        m_condition.notify_all();
    }

  private:
    void tell(std::function<void(DeviceManager&)> what)
    {
        m_queue.post([manager = m_manager, what = std::move(what)] {
            if (const auto alive = manager.lock())
                what(**alive);
        });
    }

    void loop(const std::stop_token& stop)
    {
        std::vector<SerialPort> ports;
        while (!stop.stop_requested())
        {
            if (m_serial)
            {
                std::vector<SerialPort> now = m_serial->list();
                if (now != ports)
                {
                    ports = now;
                    tell([now = std::move(now)](DeviceManager& manager) { manager.portsChanged(now); });
                }
            }
            std::unique_lock lock(m_mutex);
            m_changed = false;
            Clock::time_point wake = Clock::now() + m_interval;
            if (m_alarm)
                wake = std::min(wake, *m_alarm);
            if (m_serial || m_alarm)
                m_condition.wait_until(lock, stop, wake, [&] { return m_changed; });
            else
                m_condition.wait(lock, stop, [&] { return m_changed; });
            if (m_alarm && *m_alarm <= Clock::now())
            {
                m_alarm.reset();
                lock.unlock();
                tell([](DeviceManager& manager) { manager.update(); });
            }
        }
    }

    base::MainQueue& m_queue;
    SerialPorts* m_serial;
    std::chrono::milliseconds m_interval;
    std::weak_ptr<DeviceManager*> m_manager;
    std::mutex m_mutex;
    std::condition_variable_any m_condition;
    std::optional<Clock::time_point> m_alarm;
    bool m_changed = false;
    std::jthread m_thread;
};

// ── DeviceManager ────────────────────────────────────────────────────────────────────────

DeviceManager::DeviceManager(Needs needs)
    : m_needs(std::move(needs)), m_known(m_needs.knownFile), m_watcher(std::make_unique<Watcher>(m_needs, m_self))
{
}

DeviceManager::~DeviceManager()
{
    m_self.reset();
    m_watcher.reset();
    m_scan.reset();
    for (Attempt& attempt : m_attempts)
        attempt.stop.request_stop();
    // All at the same time, so that several hubs take no longer than one.
    for (const std::unique_ptr<Session>& session : m_sessions)
    {
        if (!session->isClosing())
            finishLater(session->dismantle({.timeout = 500ms}));
    }
    m_attempts.clear();
    m_closing.clear();
    m_sessions.clear();
}

void DeviceManager::setOptions(const Options& options)
{
    if (options == m_options)
        return;
    const bool echo = options.bleEchoOverUsb != m_options.bleEchoOverUsb;
    m_options = options;
    if (echo)
    {
        for (const std::unique_ptr<Session>& session : m_sessions)
            applyEcho(*session);
    }
    update();
}

void DeviceManager::applyEcho(Session& session)
{
    if (session.has(Part::Echo))
        session.run<bool>([on = m_options.bleEchoOverUsb](HubClient& client, const std::stop_token&) {
            return client.setBleEcho(on);
        });
}

void DeviceManager::finishLater(std::move_only_function<void()> work, std::function<void()> then)
{
    const int number = m_nextNumber++;
    m_closing.push_back({number, std::jthread([work = std::move(work), then = std::move(then), number,
                                               &queue = m_needs.queue, manager = std::weak_ptr(m_self)]() mutable {
                             work();
                             work = nullptr; // frees the connection on this thread
                             queue.post([manager = std::move(manager), then = std::move(then), number] {
                                 const auto alive = manager.lock();
                                 if (!alive)
                                     return;
                                 if (then)
                                     then();
                                 std::erase_if((*alive)->m_closing,
                                               [&](const Closing& closing) { return closing.number == number; });
                             });
                         })});
}

// ── Connected hubs ───────────────────────────────────────────────────────────────────────

Session* DeviceManager::find(std::string_view key) const
{
    const auto found =
        std::ranges::find_if(m_sessions, [&](const std::unique_ptr<Session>& s) { return s->key() == key; });
    return found == m_sessions.end() ? nullptr : found->get();
}

void DeviceManager::setActive(std::string_view key)
{
    if (find(key))
        m_active = key;
}

std::string DeviceManager::label(std::string_view key) const
{
    struct Named
    {
        std::string key;
        std::string name;
        std::string chipId;
    };
    std::vector<Named> all;
    for (const std::unique_ptr<Session>& session : m_sessions)
        all.push_back(
            {session->key(), session->name().empty() ? session->linkName() : session->name(), session->hello().chipId});
    for (const KnownDevice& device : m_known.all())
    {
        if (!find(device.key))
            all.push_back({device.key, device.name.empty() ? device.model : device.name, device.chipId});
    }
    const auto self = std::ranges::find(all, key, &Named::key);
    if (self == all.end())
        return std::string(key);
    const bool twice = std::ranges::count(all, self->name, &Named::name) > 1;
    const std::string& chip = self->chipId;
    return twice && chip.size() > 4 ? self->name + " ·" + chip.substr(chip.size() - 4) : self->name;
}

void DeviceManager::stopProgram(const std::string& key)
{
    Session* session = find(key);
    if (!session)
        return;
    session->run<void>([](HubClient& client, const std::stop_token&) { return client.stopProgram(); },
                       [this, self = std::weak_ptr(m_self), key](const base::Result<>& stopped) {
                           if (self.expired())
                               return;
                           if (stopped)
                               m_console.note(tr("runs.log.stop"), key);
                           else
                               m_console.note(tr("runs.log.stopFailed", {{"error", tr(stopped.error())}}), key, true);
                       },
                       {Session::Lane::Urgent, Session::Activity::Busy});
}

void DeviceManager::disconnect(const std::string& key)
{
    Session* session = find(key);
    if (!session || session->isClosing())
        return;
    m_policy.hold(key);
    finishLater(session->dismantle({.stopProgram = true}), [this, key] {
        const std::string name = label(key);
        removeSession(key);
        m_console.note(tr("desktop.devices.disconnected", {{"device", name}}), key);
    });
}

void DeviceManager::rename(const std::string& key, const std::string& name,
                           std::function<void(base::Result<std::string>)> done)
{
    const auto answer = [&](base::Result<std::string> result) {
        if (done)
            done(std::move(result));
    };
    Session* session = find(key);
    if (!session)
        return answer(base::fail("runs.notConnected"));
    if (!session->has(Part::Naming))
        return answer(base::fail("devices.cantRenameBody"));
    const std::string wanted(base::trim(name));
    if (wanted.size() > kMaxNameBytes)
        return answer(base::fail(errors::kNameTooLong, wanted, {{"max", std::to_string(kMaxNameBytes)}}));
    session->run<std::string>(
        [wanted](HubClient& client, const std::stop_token&) -> base::Result<std::string> {
            Bytes command = encodeCommand(Command::HubSetName);
            append(command, asBytes(wanted));
            const base::Result<Bytes> used = client.command(command);
            if (!used)
                return base::fail(used.error());
            return std::string(asText(*used));
        },
        [this, self = std::weak_ptr(m_self), key, done = std::move(done)](base::Result<std::string> used) {
            if (!self.expired() && used)
            {
                if (Session* renamed = find(key))
                    renamed->m_name = *used;
                m_known.rename(key, *used);
                m_console.note(tr("runs.log.renamed", {{"name", *used}}), key);
            }
            if (done)
                done(std::move(used));
        },
        {Session::Lane::Urgent, Session::Activity::Busy});
}

void DeviceManager::removeSession(const std::string& key)
{
    std::erase_if(m_sessions, [&](const std::unique_ptr<Session>& session) { return session->key() == key; });
    if (m_active == key)
        m_active = m_sessions.empty() ? "" : m_sessions.front()->key();
    if (onSessionsChanged)
        onSessionsChanged();
}

// ── Finding ──────────────────────────────────────────────────────────────────────────────

const SerialPort* DeviceManager::portWithId(std::string_view id) const
{
    const auto port = std::ranges::find_if(m_ports, [&](const SerialPort& p) { return p.id() == id; });
    return port == m_ports.end() ? nullptr : &*port;
}

void DeviceManager::portsChanged(std::vector<SerialPort> ports)
{
    const std::vector<SerialPort> before = std::exchange(m_ports, std::move(ports));
    for (const SerialPort& port : m_ports)
    {
        if (std::ranges::find(before, port) != before.end())
            continue;
        log::debug("Serial port {} ({})", port.path, port.id());
        if (const KnownDevice* device = m_known.findSerial(port.id()))
            m_policy.pluggedIn(device->key, Clock::now());
    }
    update();
}

std::vector<DeviceManager::Found> DeviceManager::found() const
{
    std::vector<Found> devices;
    const auto add = [&](Found device, const KnownDevice* known) {
        if (known)
        {
            device.knownKey = known->key;
            device.likely = true;
        }
        devices.push_back(std::move(device));
    };
    for (const SerialPort& port : m_ports)
        add({.link = LinkKind::Serial, .address = port.path, .name = port.product, .likely = port.isEspressif()},
            m_known.findSerial(port.id()));
    if (m_scan)
    {
        for (const auto& [address, device] : m_scan->devices)
        {
            if (Clock::now() - device.seen < kForgetFound)
                add(device, m_known.findBle(address));
        }
    }
    if (m_options.simulatedHubs)
    {
        for (const char* name : {"Sim 1", "Sim 2", "Sim S3"})
            add({.link = LinkKind::Simulated, .address = name, .name = name, .likely = true}, nullptr);
    }
    return devices;
}

void DeviceManager::startScan()
{
    if (m_scan)
        return;
    m_scanError.reset();
    if (!m_needs.bluetooth)
        return;
    m_scan.emplace();
    const auto tell = [&queue = m_needs.queue, manager = std::weak_ptr(m_self)](auto what) {
        queue.post([manager, what = std::move(what)]() mutable {
            if (const auto alive = manager.lock())
                what(**alive);
        });
    };
    m_scan->thread = std::jthread([tell, bluetooth = m_needs.bluetooth.get()](const std::stop_token& stop) {
        const base::Result<> scanned = bluetooth->scan(
            [&](const BleDevice& device) {
                tell([device](DeviceManager& manager) {
                    if (!manager.m_scan)
                        return;
                    Found& entry = manager.m_scan->devices[device.address];
                    const std::string name = device.name.empty() ? entry.name : device.name;
                    entry = {.link = LinkKind::Bluetooth,
                             .address = device.address,
                             .name = name,
                             .signal = device.signal ? device.signal : entry.signal,
                             .likely = true,
                             .seen = Clock::now()};
                });
            },
            stop);
        if (!scanned && !stop.stop_requested())
        {
            log::info("No Bluetooth: {}", scanned.error().detail);
            tell([error = scanned.error()](DeviceManager& manager) { manager.m_scanError = error; });
        }
    });
}

void DeviceManager::stopScan()
{
    if (!m_scan)
        return;
    // Ending it takes a moment, for which nobody should wait.
    m_scan->thread.request_stop();
    finishLater([thread = std::move(m_scan->thread)]() mutable { thread.join(); });
    m_scan.reset();
}

// ── Connecting ───────────────────────────────────────────────────────────────────────────

std::unique_ptr<Transport> DeviceManager::transportFor(const Found& device)
{
    switch (device.link)
    {
    case LinkKind::Serial: {
        const auto port = std::ranges::find(m_ports, device.address, &SerialPort::path);
        return port == m_ports.end() ? nullptr : m_needs.serial->transport(*port);
    }
    case LinkKind::Bluetooth:
        return m_needs.bluetooth ? m_needs.bluetooth->transport(device.address, device.name) : nullptr;
    case LinkKind::Simulated:
        break;
    }
    std::shared_ptr<MockHub>& hub = m_simulated[device.address];
    if (!hub)
    {
        const bool generic = device.address == "Sim S3";
        MockHub::Options options{.name = device.address,
                                 .chipId = fmt::format("00000000F{:03}", m_simulated.size()),
                                 .board = std::string(generic ? kGenericEsp32S3Model : kB2opHubModel),
                                 .animated = true};
        if (generic)
            options.files = {{"/main.py", "print(\"Hello from flash\")\n"}};
        else
            options.files = {{"/sd/hello/main.py", "print(\"Hello\")\nwhile True:\n    pass\n"},
                             {"/sd/hello/b2op-project.json", "{\n  \"title\": \"Hello\"\n}\n"},
                             {"/sd/notes.txt", "Árvíztűrő tükörfúrógép\n"}};
        hub = std::make_shared<MockHub>(std::move(options));
    }
    return std::make_unique<MockTransport>(hub);
}

void DeviceManager::startAttempt(Attempt attempt, std::unique_ptr<Transport> transport)
{
    attempt.number = m_nextNumber++;
    auto connection = std::make_shared<Connection>(std::move(transport), m_needs.queue);
    attempt.thread = std::jthread([connection, number = attempt.number, stop = attempt.stop.get_token(),
                                   &queue = m_needs.queue, manager = std::weak_ptr(m_self)]() mutable {
        base::Result<> result = connection->client.connect(stop);
        queue.post([manager = std::move(manager), connection = std::move(connection), result = std::move(result),
                    number]() mutable {
            if (const auto alive = manager.lock())
                (*alive)->finishAttempt(number, connection, result);
        });
    });
    m_attempts.push_back(std::move(attempt));
}

void DeviceManager::connect(const Found& device, Connected done)
{
    m_connectError.reset();
    // Background attempts would keep the adapter or the port busy.
    for (Attempt& attempt : m_attempts)
    {
        if (attempt.background)
            attempt.stop.request_stop();
    }
    std::unique_ptr<Transport> transport = transportFor(device);
    if (!transport)
    {
        base::Error error =
            base::fail(errors::kPortGone, device.address + " is gone", {{"port", device.address}}).error();
        m_connectError = error;
        if (done)
            done(base::fail(std::move(error)));
        return;
    }
    Attempt attempt;
    attempt.done = std::move(done);
    if (device.link == LinkKind::Serial)
        attempt.serialId = std::ranges::find(m_ports, device.address, &SerialPort::path)->id();
    else if (device.link == LinkKind::Bluetooth)
        attempt.bleAddress = device.address;
    startAttempt(std::move(attempt), std::move(transport));
}

bool DeviceManager::reconnect(const std::string& key, Connected done)
{
    const KnownDevice* device = m_known.find(key);
    if (!device)
        return false;
    if (const SerialPort* port = device->serialId.empty() ? nullptr : portWithId(device->serialId))
        connect({.link = LinkKind::Serial, .address = port->path}, std::move(done));
    else if (!device->bleAddress.empty() && m_needs.bluetooth)
        connect({.link = LinkKind::Bluetooth, .address = device->bleAddress, .name = device->name}, std::move(done));
    else
        return false;
    return true;
}

int DeviceManager::connecting() const
{
    return static_cast<int>(std::ranges::count(m_attempts, false, &Attempt::background));
}

void DeviceManager::cancelConnecting()
{
    for (Attempt& attempt : m_attempts)
        attempt.stop.request_stop();
}

void DeviceManager::finishAttempt(int number, const std::shared_ptr<Connection>& connection,
                                  const base::Result<>& result)
{
    const auto found = std::ranges::find(m_attempts, number, &Attempt::number);
    Attempt attempt = std::move(*found);
    m_attempts.erase(found);
    attempt.thread.join(); // it has nothing left to do

    const auto fail = [&](base::Error error) {
        if (attempt.background)
        {
            log::debug("Not reconnected: {}", error.detail);
            if (errors::isRefusal(error))
                m_policy.refused(attempt.policy.key);
            else
                m_policy.failed(attempt.policy, Clock::now());
        }
        else if (!errors::isCancelled(error))
        {
            log::warning("Not connected: {}: {}", error.key, error.detail);
            m_connectError = error;
            m_console.note(tr("runs.log.connectFailed", {{"error", tr(error)}}), {}, true);
        }
        if (attempt.done)
            attempt.done(base::fail(std::move(error)));
    };
    if (!result)
    {
        fail(result.error());
        update();
        return;
    }
    const std::string chip = connection->client.hello().chipId;
    const std::string key =
        chip.empty() ? "link:" + (attempt.serialId.empty() ? attempt.bleAddress : attempt.serialId) : keyOfChip(chip);
    const std::vector<std::string> wanted = wantedKeys();
    const bool unwanted = attempt.background && std::ranges::find(wanted, key) == wanted.end();
    if (find(key) || unwanted)
    {
        // Closed again without touching its program.
        finishLater([connection] { connection->client.close(); });
        fail(base::fail(errors::kAlreadyConnected, key, {{"name", label(key)}}).error());
        update();
        return;
    }
    addSession(key, connection, attempt);
    if (attempt.done)
        attempt.done(key);
    update();
}

void DeviceManager::addSession(std::string key, const std::shared_ptr<Connection>& connection, const Attempt& attempt)
{
    m_policy.connected(key);
    m_sessions.push_back(std::make_unique<Session>(key, connection, m_needs.queue, m_needs.pingInterval));
    Session& session = *m_sessions.back();
    if (!active())
        m_active = key;
    const Hello& hello = session.hello();
    log::info("Connected: {} {}, firmware {}, protocol {}", hello.boardName, hello.boardVersion, hello.firmware,
              hello.version.toString());
    if (session.link() != LinkKind::Simulated)
        m_known.remember({.key = key,
                          .chipId = hello.chipId,
                          .name = session.name(),
                          .model = hello.boardName,
                          .link = session.link(),
                          .serialId = attempt.serialId,
                          .bleAddress = attempt.bleAddress,
                          .lastSeen = secondsNow()});
    m_console.note(tr(attempt.background ? "runs.log.reconnected" : "runs.log.connected", {{"device", label(key)}}),
                   key);
    if (m_options.bleEchoOverUsb)
        applyEcho(session);
    connection->listen([this, key](const HubNews& news) { handleNews(key, news); });
    if (onSessionsChanged)
        onSessionsChanged();
}

void DeviceManager::forget(const std::string& key)
{
    m_known.forget(key);
    m_policy.release(key);
    update();
}

// ── Reconnecting ─────────────────────────────────────────────────────────────────────────

std::vector<std::string> DeviceManager::wantedKeys() const
{
    if (!m_options.autoReconnect)
        return {};
    std::set<std::string> connected;
    for (const std::unique_ptr<Session>& session : m_sessions)
        connected.insert(session->key());
    return m_policy.wanted(alsoWanted ? alsoWanted() : std::vector<std::string>{}, connected);
}

std::vector<ReconnectPolicy::Candidate> DeviceManager::candidates() const
{
    std::vector<ReconnectPolicy::Candidate> result;
    for (const std::string& key : wantedKeys())
    {
        const KnownDevice* device = m_known.find(key);
        if (!device)
            continue;
        const ReconnectPolicy::Candidate candidate{key,
                                                   !device->serialId.empty() && portWithId(device->serialId) != nullptr,
                                                   !device->bleAddress.empty() && m_needs.bluetooth != nullptr};
        if (candidate.serial || candidate.bluetooth)
            result.push_back(candidate);
    }
    return result;
}

bool DeviceManager::isAwaited(const std::string& key) const
{
    const std::vector<std::string> wanted = wantedKeys();
    const KnownDevice* device = m_known.find(key);
    return device && std::ranges::find(wanted, key) != wanted.end() &&
           (!device->serialId.empty() || (!device->bleAddress.empty() && m_needs.bluetooth));
}

void DeviceManager::reconnectSoon()
{
    update();
}

void DeviceManager::update()
{
    const Clock::time_point now = Clock::now();
    std::optional<Clock::time_point> alarm;
    for (Attempt& attempt : m_attempts)
    {
        if (!attempt.deadline)
            continue;
        if (*attempt.deadline <= now)
            attempt.stop.request_stop();
        else
            alarm = attempt.deadline;
    }
    // One attempt at a time, and none while the user connects something.
    if (m_attempts.empty())
    {
        const std::vector<ReconnectPolicy::Candidate> possible = candidates();
        if (const std::optional<ReconnectPolicy::Attempt> next = m_policy.next(possible, now))
        {
            const KnownDevice& device = *m_known.find(next->key);
            Found target{.link = LinkKind::Bluetooth, .address = device.bleAddress, .name = device.name};
            Attempt attempt;
            attempt.background = true;
            attempt.policy = *next;
            if (next->serial)
            {
                target.link = LinkKind::Serial;
                target.address = portWithId(device.serialId)->path;
                attempt.serialId = device.serialId;
            }
            else
            {
                attempt.bleAddress = device.bleAddress;
                attempt.deadline = now + kBackgroundLimit;
                alarm = attempt.deadline;
            }
            startAttempt(std::move(attempt), transportFor(target));
        }
        else
        {
            alarm = m_policy.nextTime(possible);
        }
    }
    m_watcher->setAlarm(alarm);
}

// ── Reports ──────────────────────────────────────────────────────────────────────────────

void DeviceManager::handleNews(const std::string& key, const HubNews& news)
{
    Session* session = find(key);
    if (!session)
        return;
    if (news.skipped)
        m_console.note(tr("desktop.devices.outputSkipped"), key);
    for (const HubEvent& event : news.events)
        handleEvent(*session, event);
    session->m_live.merge(news.live);
    if (session->onNews)
        session->onNews(news);
    if (news.lost && !session->isClosing())
        linkLost(key);
}

void DeviceManager::handleEvent(Session& session, const HubEvent& event)
{
    const std::string& key = session.key();
    if (const auto* output = std::get_if<HubOutput>(&event))
    {
        constexpr ConsoleKind kinds[] = {ConsoleKind::Output, ConsoleKind::Error, ConsoleKind::Info};
        m_console.append(kinds[static_cast<int>(output->kind)], output->text, key);
    }
    else if (const auto* started = std::get_if<ProgramStarted>(&event))
    {
        session.m_running = true;
        ++session.m_programStarts;
        m_console.note(tr("runs.log.programRunning", {{"path", started->path}}), key);
    }
    else if (const auto* ended = std::get_if<ProgramEnded>(&event))
    {
        session.m_running = false;
        const std::string text = tr(ended->ok ? "runs.log.programEnded" : "runs.log.programError");
        m_console.note(ended->message.empty() ? text : text + ": " + ended->message, key, !ended->ok);
    }
    else if (std::holds_alternative<HubRestarted>(event))
    {
        session.hubRestarted();
        m_console.note(tr("desktop.devices.restarted"), key);
        if (m_options.bleEchoOverUsb)
            applyEcho(session);
    }
    else if (const auto* net = std::get_if<NetEvent>(&event))
    {
        const std::string value = net->value ? " = " + formatNetValue(net->value) : "";
        const char* text = net->received       ? "runs.log.netReceived"
                           : net->peer.empty() ? "runs.log.netSent"
                                               : "runs.log.netSentTo";
        m_console.note(tr(text, {{"name", net->name}, {"value", value}, {"peer", net->peer}}), key);
    }
    else if (const auto* remote = std::get_if<RemoteEvent>(&event))
    {
        if (session.onRemote)
            session.onRemote(*remote);
    }
}

void DeviceManager::linkLost(const std::string& key)
{
    Session* session = find(key);
    const std::string name = label(key);
    log::info("Link lost");
    if (session->link() != LinkKind::Simulated)
        m_policy.linkLost(key, Clock::now());
    finishLater(session->dismantle({.timeout = 100ms}));
    removeSession(key);
    m_console.note(tr("desktop.devices.lost", {{"device", name}}), key);
    update();
}

} // namespace b2op::device
