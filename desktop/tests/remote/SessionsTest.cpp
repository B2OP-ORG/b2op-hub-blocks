// The remote controller while programs run, against simulated hubs: what goes to the hub at the
// start, while the program runs and at its end (src/remote/session.ts).

#include "remote/Sessions.h"

#include "FakeLinks.h"
#include "TestSupport.h"
#include "device/RemoteSender.h"
#include "device/Session.h"
#include "i18n/Translations.h"
#include "project/Folder.h"
#include "project/Workbench.h"
#include "run/Runner.h"

#include <doctest/doctest.h>

#include <thread>

using namespace b2op;
using namespace b2op::remote;
using namespace std::chrono_literals;
using device::DeviceManager;
using device::MockHub;
using device::RemoteOp;

namespace
{

struct Setup
{
    explicit Setup(std::vector<std::string> files = {}, bool twice = false)
    {
        i18n::setTranslations(i18n::Translations::load(std::filesystem::path(B2OP_SOURCE_DIR) / "data" / "generated" / "i18n").value());
        Layout l = emptyLayout();
        l.files = std::move(files);
        const auto add = [&](const char* kind, Json extra = Json::object()) {
            Widget w = makeWidget(kind, 0, 0, layoutSymbols(l, kDefaultFile));
            w.json.update(extra);
            l.widgets.push_back(w);
        };
        add("slider"); // speed, id 0
        add("button"); // go, id 1
        add("joystick"); // stick_x 2, stick_y 3
        add("display"); // value, id 4 (an indicator: not defined by the controller)
        project::Project p = project::newProject("Remote Test", project::FileMode::Python);
        p.files[0].content = "import remote\nwhile True:\n    pass\n";
        p.files.push_back({"other.py", "while True:\n    pass\n"});
        p.files.push_back({std::string(kDefaultFile), serializeLayout(l)});
        if (twice)
        {
            // A second layout with a slider called speed with id 0 again.
            Layout second = emptyLayout();
            second.widgets.push_back(makeWidget("slider", 0, 0, {}));
            p.files.push_back({"second.remote", serializeLayout(second)});
        }
        p.tidy();
        project::DiskState state;
        REQUIRE(project::writeProjectFolder(folder.path() / "remote_test", p, state));
        std::optional<base::Result<std::shared_ptr<project::Workbench::Opening>>> read;
        bench.read(folder.path() / "remote_test", [&](auto result) { read = std::move(result); });
        REQUIRE(until([&] { return read.has_value(); }));
        id = bench.adopt(*read->value(), false).id();
        runner.ask.message = [this](const std::string& title, const std::string& body) { messages.push_back(title + ": " + body); };
    }

    template <class Condition>
    bool until(Condition condition, std::chrono::milliseconds limit = 5s)
    {
        const auto end = std::chrono::steady_clock::now() + limit;
        while (!condition())
        {
            if (std::chrono::steady_clock::now() > end)
                return false;
            queue.run();
            runner.tick();
            sessions.tick();
            std::this_thread::sleep_for(1ms);
        }
        return true;
    }
    void wait(std::chrono::milliseconds time)
    {
        until([] { return false; }, time);
    }

    std::pair<std::shared_ptr<MockHub>, std::string> plug(const std::string& port, const std::string& chip)
    {
        MockHub::Options options;
        options.chipId = chip;
        auto mock = std::make_shared<MockHub>(std::move(options));
        world->plug(port, mock, "S" + chip);
        std::vector<DeviceManager::Found> found;
        REQUIRE(until([&] {
            found = manager->found();
            return std::ranges::any_of(found, [&](const auto& f) { return f.address == port; });
        }));
        std::optional<base::Result<std::string>> key;
        manager->connect(*std::ranges::find(found, port, &DeviceManager::Found::address), [&](base::Result<std::string> r) { key = std::move(r); });
        REQUIRE(until([&] { return key.has_value(); }));
        REQUIRE(*key);
        return {mock, **key};
    }
    /// Runs main.py (or `file`) and waits until the controller streams.
    void run(const std::string& key, const std::string& file = "main.py")
    {
        runner.runFile(id, file, key);
        REQUIRE(until([&] { return manager->find(key) && manager->find(key)->isRunning() && sessions.of(key).phase == Phase::Running; }));
    }
    device::RemoteSender& sender(const std::string& key) { return manager->find(key)->remoteSender(); }

