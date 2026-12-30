#include "device/DeviceManager.h"

#include "FakeLinks.h"
#include "TestSupport.h"
#include "base/Paths.h"
#include "i18n/Translations.h"

#include <doctest/doctest.h>

#include <algorithm>

using namespace b2op;
using namespace b2op::device;
using namespace std::chrono_literals;
using test::FakeWorld;

namespace
{

struct Setup
{
    Setup()
    {
        i18n::setTranslations(
            i18n::Translations::load(base::locatePaths().value().resources.value() / "generated" / "i18n").value());
    }

    /// Runs the main thread until something is true.
    template <class Condition>
    bool until(Condition condition, std::chrono::milliseconds limit = 5s)
    {
        const auto end = std::chrono::steady_clock::now() + limit;
        while (!condition())
        {
            if (std::chrono::steady_clock::now() > end)
                return false;
            queue.run();
            std::this_thread::sleep_for(1ms);
        }
        return true;
    }
    void pass(std::chrono::milliseconds time)
    {
        until([] { return false; }, time);
    }

    static std::shared_ptr<MockHub> hub(std::string name, std::string chip = "0000000000AA",
                                        ProtocolVersion version = {1, 7, 0})
    {
        MockHub::Options options;
        options.name = std::move(name);
        options.chipId = std::move(chip);
        options.version = version;
        options.files = {{"/sd/loop.py", "while True: pass"}, {"/sd/a.txt", std::string(3000, 'a')}};
        return std::make_shared<MockHub>(std::move(options));
    }

    const DeviceManager::Found* findFound(const std::string& address)
    {
        found = manager->found();
        const auto entry = std::ranges::find(found, address, &DeviceManager::Found::address);
        return entry == found.end() ? nullptr : &*entry;
    }

    /// Connects what is at this port or address and returns its key, or an empty text.
    std::string connect(const std::string& address)
    {
        REQUIRE(until([&] { return findFound(address) != nullptr; }));
        std::optional<base::Result<std::string>> result;
        manager->connect(*findFound(address), [&](base::Result<std::string> key) { result = std::move(key); });
        REQUIRE(until([&] { return result.has_value(); }));
        lastError = result->has_value() ? base::Error{} : result->error();
        return result->value_or("");
    }
    std::string console() const
    {
        std::string text;
        for (const ConsoleLine& line : manager->console().lines())
            text += line.text + "\n";
        return text;
    }
    bool consoleHas(const std::string& text) const { return console().contains(text); }

    void restart()
    {
        manager.reset();
        queue.run();
        manager = make();
    }
    std::unique_ptr<DeviceManager> make(std::chrono::milliseconds pingInterval = 10s)
    {
        return std::make_unique<DeviceManager>(
            DeviceManager::Needs{.queue = queue,
                                 .knownFile = folder.path() / "devices.json",
                                 .serial = std::make_unique<test::FakeSerialPorts>(world),
                                 .bluetooth = std::make_unique<test::FakeBluetooth>(world),
                                 .portInterval = 10ms,
                                 .pingInterval = pingInterval});
    }

    test::TemporaryDirectory folder;
    base::MainQueue queue;
    std::shared_ptr<FakeWorld> world = std::make_shared<FakeWorld>();
    std::unique_ptr<DeviceManager> manager = make();
    std::vector<DeviceManager::Found> found;
    base::Error lastError;
};

const std::string kA = DeviceManager::keyOfChip("0000000000AA");
const std::string kB = DeviceManager::keyOfChip("0000000000BB");

} // namespace

TEST_CASE("A hub on USB is found, connected and known afterwards")
{
    Setup s;
    s.world->plug("/dev/ttyACM0", Setup::hub("Rex"));
    CHECK(s.connect("/dev/ttyACM0") == kA);
    REQUIRE(s.manager->sessions().size() == 1);
    Session& session = *s.manager->active();
    CHECK(session.key() == kA);
    CHECK(session.name() == "Rex");
    CHECK(session.link() == LinkKind::Serial);
    CHECK(session.hello().boardName == "B2OP Hub");
    CHECK_FALSE(session.isRunning());
    CHECK(s.manager->label(kA) == "Rex");
    CHECK(s.consoleHas("connected: Rex"));
    REQUIRE(s.manager->known().find(kA));
    CHECK(s.manager->known().find(kA)->model == "B2OP Hub");
    CHECK(s.findFound("/dev/ttyACM0")->knownKey == kA);

    for (const Part part :
         {Part::Program, Part::Files, Part::Live, Part::LiveRun, Part::Remote, Part::Naming, Part::Echo})
        CHECK(session.has(part));

    // It is still known after a restart, and connects with one click.
    s.restart();
    CHECK(s.manager->sessions().empty());
    REQUIRE(s.until([&] { return s.manager->reconnect(kA); }));
    CHECK(s.until([&] { return s.manager->active() != nullptr; }));
}

