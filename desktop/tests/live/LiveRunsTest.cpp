// Live mode against simulated hubs with a real Python: the session's order, output in the
// console, the hub's state, and every way a run ends. Afterwards no Python is left and the
// hub's session is closed.

#include "LiveSetup.h"

#include "live/Trust.h"

using namespace b2op;
using namespace b2op::test::livetest;

namespace
{
} // namespace

TEST_CASE("A program runs on the computer; the hub's session begins first and ends with it")
{
    Setup s("import _live, hub\n"
            "from lib.helper import twice\n"
            "print('hello', twice(21))\n"
            "print('volts', _live.hub_eval('hub.battery.voltage()'))\n");
    SKIP_WITHOUT_PYTHON(s);
    s.start();
    REQUIRE(s.over());
    INFO(s.console());
    CHECK(s.has("run live (on this computer) → /sd/live_test/main.py"));
    CHECK_FALSE(s.has("[["));
    CHECK(s.has("hello 42\n"));
    CHECK(s.has("volts 7400\n"));
    // The session's helpers before the program's calls.
    REQUIRE_FALSE(s.executed.empty());
    CHECK(s.executed.front() == live::kHubSessionSetup);
    CHECK(s.messages.empty());
}

TEST_CASE("An error in the program: its own lines in the console, and the session ends with it")
{
    Setup s("import _live\n"
            "def f():\n"
            "    _live.hub_eval('boom()')\n"
            "f()\n");
    SKIP_WITHOUT_PYTHON(s);
    s.start();
    REQUIRE(s.over());
    INFO(s.console());
    CHECK(s.has("  File \"main.py\", line 4, in <module>\n"));
    CHECK(s.has("_live.HubError: NameError: name 'boom' isn't defined"));
    CHECK_FALSE(s.has("_live.py"));
}

TEST_CASE("Every way to end: stop, the hub's button, an endless loop, a lost link")
{
    SUBCASE("Stop on the hub (as the Stop button does): the program ends at its sleep")
    {
        Setup s("import time\nprint('on')\nwhile True:\n    time.sleep_ms(50)\n");
        SKIP_WITHOUT_PYTHON(s);
        s.start();
        REQUIRE(s.until([&] { return s.has("on\n"); }));
        s.manager->stopProgram(s.key);
        const bool ended = s.over();
        INFO(s.console());
        INFO("live " << s.lives.isLive(s.key) << " session " << s.hub->session().has_value() << " running " << s.manager->find(s.key)->isRunning());
        REQUIRE(ended);
    }
    SUBCASE("The hub's own stop button")
    {
        Setup s("import time\nprint('on')\nwhile True:\n    time.sleep_ms(50)\n");
        SKIP_WITHOUT_PYTHON(s);
        s.start();
        REQUIRE(s.until([&] { return s.has("on\n"); }));
        s.hub->programEnds();
        REQUIRE(s.over());
    }
    SUBCASE("A loop without hub calls is ended a second later")
    {
        Setup s("print('on')\nwhile True:\n    pass\n");
        SKIP_WITHOUT_PYTHON(s);
        s.start();
        REQUIRE(s.until([&] { return s.has("on\n"); }));
        const auto at = std::chrono::steady_clock::now();
        s.lives.stop(s.key);
        REQUIRE(s.over());
        CHECK(std::chrono::steady_clock::now() - at >= live::LiveRuns::kStopGrace - 100ms);
    }
    SUBCASE("The link breaks: Python goes too")
    {
        Setup s("import time\nprint('on')\nwhile True:\n    time.sleep_ms(50)\n");
        SKIP_WITHOUT_PYTHON(s);
        s.start();
        REQUIRE(s.until([&] { return s.has("on\n"); }));
        s.hub->breakLink();
        REQUIRE(s.until([&] { return !s.lives.isLive(s.key) && s.lives.processCount() == 0 && !s.manager->find(s.key); }));
    }
    SUBCASE("The app closes: every Python ends with it")
    {
        Setup s("import time\nprint('on')\nwhile True:\n    time.sleep_ms(50)\n");
        SKIP_WITHOUT_PYTHON(s);
        auto own = std::make_unique<live::LiveRuns>(live::LiveRuns::Needs{
            .devices = *s.manager, .bench = s.bench, .queue = s.queue, .shims = fs::path(B2OP_SOURCE_DIR) / "data" / "generated" / "live",
            .findPython = [&s] { return [path = s.pythonPath](std::stop_token) -> base::Result<fs::path> { return *path; }; },
            .message = {}});
        std::optional<bool> started;
        own->start(s.key, s.id, "main.py", "/sd/live_test/main.py", [&](bool ok) { started = ok; });
        REQUIRE(s.until([&] { return started.has_value() && s.has("on\n"); }));
        own.reset();
        // Nobody ends the session; the hub would when the link closes. Python is gone at once.
        s.wait(200ms);
        CHECK(s.hub->session().has_value());
    }
}

TEST_CASE("The hub's state and button presses reach the program")
{
    Setup s("import hub, time\n"
            "@hub.buttons.on('center')\n"
            "def pressed():\n"
            "    print('pressed')\n"
            "print('ready')\n"
            "while hub.battery.percent() != 20:\n"
            "    time.sleep_ms(5)\n"
            "time.sleep_ms(200)\n");
    SKIP_WITHOUT_PYTHON(s);
    s.start();
    REQUIRE(s.until([&] { return s.has("ready\n"); }));
    device::LiveFrame frame;
    frame.buttons = device::LiveFrame::Buttons{1, 1};
    s.hub->emitLive(frame);
    REQUIRE(s.until([&] { return s.has("pressed\n"); }));
    device::LiveFrame battery;
    battery.battery = device::LiveFrame::Battery{6800, 20, 1};
    s.hub->emitLive(battery);
    REQUIRE(s.over());
}