    /// The remote frames a hub got: operation, and whether it wanted an answer.
    struct RemoteFrame
    {
        RemoteOp op;
        bool acked;
        std::size_t index; // among all frames
    };
    static std::vector<RemoteFrame> remoteFrames(const MockHub& hub)
    {
        std::vector<RemoteFrame> out;
        const std::vector<device::Frame> frames = hub.received();
        for (std::size_t i = 0; i < frames.size(); ++i)
            if (frames[i].kind == static_cast<std::uint8_t>(device::Kind::Remote) && !frames[i].payload.empty())
                out.push_back({static_cast<RemoteOp>(frames[i].payload[0]), !(frames[i].flags & device::flags::kNoAck), i});
        return out;
    }
    static std::size_t runIndex(const MockHub& hub)
    {
        const std::vector<device::Frame> frames = hub.received();
        for (std::size_t i = frames.size(); i-- > 0;)
            if (frames[i].kind == static_cast<std::uint8_t>(device::Kind::Run))
                return i;
        return frames.size();
    }
    static std::size_t count(const std::vector<RemoteFrame>& frames, RemoteOp op, bool acked, std::size_t from = 0)
    {
        return static_cast<std::size_t>(std::ranges::count_if(frames, [&](const RemoteFrame& f) { return f.index >= from && f.op == op && f.acked == acked; }));
    }
    static std::size_t lastIndex(const MockHub& hub) { return hub.received().size(); }
    std::vector<std::string> notes(const std::string& key) const
    {
        std::vector<std::string> out;
        for (const device::ConsoleLine& line : manager->console().lines())
            if (line.device == key)
                out.push_back(line.text);
        return out;
    }

    test::TemporaryDirectory folder;
    base::MainQueue queue;
    std::shared_ptr<test::FakeWorld> world = std::make_shared<test::FakeWorld>();
    std::unique_ptr<DeviceManager> manager = std::make_unique<DeviceManager>(
        DeviceManager::Needs{.queue = queue, .serial = std::make_unique<test::FakeSerialPorts>(world), .portInterval = 10ms});
    project::Workbench bench{{.queue = queue,
                              .stateFile = folder.path() / "state.json",
                              .locks = folder.path() / "locks",
                              .defaultWorkspace = folder.path() / "B2OP"}};
    run::UploadRecords records{folder.path() / "uploads.json"};
    run::Runner runner{{*manager, bench, records, queue}};
    int id = 0;
    Sessions sessions{{*manager, runner, bench, [this] { return id; }}};
    std::vector<std::string> messages;
};

struct OtherFileSetup : Setup
{
    OtherFileSetup() : Setup({"other.py"}) {}
};

struct TwiceSetup : Setup
{
    TwiceSetup() : Setup({}, true) {}
};

} // namespace