TEST_CASE("Hubs over Bluetooth are found while somebody looks")
{
    Setup s;
    s.world->setInRange("AA:01", Setup::hub("Rex"));
    CHECK(s.manager->found().empty());
    s.manager->startScan();
    REQUIRE(s.until([&] { return s.findFound("AA:01") != nullptr; }));
    CHECK(s.findFound("AA:01")->name == "Rex");
    CHECK(s.findFound("AA:01")->signal == -60);
    CHECK(s.connect("AA:01") == kA);
    CHECK(s.manager->active()->link() == LinkKind::Bluetooth);
    CHECK_FALSE(s.manager->active()->has(Part::Echo));
    s.manager->stopScan();
    CHECK(s.manager->found().empty());
    CHECK_FALSE(s.manager->isScanning());

    s.world->bluetoothError = base::fail(errors::kBluetoothOff, "off").error();
    s.manager->startScan();
    REQUIRE(s.until([&] { return s.manager->scanError().has_value(); }));
    CHECK(s.manager->scanError()->key == errors::kBluetoothOff);
}

TEST_CASE("The same hub over two links is one hub")
{
    Setup s;
    const std::shared_ptr<MockHub> hub = Setup::hub("Rex");
    s.world->plug("/dev/ttyACM0", hub);
    s.world->setInRange("AA:01", Setup::hub("Rex")); // its other link, so to say
    REQUIRE(s.connect("/dev/ttyACM0") == kA);
    hub->setFile("/x", "");
    s.manager->startScan();
    CHECK(s.connect("AA:01").empty());
    CHECK(s.lastError.key == errors::kAlreadyConnected);
    CHECK(s.manager->connectError()->values.front().second == "Rex");
    CHECK(s.manager->sessions().size() == 1);
}

TEST_CASE("A hub that cannot be used")
{
    Setup s;
    s.world->plug("/dev/ttyACM0", Setup::hub("Old", "0000000000AA", {1, 3, 0}));
    CHECK(s.connect("/dev/ttyACM0").empty());
    CHECK(s.lastError.key == errors::kHubTooOld);
    CHECK(s.manager->sessions().empty());
    CHECK(s.consoleHas("connect failed: The hub's firmware is too old (protocol 1.3.0, needed: 1.4 or newer)"));
    CHECK(s.manager->connecting() == 0);
}

TEST_CASE("A hub that is gone when its turn comes")
{
    Setup s;
    s.manager->connect({.link = LinkKind::Serial, .address = "/dev/ttyACM9"});
    REQUIRE(s.manager->connectError());
    CHECK(s.manager->connectError()->key == errors::kPortGone);
    CHECK_FALSE(s.manager->reconnect("chip:unknown"));
}

