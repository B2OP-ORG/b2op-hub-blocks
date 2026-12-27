// The live-mode shims (src/run/live/py, shared with the web app) on the desktop's pipe host: the
// web app's tests/liveRuntime.spec.ts, here with a real Python against the simulated hub.

#include "LiveSetup.h"

#include "project/Manifest.h"

using namespace b2op;
using namespace b2op::test::livetest;

namespace
{

using Commands = std::vector<std::vector<int>>;

bool contains(const std::vector<std::string>& list, std::string_view item)
{
    return std::ranges::find(list, item) != list.end();
}

} // namespace

TEST_CASE("port commands, typed devices on the hub, mirror reads, time")
{
    Setup s("import hub, time\n"
            "from lpf2 import devices\n"
            "hub.ports.A.startPower(50)\n"
            "print('left', hub.buttons.left(), 'center', hub.buttons.center())\n"
            "m = hub.ports.B.device(devices.encoder_motor)\n"
            "m.startSpeed(30)\n"
            "print(hub.imu.pitch, hub.battery.percent(), hub.ports.B.getDeviceType(), hub.ports.B.getValue(2, 0))\n"
            "t0 = time.ticks_ms()\n"
            "time.sleep_ms(20)\n"
            "print('slept', time.ticks_diff(time.ticks_ms(), t0) >= 15)\n"
            "print(len(hub.fw_version) > 0)\n");
    SKIP_WITHOUT_PYTHON(s);
    device::LiveFrame state;
    state.buttons = device::LiveFrame::Buttons{0b1000, 0}; // left (center, up, down, left, right)
    state.orientation = device::Orientation{10, 20, 30};
    state.battery = device::LiveFrame::Battery{7400, 55, 1};
    state.portTypes[1] = 48;
    state.portValues.push_back({1, 2, {123}});
    s.hubState(state);
    s.start();
    REQUIRE(s.over());
    INFO(s.console());
    CHECK(s.printed() == "left True center False\n10.0 55 48 123.0\nslept True\nTrue\n");
    const Commands ports = [&] {
        Commands out;
        for (const auto& c : s.commands())
            if (!c.empty() && c[0] <= 0x02)
                out.push_back(c);
        return out;
    }();
    CHECK(ports == Commands{{0x01, 0, 50}, {0x02, 1, 30, 100}});
    CHECK(contains(s.execLog(), "_lo[1] = hub.ports.B.device(lpf2.devices.encoder_motor)"));
}

TEST_CASE("exceptions show the program's own frames; hub.exit() ends normally")
{
    SUBCASE("exception")
    {
        Setup s("def f():\n    return 1 / 0\nf()\n");
        SKIP_WITHOUT_PYTHON(s);
        s.start();
        REQUIRE(s.over());
        INFO(s.console());
        CHECK(s.has("File \"main.py\", line 2, in f"));
        CHECK(s.has("ZeroDivisionError: division by zero"));
        CHECK_FALSE(s.has("_live"));
    }
    SUBCASE("sibling modules, hub.exit()")
    {
        Setup s("import helper, hub\nprint(helper.twice(21))\nhub.exit()\nprint('not reached')\n", {1, 8, 0}, true,
                {{"helper.py", "def twice(x):\n    return 2 * x\n"}});
        SKIP_WITHOUT_PYTHON(s);
        s.start();
        REQUIRE(s.over());
        CHECK(s.printed() == "42\n");
    }
}

TEST_CASE("hub-side values come back through EVAL; hub errors raise")
{
    Setup s("import hub\n"
            "print(hub.ports.A.getModeCount())\n"
            "try:\n"
            "    hub.ports.A.getValueStr(9)\n"
            "except Exception as e:\n"
            "    print(type(e).__name__, e)\n");
    SKIP_WITHOUT_PYTHON(s);
    s.evaluateHook = [](const std::string& e) -> std::optional<std::string> {
        if (e == "hub.ports.A.getModeCount()")
            return "4";
        if (e.find("getValueStr") != std::string::npos)
            throw std::runtime_error("Traceback (most recent call last):\nValueError: bad mode");
        return std::nullopt;
    };
    s.start();
    REQUIRE(s.over());
    CHECK(s.printed() == "4\nHubError ValueError: bad mode\n");
}