TEST_CASE_FIXTURE(Setup, "Before the start: clear, define the controls, set the start values, then run; values stream while it runs")
{
    auto [hub, key] = plug("/dev/ttyACM0", "0000000000AA");
    run(key);
    const auto frames = remoteFrames(*hub);
    const std::size_t started = runIndex(*hub);
    // Clear, define and set (all answered), before the program starts.
    std::vector<RemoteOp> before;
    for (const RemoteFrame& f : frames)
        if (f.index < started)
        {
            CHECK(f.acked);
            before.push_back(f.op);
        }
    CHECK(before == std::vector<RemoteOp>{RemoteOp::Clear, RemoteOp::Define, RemoteOp::Set});
    const auto slots = hub->remoteSlots();
    REQUIRE(slots.size() == 4);
    CHECK(slots.at(0).name == "speed");
    CHECK(slots.at(3).name == "stick_y");
    CHECK(std::get<std::int32_t>(slots.at(0).value) == 0);
    CHECK(sessions.of(key).layouts == std::vector<std::string>{std::string(kDefaultFile)});
    CHECK(sessions.liveOn(id, std::string(kDefaultFile)) == std::vector<std::string>{key});
    // Streaming: everything at once after the start, without answers.
    REQUIRE(until([&] { return count(remoteFrames(*hub), RemoteOp::Set, false, started) >= 1; }));

    SUBCASE("changes of sliders are merged; the newest value arrives")
    {
        sender(key).setTiming(100ms, 10s);
        wait(50ms);
        const std::size_t from = lastIndex(*hub);
        for (int v = 1; v <= 10; ++v)
            sessions.setControl(key, "speed", v * 5, true);
        REQUIRE(until([&] { return std::get<std::int32_t>(hub->remoteSlots().at(0).value) == 50; }));
        wait(150ms);
        CHECK(count(remoteFrames(*hub), RemoteOp::Set, false, from) == 1);
        CHECK(sessions.of(key).values.at("speed") == 50);
    }
    SUBCASE("a quick press and release both reach the hub, in order")
    {
        sender(key).setTiming(100ms, 10s);
        wait(50ms);
        const std::size_t from = lastIndex(*hub);
        sessions.setControl(key, "go", true);
        sessions.setControl(key, "go", false);
        REQUIRE(until([&] { return count(remoteFrames(*hub), RemoteOp::Set, false, from) >= 2; }));
        wait(50ms);
        CHECK(count(remoteFrames(*hub), RemoteOp::Set, false, from) == 2);
        CHECK(std::get<bool>(hub->remoteSlots().at(1).value) == false);
    }
    SUBCASE("every value is repeated regularly")
    {
        sender(key).setTiming(16ms, 100ms);
        wait(50ms);
        const std::size_t from = lastIndex(*hub);
        wait(450ms);
        const std::size_t repeats = count(remoteFrames(*hub), RemoteOp::Set, false, from);
        CHECK(repeats >= 3);
        CHECK(repeats <= 6);
    }
    SUBCASE("the program sets a control, and sends messages for indicators")
    {
        REQUIRE(hub->programSends(0, std::int32_t{42}));
        REQUIRE(until([&] { return sessions.of(key).values.at("speed") == 42; }));
        REQUIRE(hub->programCreates(50, "temp", device::RemoteType::Float));
        REQUIRE(hub->programSends(50, 1.5f));
        REQUIRE(until([&] { return messageByName(sessions.of(key), "temp") && messageByName(sessions.of(key), "temp")->value == 1.5; }));
        // The repetitions keep the program's value.
        wait(400ms);
        CHECK(std::get<std::int32_t>(hub->remoteSlots().at(0).value) == 42);
    }
    SUBCASE("a program that ends by itself takes the controller back to edit mode")
    {
        const std::size_t from = lastIndex(*hub);
        hub->programEnds();
        REQUIRE(until([&] { return sessions.of(key).phase == Phase::Idle; }));
        REQUIRE(until([&] { return count(remoteFrames(*hub), RemoteOp::Clear, true, from) == 1; }));
        CHECK(notes(key).back().contains("program ended"));
        // Nothing is sent any more.
        wait(400ms);
        const std::size_t after = lastIndex(*hub);
        wait(300ms);
        CHECK(count(remoteFrames(*hub), RemoteOp::Set, false, after) == 0);
        sessions.setControl(key, "speed", 7);
        CHECK(sessions.of(key).values.at("speed") != 7);
    }
    SUBCASE("a reload keeps the session and its values")
    {
        sessions.setControl(key, "speed", 33);
        REQUIRE(until([&] { return std::get<std::int32_t>(hub->remoteSlots().at(0).value) == 33; }));
        const std::size_t from = lastIndex(*hub);
        runner.reloadDevice(key);
        REQUIRE(until([&] { return runIndex(*hub) >= from; }));
        REQUIRE(until([&] { return manager->find(key)->isRunning() && sessions.of(key).phase == Phase::Running && !runner.isReloading(key); }));
        CHECK(sessions.of(key).values.at("speed") == 33);
        CHECK(std::get<std::int32_t>(hub->remoteSlots().at(0).value) == 33);
        CHECK(count(remoteFrames(*hub), RemoteOp::Define, true, from) == 1);
    }
    SUBCASE("losing the window's focus lets go of what is held, on the hub too")
    {
        sessions.setControl(key, "go", true);
        sessions.setControl(key, "stick_x", 60, true);
        sessions.setControl(key, "speed", 40, true);
        REQUIRE(until([&] { return std::get<bool>(hub->remoteSlots().at(1).value) && std::get<std::int32_t>(hub->remoteSlots().at(2).value) == 60; }));
        sessions.releaseAll();
        CHECK(sessions.of(key).values.at("go") == false);
        CHECK(sessions.of(key).values.at("stick_x") == 0);
        // A slider without spring-back stays where it was put.
        CHECK(sessions.of(key).values.at("speed") == 40);
        REQUIRE(until([&] { return !std::get<bool>(hub->remoteSlots().at(1).value) && std::get<std::int32_t>(hub->remoteSlots().at(2).value) == 0; }));
        CHECK(std::get<std::int32_t>(hub->remoteSlots().at(0).value) == 40);
    }
    SUBCASE("a stop does the same")
    {
        runner.stop(id);
        REQUIRE(until([&] { return sessions.of(key).phase == Phase::Idle; }));
    }
    SUBCASE("losing the hub ends the session")
    {
        hub->breakLink();
        REQUIRE(until([&] { return manager->find(key) == nullptr; }));
        REQUIRE(until([&] { return sessions.liveOn(id, std::string(kDefaultFile)).empty(); }));
        CHECK(sessions.of(key).phase == Phase::Idle);
    }
}