TEST_CASE("Several hubs")
{
    Setup s;
    s.world->plug("/dev/ttyACM0", Setup::hub("Rex"));
    s.world->plug("/dev/ttyACM1", Setup::hub("Rex", "0000000000BB"), "S2");
    REQUIRE(s.connect("/dev/ttyACM0") == kA);
    REQUIRE(s.connect("/dev/ttyACM1") == kB);
    CHECK(s.manager->active()->key() == kA);
    s.manager->setActive(kB);
    CHECK(s.manager->active()->key() == kB);
    s.manager->setActive("nonsense");
    CHECK(s.manager->active()->key() == kB);
    // Two hubs called Rex.
    CHECK(s.manager->label(kA) == "Rex ·00AA");
    CHECK(s.manager->label(kB) == "Rex ·00BB");

    std::string name;
    s.manager->rename(kB, "  Bolt ", [&](const base::Result<std::string>& used) { name = used.value(); });
    REQUIRE(s.until([&] { return !name.empty(); }));
    CHECK(name == "Bolt");
    CHECK(s.manager->label(kA) == "Rex");
    CHECK(s.manager->label(kB) == "Bolt");
    CHECK(s.manager->known().find(kB)->name == "Bolt");
    name.clear();
    s.manager->rename(kB, "", [&](const base::Result<std::string>& used) { name = used.value(); });
    REQUIRE(s.until([&] { return !name.empty(); }));
    CHECK(name == "B2OP Hub 00BB");
    bool refused = false;
    s.manager->rename(kB, std::string(30, 'x'), [&](const base::Result<std::string>& used) { refused = !used; });
    CHECK(refused);

    s.manager->disconnect(kB);
    REQUIRE(s.until([&] { return s.manager->sessions().size() == 1; }));
    CHECK(s.manager->active()->key() == kA);
}

TEST_CASE("Programs and their output")
{
    Setup s;
    const std::shared_ptr<MockHub> hub = Setup::hub("Rex");
    s.world->plug("/dev/ttyACM0", hub);
    REQUIRE(s.connect("/dev/ttyACM0") == kA);
    Session& session = *s.manager->active();
    hub->setOutput("hello\n");
    session.run<void>([](HubClient& client, const std::stop_token&) { return client.run("/sd/loop.py"); });
    REQUIRE(s.until([&] { return s.consoleHas("hello"); }));
    CHECK(session.isRunning());
    CHECK(s.console().ends_with("[program running: /sd/loop.py]\nhello\n"));
    s.manager->stopProgram(kA);
    CHECK(session.isBusy());
    REQUIRE(s.until([&] { return !session.isBusy(); }));
    CHECK_FALSE(session.isRunning());
    CHECK(s.consoleHas("[program ended]\n[stop]"));

    hub->emitOutput("Traceback\n", true);
    hub->emit(Kind::Net, encodeNet({true, "Bolt", "speed", std::int32_t{5}}));
    REQUIRE(s.until([&] { return s.consoleHas("[message ← Bolt: speed = 5]"); }));
    const auto& lines = s.manager->console().lines();
    CHECK(lines[lines.size() - 2].kind == ConsoleKind::Error);
    CHECK(lines.back().device == kA);
}