TEST_CASE("button callbacks run beside the program")
{
    Setup s("import hub, time\n"
            "hits = []\n"
            "@hub.buttons.on('left')\n"
            "def pressed():\n"
            "    time.sleep_ms(5)\n"
            "    hits.append(1)\n"
            "print('ready')\n"
            "for _ in range(400):\n"
            "    if hits:\n"
            "        break\n"
            "    time.sleep_ms(5)\n"
            "print('hits', len(hits))\n");
    SKIP_WITHOUT_PYTHON(s);
    s.start();
    REQUIRE(s.until([&] { return s.has("ready\n"); }));
    device::LiveFrame frame;
    frame.buttons = device::LiveFrame::Buttons{0, 0b11000}; // left and right pressed
    s.hub->emitLive(frame);
    REQUIRE(s.over());
    CHECK(s.printed() == "ready\nhits 1\n");
}

TEST_CASE("machine: pins use GPIO commands, other objects stay on the hub")
{
    Setup s("import machine\n"
            "from machine import Pin, PWM\n"
            "led = Pin(5, Pin.OUT)\n"
            "led.on()\n"
            "led.value(0)\n"
            "btn = machine.Pin(4, machine.Pin.IN, machine.Pin.PULL_UP)\n"
            "print('btn', btn.value())\n"
            "pwm = PWM(led, freq=1000)\n"
            "pwm.duty(512)\n"
            "print('duty', pwm.duty())\n"
            "print(machine.unique_id())\n"
            "try:\n"
            "    machine.Timer(0)\n"
            "except NotImplementedError as e:\n"
            "    print('timer:', e)\n"
            "try:\n"
            "    led.irq(lambda p: None)\n"
            "except NotImplementedError:\n"
            "    print('irq: no')\n");
    SKIP_WITHOUT_PYTHON(s);
    s.evaluateHook = [](const std::string& e) -> std::optional<std::string> {
        if (e.starts_with("_lv(machine.PWM("))
            return "('__obj__', 1234, 'PWM')";
        if (e == "_lv(_lo[1234].duty())")
            return "512";
        if (e == "_lv(machine.unique_id())")
            return "b'\\x01\\x02'";
        return std::nullopt;
    };
    s.start();
    REQUIRE(s.over());
    INFO(s.console());
    CHECK(s.printed() == "btn 0\nduty 512\nb'\\x01\\x02'\n"
                         "timer: machine.Timer is not available in live mode: use time.sleep_ms in a loop\nirq: no\n");
    CHECK(contains(s.execLog(), "_lo[1] = machine.Pin(5, machine.Pin.OUT)"));
    CHECK(contains(s.execLog(), "_lo[2] = machine.Pin(4, machine.Pin.IN, machine.Pin.PULL_UP)"));
    CHECK(s.commands() == Commands{{0x24, 5, 1}, {0x24, 5, 0}, {0x25, 4}});
    CHECK(contains(s.evalLog(), "_lv(machine.PWM(_lo[1], freq=1000))"));
    CHECK(contains(s.evalLog(), "_lv(_lo[1234].duty(512))"));
}

TEST_CASE("neopixel: the buffer is kept here and written with one command (GRB order)")
{
    Setup s("from machine import Pin\n"
            "from neopixel import NeoPixel\n"
            "np = NeoPixel(Pin(48), 2)\n"
            "np[0] = (255, 0, 0)\n"
            "np[1] = (0, 0, 10)\n"
            "np.write()\n"
            "print(np[0], len(np))\n");
    SKIP_WITHOUT_PYTHON(s);
    s.start();
    REQUIRE(s.over());
    INFO(s.console());
    CHECK(s.printed() == "(255, 0, 0) 2\n");
    const std::vector<std::string> executed = s.execLog();
    CHECK(std::ranges::any_of(executed, [](const std::string& c) { return c.find("machine.Pin(48, machine.Pin.OUT)") != std::string::npos; }));
    CHECK(s.commands() == Commands{{0x26, 48, 0, 255, 0, 0, 0, 10}});
}