TEST_CASE_FIXTURE(Setup, "A program started on the hub itself gets the controller as soon as it is seen")
{
    auto [hub, key] = plug("/dev/ttyACM0", "0000000000AA");
    runner.upload(id, false, {key});
    REQUIRE(until([&] { return !runner.isBusy(); }));
    // Not through the editor's Run: no before-run hook.
    manager->find(key)->run<void>([](device::HubClient& client, const std::stop_token&) { return client.run("/sd/remote_test/main.py"); });
    REQUIRE(until([&] { return sessions.of(key).phase == Phase::Running; }));
    CHECK(hub->remoteSlots().size() == 4);
}

TEST_CASE_FIXTURE(Setup, "A program that starts and ends between two looks leaves the controller idle")
{
    auto [hub, key] = plug("/dev/ttyACM0", "0000000000AA");
    runner.runFile(id, "main.py", key);
    const auto end = std::chrono::steady_clock::now() + 5s;
    // Everything but the look of the sessions, until the program has come and gone.
    const auto step = [&](auto condition) {
        while (!condition() && std::chrono::steady_clock::now() < end)
        {
            queue.run();
            runner.tick();
            std::this_thread::sleep_for(1ms);
        }
        return condition();
    };
    REQUIRE(step([&] { return manager->find(key)->isRunning(); }));
    REQUIRE(sessions.of(key).phase == Phase::Starting);
    hub->programEnds();
    REQUIRE(step([&] { return !manager->find(key)->isRunning(); }));
    sessions.tick();
    CHECK(sessions.of(key).phase == Phase::Idle);
    CHECK(notes(key).back() == "[remote controller: program ended]");
    // The next run works as always.
    run(key);
}

TEST_CASE_FIXTURE(OtherFileSetup, "Layouts for other files stay out")
{
    auto [hub, key] = plug("/dev/ttyACM0", "0000000000AA");
    runner.runFile(id, "main.py", key);
    REQUIRE(until([&] { return manager->find(key)->isRunning(); }));
    wait(100ms);
    CHECK(sessions.of(key).phase == Phase::Idle);
    CHECK(count(remoteFrames(*hub), RemoteOp::Define, true) == 0);
    runner.stop(id);
    REQUIRE(until([&] { return !manager->find(key)->isRunning(); }));
    run(key, "other.py");
    CHECK(hub->remoteSlots().size() == 4);
}

TEST_CASE_FIXTURE(Setup, "Two hubs have values of their own")
{
    auto [a, keyA] = plug("/dev/ttyACM0", "0000000000AA");
    auto [b, keyB] = plug("/dev/ttyACM1", "0000000000BB");
    run(keyA);
    run(keyB);
    sessions.setControl(keyA, "speed", 30);
    sessions.setControl(keyB, "speed", -30);
    REQUIRE(until([&] {
        return std::get<std::int32_t>(a->remoteSlots().at(0).value) == 30 && std::get<std::int32_t>(b->remoteSlots().at(0).value) == -30;
    }));
    CHECK(sessions.liveOn(id, std::string(kDefaultFile)).size() == 2);
    // Letting go reaches every live hub, shown or not.
    sessions.setControl(keyA, "go", true);
    sessions.setControl(keyB, "go", true);
    REQUIRE(until([&] { return std::get<bool>(a->remoteSlots().at(1).value) && std::get<bool>(b->remoteSlots().at(1).value); }));
    sessions.releaseAll();
    REQUIRE(until([&] { return !std::get<bool>(a->remoteSlots().at(1).value) && !std::get<bool>(b->remoteSlots().at(1).value); }));
}

TEST_CASE_FIXTURE(TwiceSetup, "Names or ids used twice stop the run")
{
    auto [hub, key] = plug("/dev/ttyACM0", "0000000000AA");
    runner.runFile(id, "main.py", key);
    REQUIRE(until([&] { return !runner.isBusy() && !runner.isSyncing(key); }));
    wait(200ms);
    CHECK_FALSE(manager->find(key)->isRunning());
    CHECK(sessions.of(key).phase == Phase::Idle);
    CHECK(std::ranges::any_of(notes(key), [](const std::string& n) { return n.contains("same name or id"); }));
}