TEST_CASE("A program that prints without end does not fill the memory")
{
    Setup s;
    const std::shared_ptr<MockHub> hub = Setup::hub("Rex");
    s.world->plug("/dev/ttyACM0", hub);
    REQUIRE(s.connect("/dev/ttyACM0") == kA);
    hub->execute = [](const std::string&) {
        std::string text;
        for (int i = 0; i < 40'000; ++i)
            text += "line " + std::to_string(i) + std::string(100, '.') + "\n";
        return text;
    };
    std::optional<bool> done;
    s.manager->active()->run<void>(
        [](HubClient& client, const std::stop_token& stop) { return client.execute("flood", stop); },
        [&](const base::Result<>& result) { done = result.has_value(); });
    // The main thread is busy with something else meanwhile.
    std::this_thread::sleep_for(500ms);
    REQUIRE(s.until([&] { return done.has_value(); }, 20s));
    CHECK(*done);
    REQUIRE(s.until([&] { return s.consoleHas("line 39999"); }));
    CHECK(s.consoleHas("[some output was skipped, because it came too fast]"));
    CHECK(s.manager->console().lines().size() <= ConsoleLog::kMaxLines);
}

TEST_CASE("Live values are reported while somebody watches")
{
    for (const ProtocolVersion version : {ProtocolVersion{1, 7, 0}, ProtocolVersion{1, 6, 0}})
    {
        CAPTURE(version.toString());
        Setup s;
        const std::shared_ptr<MockHub> hub = Setup::hub("Rex", "0000000000AA", version);
        s.world->plug("/dev/ttyACM0", hub);
        REQUIRE(s.connect("/dev/ttyACM0") == kA);
        Session& session = *s.manager->active();
        // The battery is asked for at once, for the list of hubs.
        REQUIRE(s.until([&] { return session.live().battery.has_value(); }));
        CHECK(session.live().battery->percent == 80);
        CHECK_FALSE(session.live().buttons);

        std::shared_ptr<const void> first = session.watchLive();
        std::shared_ptr<const void> second = session.watchLive();
        REQUIRE(s.until([&] { return session.live().orientation && session.live().portTypes.size() >= 6; }));
        CHECK(session.live().buttons == LiveFrame::Buttons{});
        first.reset();
        s.pass(50ms);
        CHECK(hub->isWatched() == (version.minor >= 7));
        second.reset();
        REQUIRE(s.until([&] { return !hub->isWatched(); }));
        s.pass(150ms);
        const std::size_t requests = hub->received().size();
        s.pass(300ms);
        CHECK(hub->received().size() == requests); // nobody asks any more
    }
}

TEST_CASE("After a restart of the hub the live values go on")
{
    Setup s;
    const std::shared_ptr<MockHub> hub = Setup::hub("Rex");
    s.world->plug("/dev/ttyACM0", hub);
    REQUIRE(s.connect("/dev/ttyACM0") == kA);
    const std::shared_ptr<const void> watch = s.manager->active()->watchLive();
    REQUIRE(s.until([&] { return hub->isWatched(); }));
    hub->restart();
    REQUIRE(s.until([&] { return s.consoleHas("[the hub has restarted]"); }));
    CHECK(s.until([&] { return hub->isWatched(); }));
}

TEST_CASE("A restart that the hub does not tell about")
{
    Setup s;
    s.manager = s.make(50ms);
    const std::shared_ptr<MockHub> hub = Setup::hub("Rex");
    s.world->plug("/dev/ttyACM0", hub);
    REQUIRE(s.connect("/dev/ttyACM0") == kA);
    const std::shared_ptr<const void> watch = s.manager->active()->watchLive();
    REQUIRE(s.until([&] { return hub->isWatched(); }));
    hub->restart(false);
    CHECK_FALSE(hub->isWatched());
    CHECK(s.until([&] { return hub->isWatched(); }));
}

TEST_CASE("A hub that does not answer any more is lost, although its port is still there")
{
    Setup s;
    s.manager = s.make(20ms);
    const std::shared_ptr<MockHub> hub = Setup::hub("Rex");
    s.world->plug("/dev/ttyACM0", hub);
    REQUIRE(s.connect("/dev/ttyACM0") == kA);
    s.manager->active()->run<void>([](HubClient& client, const std::stop_token&) -> base::Result<> {
        client.setTimeout(30ms);
        return {};
    });
    s.pass(200ms);
    REQUIRE(s.manager->active()); // as long as it answers
    hub->setFaults({.silent = true});
    CHECK(s.until([&] { return s.manager->sessions().empty(); }));
    CHECK(s.consoleHas("[connection lost: Rex]"));
}

TEST_CASE("A stop request does not wait for a transfer")
{
    Setup s;
    const std::shared_ptr<MockHub> hub = Setup::hub("Rex");
    s.world->plug("/dev/ttyACM0", hub);
    REQUIRE(s.connect("/dev/ttyACM0") == kA);
    Session& session = *s.manager->active();
    hub->setFaults({.holdTransfers = true});
    std::optional<base::Result<Bytes>> content;
    std::stop_source reading = session.run<Bytes>(
        [](HubClient& client, const std::stop_token& stop) { return client.readFile("/sd/a.txt", stop); },
        [&](base::Result<Bytes> result) { content = std::move(result); },
        {Session::Lane::Commands, Session::Activity::Transfer});
    CHECK(session.isTransferring());
    REQUIRE(s.until([&] { return hub->transfersHeld() == 1; }));
    s.manager->stopProgram(kA);
    CHECK(s.until([&] { return s.consoleHas("[stop]"); }));
    CHECK_FALSE(content);
    reading.request_stop();
    REQUIRE(s.until([&] { return content.has_value(); }));
    CHECK(errors::isCancelled(content->error()));
    CHECK_FALSE(session.isTransferring());
}

TEST_CASE("Every request reports its end, even without the hub")
{
    Setup s;
    const std::shared_ptr<MockHub> hub = Setup::hub("Rex");
    s.world->plug("/dev/ttyACM0", hub);
    REQUIRE(s.connect("/dev/ttyACM0") == kA);
    hub->setFaults({.holdTransfers = true});
    int failed = 0;
    for (int i = 0; i < 3; ++i)
        s.manager->active()->run<Bytes>(
            [](HubClient& client, const std::stop_token& stop) { return client.readFile("/sd/a.txt", stop); },
            [&](const base::Result<Bytes>& result) { failed += !result; });
    REQUIRE(s.until([&] { return hub->transfersHeld() == 1; }));
    s.manager->disconnect(kA);
    CHECK(s.until([&] { return failed == 3; }));
    CHECK(s.until([&] { return s.manager->sessions().empty(); }));
}

// ── Coming and going ─────────────────────────────────────────────────────────────────────

TEST_CASE("A hub that was unplugged comes back by itself")
{
    Setup s;
    const std::shared_ptr<MockHub> hub = Setup::hub("Rex");
    s.world->plug("/dev/ttyACM0", hub);
    REQUIRE(s.connect("/dev/ttyACM0") == kA);
    s.world->unplug("/dev/ttyACM0");
    REQUIRE(s.until([&] { return s.manager->sessions().empty(); }));
    CHECK(s.consoleHas("[connection lost: Rex]"));
    CHECK(s.manager->isAwaited(kA));
    CHECK(s.manager->active() == nullptr);

    s.world->plug("/dev/ttyACM3", hub); // the system may give it another name
    REQUIRE(s.until([&] { return s.manager->active() != nullptr; }, 10s));
    CHECK(s.manager->active()->key() == kA);
    CHECK(s.consoleHas("[reconnected: Rex]"));
    CHECK_FALSE(s.manager->isAwaited(kA));
}

TEST_CASE("A hub that was switched off comes back over Bluetooth")
{
    Setup s;
    const std::shared_ptr<MockHub> hub = Setup::hub("Rex");
    s.world->setInRange("AA:01", hub);
    s.manager->startScan();
    REQUIRE(s.connect("AA:01") == kA);
    s.manager->stopScan();
    s.world->setInRange("AA:01", nullptr);
    hub->breakLink();
    REQUIRE(s.until([&] { return s.manager->sessions().empty(); }));
    s.pass(100ms); // the first attempt fails
    CHECK(s.manager->connecting() == 0);
    CHECK_FALSE(s.manager->connectError()); // and nobody hears of it
    s.world->setInRange("AA:01", hub);
    CHECK(s.until([&] { return s.manager->active() != nullptr; }, 10s));
}

TEST_CASE("A hub that the user disconnected stays away")
{
    Setup s;
    const std::shared_ptr<MockHub> hub = Setup::hub("Rex");
    s.world->plug("/dev/ttyACM0", hub);
    s.manager->alsoWanted = [] { return std::vector{kA}; };
    REQUIRE(s.connect("/dev/ttyACM0") == kA);
    s.manager->active()->run<void>([](HubClient& client, const std::stop_token&) { return client.run("/sd/loop.py"); });
    REQUIRE(s.until([&] { return hub->isRunning(); }));
    s.manager->disconnect(kA);
    CHECK(s.manager->active()->isBusy());
    REQUIRE(s.until([&] { return s.manager->sessions().empty(); }));
    CHECK_FALSE(hub->isRunning()); // its program was stopped
    CHECK_FALSE(s.manager->isAwaited(kA));
    const int opened = s.world->opened;
    s.manager->reconnectSoon();
    s.pass(200ms);
    CHECK(s.world->opened == opened);
    REQUIRE(s.connect("/dev/ttyACM0") == kA); // by hand
}

TEST_CASE("Hubs that others want are connected, unless the setting is off")
{
    Setup s;
    s.world->plug("/dev/ttyACM0", Setup::hub("Rex"));
    REQUIRE(s.connect("/dev/ttyACM0") == kA);
    s.restart();
    s.pass(50ms);
    s.manager->setOptions({.autoReconnect = false});
    s.manager->alsoWanted = [] { return std::vector{kA, kB}; };
    s.manager->reconnectSoon();
    CHECK_FALSE(s.manager->isAwaited(kA));
    CHECK_FALSE(s.manager->isAwaited(kB)); // nobody knows where it is
    s.manager->setOptions({.autoReconnect = true});
    CHECK(s.manager->isAwaited(kA));
    CHECK(s.until([&] { return s.manager->active() != nullptr; }));
}

TEST_CASE("Another hub on the port of a lost one is left alone")
{
    Setup s;
    const std::shared_ptr<MockHub> hub = Setup::hub("Rex");
    s.world->plug("/dev/ttyACM0", hub);
    REQUIRE(s.connect("/dev/ttyACM0") == kA);
    s.world->unplug("/dev/ttyACM0");
    REQUIRE(s.until([&] { return s.manager->sessions().empty(); }));
    const std::shared_ptr<MockHub> other = Setup::hub("Bolt", "0000000000BB");
    s.world->plug("/dev/ttyACM0", other);
    REQUIRE(s.until([&] { return !other->received().empty(); }, 10s));
    s.pass(200ms);
    CHECK(s.manager->sessions().empty());
    const std::vector<Frame> frames = other->received();
    CHECK(std::ranges::none_of(frames,
                               [](const Frame& frame) { return frame.kind == static_cast<std::uint8_t>(Kind::Stop); }));
}

TEST_CASE("The program ends while everything is busy")
{
    const std::shared_ptr<MockHub> hub = Setup::hub("Rex");
    {
        Setup s;
        s.world->plug("/dev/ttyACM0", hub);
        s.world->plug("/dev/ttyACM1", nullptr, "S2");
        REQUIRE(s.connect("/dev/ttyACM0") == kA);
        const std::shared_ptr<const void> watch = s.manager->active()->watchLive();
        Session& session = *s.manager->active();
        session.run<void>([](HubClient& client, const std::stop_token&) { return client.run("/sd/loop.py"); });
        REQUIRE(s.until([&] { return hub->isRunning() && hub->isWatched(); }));
        session.run<Bytes>(
            [](HubClient& client, const std::stop_token& stop) { return client.readFile("/sd/a.txt", stop); });
        s.manager->startScan();
        s.manager->connect({.link = LinkKind::Serial, .address = "/dev/ttyACM1"});
    }
    CHECK(hub->isRunning()); // left alone
    CHECK_FALSE(hub->isWatched());
    CHECK(hub->attach()); // free for others
}

TEST_CASE("Connecting and disconnecting many times")
{
    Setup s;
    s.manager->setOptions({.autoReconnect = false});
    std::vector<std::shared_ptr<MockHub>> hubs;
    for (int i = 0; i < 4; ++i)
    {
        hubs.push_back(Setup::hub("Hub " + std::to_string(i), "00000000000" + std::to_string(i)));
        s.world->plug("/dev/ttyACM" + std::to_string(i), hubs.back(), "S" + std::to_string(i));
    }
    REQUIRE(s.until([&] { return s.manager->found().size() == 4; }));
    for (int round = 0; round < 15; ++round)
    {
        CAPTURE(round);
        for (const DeviceManager::Found& device : s.manager->found())
            s.manager->connect(device);
        REQUIRE(s.until([&] { return s.manager->sessions().size() == 4; }));
        std::vector<std::shared_ptr<const void>> watches;
        for (const std::unique_ptr<Session>& session : s.manager->sessions())
        {
            watches.push_back(session->watchLive());
            session->run<Bytes>(
                [](HubClient& client, const std::stop_token& stop) { return client.readFile("/sd/a.txt", stop); });
        }
        for (int i = 0; i < 4; ++i)
        {
            if ((i + round) % 2)
                hubs[static_cast<std::size_t>(i)]->breakLink();
            else
                s.manager->disconnect(DeviceManager::keyOfChip("00000000000" + std::to_string(i)));
        }
        REQUIRE(s.until([&] { return s.manager->sessions().empty(); }));
    }
}

TEST_CASE("Simulated hubs")
{
    Setup s;
    CHECK(s.manager->found().empty());
    s.manager->setOptions({.simulatedHubs = true});
    CHECK(s.manager->found().size() == 3);
    REQUIRE_FALSE(s.connect("Sim 1").empty());
    REQUIRE_FALSE(s.connect("Sim S3").empty());
    CHECK(s.manager->sessions()[0]->name() == "Sim 1");
    CHECK(s.manager->sessions()[1]->hello().boardName == kGenericEsp32S3Model);
    CHECK(s.manager->known().all().empty()); // not worth remembering
}
