#include "device/Session.h"
#include "device/RemoteSender.h"

#include "Connection.h"
#include "Worker.h"
#include "base/Log.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace b2op::device
{

namespace log = base::log;
using namespace std::chrono_literals;

// ── Service ──────────────────────────────────────────────────────────────────────────────

/// What the urgent thread does between requests: keeps the state up to date that somebody
/// watches, looks at the battery now and then, and notices when the hub is gone although the
/// link is not.
struct Session::Service
{
    using Clock = Worker::Clock;

    Service(std::shared_ptr<Connection> connection_, const BoardProfile& profile_, std::chrono::milliseconds pause)
        : connection(std::move(connection_)), profile(profile_), pushed(connection->client.supports(Kind::Live)),
          pingPause(pause)
    {
    }

    static constexpr auto kPollPause = 100ms;
    static constexpr auto kRetryPause = 1s;
    static constexpr auto kBatteryPause = 60s;
    static constexpr int kMaxSilentPings = 3;

    const std::shared_ptr<Connection> connection;
    const BoardProfile profile;
    /// The hub sends changes by itself.
    const bool pushed;
    const std::chrono::milliseconds pingPause;

    std::atomic<int> watchers = 0;
    std::atomic<bool> restarted = false;
    /// Main thread only; null when the session is taken apart.
    Worker* worker = nullptr;

    void wake() const
    {
        if (worker)
            worker->wake();
    }

    // The rest belongs to the worker's thread.
    bool watching = false;
    Clock::time_point watchAgain{};
    Clock::time_point nextPoll{};
    Clock::time_point nextBattery = Clock::now();
    Clock::time_point nextPing = Clock::now() + pingPause;
    int silentPings = 0;
    unsigned liveMessages = 0;
    int round = 0;
    std::vector<std::uint8_t> askedPorts;
    LiveFrame types;

    std::optional<Clock::time_point> idle(const std::stop_token& stop)
    {
        HubClient& client = connection->client;
        const bool wanted = watchers > 0;
        if (restarted.exchange(false))
            watching = false;
        Clock::time_point now = Clock::now();

        if (pushed && (wanted != watching) && now >= watchAgain)
        {
            if (client.watchLive(wanted))
                watching = wanted;
            else
                watchAgain = Clock::now() + kRetryPause;
        }
        if (!pushed && wanted && now >= nextPoll)
        {
            poll(client, stop);
            nextPoll = Clock::now() + kPollPause;
        }
        if (!wanted)
        {
            round = 0;
            askedPorts.clear();
        }
        const bool askBattery = profile.has("battery") && !wanted;
        if (askBattery && now >= nextBattery)
        {
            readBattery(client);
            nextBattery = Clock::now() + kBatteryPause;
        }
        now = Clock::now();
        if (now >= nextPing && !stop.stop_requested())
        {
            silentPings = client.ping() ? 0 : silentPings + 1;
            nextPing = Clock::now() + pingPause;
            // A board behind a USB-serial converter may have restarted without a word, and has
            // forgotten that it is being watched. Asking once more does no harm.
            if (connection->liveMessages() == std::exchange(liveMessages, connection->liveMessages()))
                watching = false;
            if (silentPings >= kMaxSilentPings)
            {
                log::warning("The hub does not answer any more");
                connection->giveUp();
                return std::nullopt;
            }
        }

        Clock::time_point next = nextPing;
        if (askBattery)
            next = std::min(next, nextBattery);
        if (pushed && wanted != watching)
            next = std::min(next, watchAgain);
        if (!pushed && wanted)
            next = std::min(next, nextPoll);
        return next;
    }

    void readBattery(HubClient& client) const
    {
        const base::Result<Bytes> answer = client.command(encodeCommand(Command::HubGetBattery));
        if (!answer)
            return;
        if (const std::optional<BatteryReading> battery = decodeBattery(*answer))
            connection->report({.battery = LiveFrame::Battery{battery->millivolts, battery->percent, 0}});
    }

    /// For hubs that do not send their state by themselves (before 1.7): buttons and position
    /// in every round, ports in every second one, and the battery now and then.
    void poll(HubClient& client, const std::stop_token& stop)
    {
        const auto shows = [&](LiveSection section) {
            return std::ranges::find(profile.liveSections, section) != profile.liveSections.end();
        };
        const auto ask = [&](Bytes command) { return client.command(command).value_or(Bytes{}); };
        LiveFrame frame;
        if (shows(LiveSection::Buttons))
        {
            if (const auto held = decodeButtons(ask(encodeCommand(Command::HubGetButtons))))
                frame.buttons = LiveFrame::Buttons{*held, 0};
        }
        if (shows(LiveSection::Orientation) && !stop.stop_requested())
            frame.orientation = decodeOrientation(ask(encodeCommand(Command::HubGetOrientation)));
        connection->report(frame);
        if (shows(LiveSection::Ports) && round % 2 == 0)
        {
            for (const PortInfo& port : profile.ports)
            {
                if (stop.stop_requested())
                    return;
                pollPort(ask, port.index);
            }
        }
        if (shows(LiveSection::Battery) && round % 20 == 0)
            readBattery(client);
        ++round;
    }

    void pollPort(const auto& ask, std::uint8_t port)
    {
        LiveFrame frame;
        if (std::ranges::find(askedPorts, port) == askedPorts.end())
        {
            const auto type = decodeDeviceType(ask(encodeCommand(Command::PortGetDeviceType, {port})));
            if (!type)
                return;
            askedPorts.push_back(port);
            types.portTypes[port] = *type;
            frame.portTypes[port] = *type;
        }
        if (types.portTypes[port] != 0)
        {
            std::vector<float> values = decodePortValue(ask(encodeCommand(Command::PortGetValue, {port, 0, 0})));
            std::erase_if(values, [](float value) { return !std::isfinite(value); });
            frame.portValues.push_back({port, 0, std::move(values)});
        }
        connection->report(frame);
    }
};

// ── Session ──────────────────────────────────────────────────────────────────────────────

Session::Session(std::string key, std::shared_ptr<Connection> connection, base::MainQueue& queue,
                 std::chrono::milliseconds pingInterval)
    : m_key(std::move(key)), m_connection(std::move(connection)), m_queue(queue),
      m_link(m_connection->client.transport().kind()), m_linkName(m_connection->client.transport().name()),
      m_profile(boardProfile(hello().boardName, hello().caps.value_or(BoardCaps{}))), m_name(hello().deviceName),
      m_running(m_connection->client.isProgramRunning()),
      m_service(std::make_shared<Service>(m_connection, m_profile, pingInterval)),
      m_commands(std::make_unique<Worker>()),
      m_urgent(
          std::make_unique<Worker>([service = m_service](const std::stop_token& stop) { return service->idle(stop); }))
{
    m_service->worker = m_urgent.get();
}

Session::~Session()
{
    if (m_commands)
        dismantle({})();
}

int Session::nextNumber()
{
    static int number = 0; // sessions belong to the main thread
    return ++number;
}

const Hello& Session::hello() const
{
    return m_connection->client.hello();
}

bool Session::has(Part part) const
{
    const HubClient& client = m_connection->client;
    switch (part)
    {
    case Part::Program:
    case Part::Files:
    case Part::Firmware:
        return true;
    case Part::Live:
        return client.supports(Kind::Live) || !m_profile.liveSections.empty();
    case Part::LiveRun:
        return client.supports(Kind::Live);
    case Part::Remote:
        return client.supports(Kind::Remote);
    case Part::Naming:
        return client.supports(Command::HubSetName);
    case Part::Echo:
        return m_link == LinkKind::Serial;
    }
    return false;
}

std::shared_ptr<const void> Session::watchLive()
{
    ++m_service->watchers;
    m_service->wake();
    return {static_cast<const void*>(this), [weak = std::weak_ptr(m_service)](const void*) {
                if (const std::shared_ptr<Service> service = weak.lock())
                {
                    --service->watchers;
                    service->wake();
                }
            }};
}

void Session::hubRestarted()
{
    m_live = {};
    m_running = false;
    m_service->restarted = true;
    m_service->wake();
}

void Session::start(std::function<void(HubClient&, bool)> work, std::function<void()> finished, std::stop_source task,
                    RunOptions options)
{
    const auto count = [options](Counters& counters, int change) {
        if (options.activity == Activity::Busy)
            counters.busy += change;
        else if (options.activity == Activity::Transfer)
            counters.transfers += change;
    };
    count(*m_counters, 1);
    auto report = [counters = m_counters, count, finished = std::move(finished)] {
        count(*counters, -1);
        finished();
    };
    Worker* worker = options.lane == Lane::Commands ? m_commands.get() : m_urgent.get();
    if (!worker || m_closing)
    {
        work(m_connection->client, true);
        m_queue.post(std::move(report));
        return;
    }
    worker->post([connection = m_connection, &queue = m_queue, work = std::move(work), report = std::move(report),
                  task = std::move(task)](const std::stop_token& stop) mutable {
        const std::stop_callback alsoStop(stop, [&] { task.request_stop(); });
        work(connection->client, stop.stop_requested());
        queue.post(std::move(report));
    });
}

RemoteSender& Session::remoteSender()
{
    if (!m_remoteSender)
        m_remoteSender = std::make_unique<RemoteSender>(m_connection);
    return *m_remoteSender;
}

std::move_only_function<void()> Session::dismantle(HubClient::Closing closing)
{
    m_closing = true;
    m_service->worker = nullptr;
    return [connection = m_connection, commands = std::move(m_commands), urgent = std::move(m_urgent), sender = std::move(m_remoteSender),
            closing]() mutable {
        sender.reset();
        commands->finish();
        urgent->finish();
        connection->client.close(closing);
    };
}

} // namespace b2op::device