TEST_CASE("Run with live mode on goes to the computer, nothing is uploaded; Reload starts it again")
{
    Setup s("import time\nprint('on')\nwhile True:\n    time.sleep_ms(50)\n");
    SKIP_WITHOUT_PYTHON(s);
    s.runner.runFile(s.id, "main.py", s.key);
    REQUIRE(s.until([&] { return s.lives.isLive(s.key) && s.has("on\n"); }));
    CHECK_FALSE(s.hub->file("/sd/live_test/main.py").has_value());
    REQUIRE(s.until([&] { return s.manager->find(s.key)->isRunning(); }));
    const std::size_t before = s.console().size();
    s.runner.reloadDevice(s.key);
    REQUIRE(s.until([&] { return s.console().find("on\n", before) != std::string::npos && s.lives.isLive(s.key) && !s.runner.isReloading(s.key); }));
    s.runner.stop(s.id);
    REQUIRE(s.over());
}

TEST_CASE("Without Python or without the hub's support, the user is told and nothing starts")
{
    SUBCASE("no Python")
    {
        Setup s("print(1)\n", {1, 8, 0}, false);
        std::optional<bool> started;
        s.lives.start(s.key, s.id, "main.py", "/sd/live_test/main.py", [&](bool ok) { started = ok; });
        REQUIRE(s.until([&] { return started.has_value(); }));
        CHECK_FALSE(*started);
        REQUIRE(s.messages.size() == 1);
        CHECK(s.messages[0].first == i18n::tr("desktop.live.noPythonTitle"));
        CHECK_FALSE(s.hub->session().has_value());
    }
    SUBCASE("firmware before 1.7")
    {
        Setup s("print(1)\n", {1, 6, 0});
        std::optional<bool> started;
        s.lives.start(s.key, s.id, "main.py", "/sd/live_test/main.py", [&](bool ok) { started = ok; });
        REQUIRE(started.has_value());
        CHECK_FALSE(*started);
        REQUIRE(s.messages.size() == 1);
        CHECK(s.messages[0].first == i18n::tr("live.noFirmwareTitle"));
    }
}

TEST_CASE("input() reads lines from the console")
{
    Setup s("name = input('name? ')\nprint('hi', name)\n");
    SKIP_WITHOUT_PYTHON(s);
    s.start();
    REQUIRE(s.until([&] { return s.has("name? "); }));
    s.lives.input(s.key, "Ábel");
    REQUIRE(s.over());
    CHECK(s.has("hi Ábel\n"));
}

TEST_CASE("A prepared Python waits for each hub while live mode is on, and Run takes it")
{
    Setup s("print('quick')\n");
    SKIP_WITHOUT_PYTHON(s);
    s.lives.setPrepared(true);
    REQUIRE(s.until([&] { return s.lives.spareCount() == 1 && s.lives.processCount() == 0; }));
    s.start();
    CHECK(s.lives.spareCount() == 0);
    REQUIRE(s.over());
    CHECK(s.has("quick\n"));
    // Another one for the next run.
    REQUIRE(s.until([&] { return s.lives.spareCount() == 1; }));
    s.lives.setPrepared(false);
    REQUIRE(s.until([&] { return s.lives.spareCount() == 0; }));
}

TEST_CASE("The controller's values reach the program again and again; Run prepares it like an upload's start")
{
    Setup s("import remote, time\n"
            "time.sleep_ms(700)\n"
            "print('fresh', remote.age_ms('speed') < 500, remote.speed)\n");
    SKIP_WITHOUT_PYTHON(s);
    s.remote.controls = Json::array({{{"id", 0}, {"name", "speed"}, {"type", 0}, {"value", 40}}});
    std::vector<std::string> prepared;
    s.runner.beforeRun = [&](const std::string& key, const run::RunTarget& target, std::function<void(base::Result<>)> done) {
        prepared.push_back(key + " " + target.path);
        done({});
    };
    s.runner.runFile(s.id, "main.py", s.key);
    REQUIRE(s.until([&] { return s.lives.isLive(s.key); }));
    REQUIRE(s.over());
    INFO(s.console());
    CHECK(s.printed() == "fresh True 40\n");
    CHECK(prepared == std::vector<std::string>{s.key + " /sd/live_test/main.py"});
}

TEST_CASE("Projects from elsewhere are not trusted until the user says so")
{
    test::TemporaryDirectory dir;
    const fs::path file = dir.path() / "trust.json";
    {
        b2op::live::TrustStore store(file);
        CHECK_FALSE(store.isTrusted(dir.path() / "mine"));
        store.trust(dir.path() / "mine");
        store.copied(dir.path() / "mine", dir.path() / "copy");
        store.copied(dir.path() / "theirs", dir.path() / "copy of theirs");
        store.moved(dir.path() / "copy", dir.path() / "renamed");
    }
    b2op::live::TrustStore again(file);
    CHECK(again.isTrusted(dir.path() / "mine/"));
    CHECK(again.isTrusted(dir.path() / "renamed"));
    CHECK_FALSE(again.isTrusted(dir.path() / "copy"));
    CHECK_FALSE(again.isTrusted(dir.path() / "copy of theirs"));
    again.forget(dir.path() / "mine");
    CHECK_FALSE(b2op::live::TrustStore(file).isTrusted(dir.path() / "mine"));
}