TEST_CASE("remote: reads the controller's controls, sends program messages to it")
{
    Setup s("import remote\n"
            "print(remote.speed, remote.get('light'), remote.get('nope', 7), remote.nope)\n"
            "print(remote.age_ms('speed') < 30000, remote.age_ms('nope'))\n"
            "remote.create_message(5, 'dist', remote.FLOAT)\n"
            "remote.send(5, 12)\n"
            "remote.send(0, 0)\n"
            "print(remote.items()['dist'], remote.speed)\n"
            "try:\n"
            "    remote.send(9, 1)\n"
            "except ValueError:\n"
            "    print('bad id')\n"
            "try:\n"
            "    remote.create_message(1, 'other', int)\n"
            "except ValueError:\n"
            "    print('taken')\n");
    SKIP_WITHOUT_PYTHON(s);
    s.remote.controls = Json::array({{{"id", 0}, {"name", "speed"}, {"type", 0}, {"value", 40}},
                                     {{"id", 1}, {"name", "light"}, {"type", 2}, {"value", true}}});
    // The controller applies a control change, and live mode sends the controls again first.
    s.remote.onEvent = [&s](const Json& ev) {
        if (ev.value("op", "") == "set" && ev["values"][0]["id"] == 0)
        {
            (*s.remote.controls)[0]["value"] = ev["values"][0]["value"];
            ++s.remote.revision;
        }
    };
    s.start();
    REQUIRE(s.over());
    INFO(s.console());
    CHECK(s.printed() == "40 True 7 0\nTrue None\n12.0 0\nbad id\ntaken\n");
    REQUIRE(s.remote.events.size() == 4);
    CHECK(s.remote.events[0] == Json{{"op", "define"}, {"defs", Json::array({{{"id", 5}, {"name", "dist"}, {"type", 1}}})}});
    CHECK(s.remote.events[1] == Json{{"op", "set"}, {"values", Json::array({{{"id", 5}, {"value", 12.0}}})}});
    CHECK(s.remote.events[2] == Json{{"op", "set"}, {"values", Json::array({{{"id", 0}, {"value", 0}}})}});
    // Program messages belong to the program.
    CHECK(s.remote.events[3] == Json{{"op", "clear"}, {"ids", Json::array()}});
}

TEST_CASE("hub.net: sends through the hub; received messages reach last, received and on()")
{
    Setup s("import hub, time\n"
            "got = []\n"
            "@hub.net.on('go')\n"
            "def go(value, sender):\n"
            "    got.append((value, sender))\n"
            "print('name', hub.net.name())\n"
            "hub.net.send('hello', 5, to='Bolt')\n"
            "print('ready')\n"
            "print('wait', hub.net.wait('go', 5000))\n"
            "for _ in range(400):\n"
            "    if got:\n"
            "        break\n"
            "    time.sleep_ms(5)\n"
            "print(hub.net.last('go'), got, hub.net.received('go'))\n");
    SKIP_WITHOUT_PYTHON(s);
    s.evaluateHook = [](const std::string& e) -> std::optional<std::string> {
        if (e == "hub.net.name()")
            return "'Rex'";
        return std::nullopt;
    };
    // Run as Run does: the manifest goes to the hub first (only it), so that hub.net finds the
    // project there.
    s.runner.runFile(s.id, "main.py", s.key);
    REQUIRE(s.until([&] { return s.has("ready\n"); }));
    CHECK(s.hub->file("/sd/live_test/" + std::string(project::kManifestName)).has_value());
    CHECK_FALSE(s.hub->file("/sd/live_test/main.py").has_value());
    device::NetEvent message;
    message.received = true;
    message.peer = "Bolt";
    message.name = "go";
    message.value = std::int32_t{50};
    s.hub->emit(device::Kind::Net, device::encodeNet(message));
    REQUIRE(s.over());
    INFO(s.console());
    CHECK(s.printed() == "name Rex\nready\nwait True\n50 [(50, 'Bolt')] False\n");
    CHECK(contains(s.execLog(), "hub.net.send('hello', 5, to='Bolt')"));
}

TEST_CASE("hub.audio waits here while the hub plays; lcd calls run on the hub; lvgl is refused")
{
    Setup s("import hub\n"
            "hub.audio.beep(440, 100)\n"
            "hub.lcd.fill(0xF800)\n"
            "try:\n"
            "    import lvgl\n"
            "except ImportError as e:\n"
            "    print('lvgl:', e)\n");
    SKIP_WITHOUT_PYTHON(s);
    std::atomic<int> polls = 0;
    s.evaluateHook = [&polls](const std::string& e) -> std::optional<std::string> {
        if (e == "hub.audio.is_finished()")
            return ++polls >= 3 ? "True" : "False";
        return std::nullopt;
    };
    s.start();
    REQUIRE(s.over());
    INFO(s.console());
    CHECK(polls == 3);
    CHECK(contains(s.evalLog(), "_lv(hub.audio.beep(440, 100, block=False))"));
    CHECK(contains(s.evalLog(), "_lv(hub.lcd.fill(63488))"));
    CHECK(s.has("lvgl: lvgl is not available in live mode"));
}
