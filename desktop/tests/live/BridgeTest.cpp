// Live mode's bridge: the message format, and a real Python with the shims (data/generated/live)
// talking to a fake app here: hub calls, their answers in any order, callbacks in threads,
// errors, the hub's state, stopping.

#include "live/Bridge.h"
#include "live/LiveProcess.h"
#include "live/Mirror.h"

#include "TestSupport.h"
#include "base/Files.h"
#include "base/Process.h"
#include "base/Strings.h"

#include <doctest/doctest.h>

#include <chrono>
#include <map>
#include <thread>

using namespace b2op;
using namespace b2op::live;
using namespace std::chrono_literals;
using base::Json;
namespace fs = std::filesystem;

namespace
{

std::optional<fs::path> python()
{
#ifdef _WIN32
    const char* names[] = {"python", "python3"};
#else
    const char* names[] = {"python3", "python"};
#endif
    for (const char* name : names)
        if (const auto found = base::findPrograms(name, base::Environment::current()); !found.empty())
            return found.front();
    return std::nullopt;
}

const fs::path kShims = fs::path(B2OP_SOURCE_DIR) / "data" / "generated" / "live";

struct Run
{
    explicit Run(std::map<std::string, std::string> files, std::string entryFile = "main.py")
    {
        for (const auto& [path, text] : files)
            REQUIRE(base::writeFile(folder.path() / "projekt ő" / path, text));
        root = folder.path() / "projekt ő";
        entry = std::move(entryFile);
    }

    /// Starts Python and the program; `answer` answers each call.
    bool start(std::function<void(const LiveProcess::Call&)> answer = {})
    {
        const auto py = python();
        if (!py)
            return false;
        LiveProcess::Events events;
        events.ready = [this] {
            Json start = {{"root", base::pathToUtf8(root) + static_cast<char>(fs::path::preferred_separator)},
                          {"entry", entry},
                          {"fwVersion", "1.8.0"},
                          {"ports", Json::array({Json::array({"A", 0}), Json::array({"B", 1})})},
                          {"mirror", mirror}};
            process->begin(start);
        };
        events.call = [this, answer](const LiveProcess::Call& c) {
            calls.push_back(c);
            if (answer)
                answer(c);
        };
        events.done = [this](bool ok, const std::string& error) { result = std::pair{ok, error}; };
        events.output = [this](bool error, const std::string& text) { (error ? err : out) += text; };
        events.exited = [this](std::optional<int> code) { exitCode = code.value_or(-1); };
        base::Result<std::unique_ptr<LiveProcess>> started = LiveProcess::start(*py, kShims, queue, std::move(events));
        REQUIRE(started);
        process = std::move(*started);
        return true;
    }

    template <class Condition>
    bool until(Condition condition, std::chrono::milliseconds limit = 20s)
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
    bool finished() { return until([&] { return exitCode.has_value(); }); }
    void ok(const LiveProcess::Call& c, const Json& value = nullptr, std::string_view raw = {})
    {
        process->reply(c.number, {{"ok", true}, {"value", value}}, raw);
    }

    test::TemporaryDirectory folder;
    fs::path root;
    std::string entry;
    base::MainQueue queue;
    Json mirror = {{"buttons", 0}, {"battery", Json::array({7400, 81, 1})}};
    std::unique_ptr<LiveProcess> process;
    std::vector<LiveProcess::Call> calls;
    std::optional<std::pair<bool, std::string>> result;
    std::optional<int> exitCode;
    std::string out;
    std::string err;
};

#define REQUIRE_PYTHON(run, ...)                                                                                       \
    if (!(run).start(__VA_ARGS__))                                                                                     \
    {                                                                                                                  \
        MESSAGE("no Python here: skipped");                                                                            \
        return;                                                                                                        \
    }

} // namespace

TEST_CASE("messages come out of a stream in any pieces")
{
    const std::string a = encodeMessage(MessageType::Call, 7, {{"op", "eval"}, {"arg", "1+1"}});
    const std::string b = encodeMessage(MessageType::Reply, 8, {{"ok", true}}, std::string("\x00\x01\xff", 3));
    const std::string big = encodeMessage(MessageType::Patch, 0, {{"text", std::string(300000, 'x')}});
    const std::string all = a + b + big;
    MessageReader reader;
    std::vector<Message> got;
    for (std::size_t i = 0; i < all.size(); i += 777)
    {
        reader.feed(std::string_view(all).substr(i, 777));
        while (auto m = reader.next())
            got.push_back(std::move(*m));
    }
    REQUIRE(got.size() == 3);
    CHECK(got[0].type == MessageType::Call);
    CHECK(got[0].number == 7);
    CHECK(got[0].json["arg"] == "1+1");
    CHECK(got[1].raw == std::string("\x00\x01\xff", 3));
    CHECK(got[2].json["text"].get<std::string>().size() == 300000);
    MessageReader damaged;
    damaged.feed(std::string("\x02\x00\x00\x00zz", 6));
    CHECK_FALSE(damaged.next());
    CHECK(damaged.broken());
}

TEST_CASE("the hub's state as a live program reads it")
{
    device::BoardProfile profile;
    profile.buttons = {"left", "center"};
    device::LiveFrame frame;
    frame.buttons = device::LiveFrame::Buttons{0b11, 0b10};
    frame.battery = device::LiveFrame::Battery{7300, 50, 2};
    frame.portTypes[1] = 48;
    frame.portValues.push_back({1, 2, {1.5f, 2}});
    const Json patch = mirrorPatch(frame, profile);
    CHECK(patch["buttons"] == (1 | 8)); // center bit 0, left bit 3
    CHECK(patch["presses"] == Json::array({"center"}));
    CHECK(patch["battery"] == Json::array({7300, 50, 2}));
    CHECK(patch["portTypes"] == Json::array({Json::array({1, 48})}));
    CHECK(patch["portValues"] == Json::array({Json::array({1, 2, Json::array({1.5, 2})})}));
    const Json whole = mirrorOf(frame, profile);
    CHECK(whole["ports"].size() == 6);
    CHECK(whole["ports"][1]["known"] == true);
    CHECK(whole["ports"][1]["values"]["2"] == Json::array({1.5, 2}));
    CHECK(whole["orientation"].is_null());
}

TEST_CASE("a program's hub calls get answers; output is its own; it ends with DONE")
{
    Run run({{"main.py", "import _live, hub\n"
                         "print('hello ő')\n"
                         "print(_live.hub_eval('1 + 1'))\n"
                         "print(_live.cmd(0x10, 2).hex())\n"
                         "print(hub.battery.percent(), hub.fw_version)\n"
                         "import lib.helper\n"
                         "lib.helper.say()\n"},
             {"lib/helper.py", "def say():\n    print('from lib')\n"}});
    REQUIRE_PYTHON(run, [&run](const LiveProcess::Call& c) {
        if (c.op == "eval")
            run.ok(c, "2");
        else if (c.op == "cmd")
            run.ok(c, nullptr, std::string("\xab\xcd", 2));
        else
            run.ok(c);
    });
    REQUIRE(run.finished());
    INFO(run.err);
    REQUIRE(run.result);
    CHECK(run.result->first);
    CHECK(run.out == "hello ő\n2\nabcd\n81 1.8.0\nfrom lib\n");
    // The session's helpers first (exec), then the program's calls.
    REQUIRE(run.calls.size() >= 2);
    CHECK(std::ranges::any_of(run.calls, [](const auto& c) { return c.op == "cmd" && c.raw == std::string("\x10\x02", 2); }));
    CHECK(run.exitCode == 0);
}

TEST_CASE("errors: the hub's, and the program's with only its own lines")
{
    Run run({{"main.py", "import _live\n"
                         "try:\n"
                         "    _live.hub_eval('nope')\n"
                         "except _live.HubError as e:\n"
                         "    print('hub said', e)\n"
                         "def f():\n"
                         "    raise ValueError('bad')\n"
                         "f()\n"}});
    REQUIRE_PYTHON(run, [&run](const LiveProcess::Call& c) {
        run.process->reply(c.number, {{"ok", false}, {"error", "Traceback:\nNameError: name 'nope' isn't defined"}});
    });
    REQUIRE(run.finished());
    REQUIRE(run.result);
    CHECK_FALSE(run.result->first);
    CHECK(run.result->second == "ValueError: bad");
    CHECK(run.out == "hub said NameError: name 'nope' isn't defined\n");
    CHECK(run.err == "Traceback (most recent call last):\n"
                     "  File \"main.py\", line 8, in <module>\n"
                     "  File \"main.py\", line 7, in f\n"
                     "ValueError: bad\n");
}

TEST_CASE("callbacks run in threads; answers in another order reach the right call")
{
    Run run({{"main.py", "import _live, micropython, time\n"
                         "got = {}\n"
                         "def ask(i):\n"
                         "    got[i] = _live.hub_eval(str(i))\n"
                         "for i in range(10):\n"
                         "    micropython.schedule(ask, i)\n"
                         "while len(got) < 10:\n"
                         "    time.sleep_ms(5)\n"
                         "print(sorted(got.items()) == [(i, i) for i in range(10)])\n"}});
    std::vector<LiveProcess::Call> waiting;
    REQUIRE_PYTHON(run, [&](const LiveProcess::Call& c) {
        if (c.op != "eval")
        {
            run.ok(c);
            return;
        }
        waiting.push_back(c);
        // All ten wait; answered last first.
        if (waiting.size() == 10)
            for (auto it = waiting.rbegin(); it != waiting.rend(); ++it)
                run.ok(*it, it->arg.get<std::string>());
    });
    REQUIRE(run.finished());
    INFO(run.err);
    CHECK(run.out == "True\n");
}

TEST_CASE("a stop ends the program at its next call or sleep; an endless loop is killed")
{
    SUBCASE("in a sleep")
    {
        Run run({{"main.py", "import time\nprint('on')\nwhile True:\n    time.sleep(10)\n"}});
        REQUIRE_PYTHON(run);
        REQUIRE(run.until([&] { return run.out == "on\n"; }));
        const auto at = std::chrono::steady_clock::now();
        run.process->stop();
        REQUIRE(run.finished());
        CHECK(std::chrono::steady_clock::now() - at < 2s);
        REQUIRE(run.result);
        CHECK(run.result->first); // SystemExit is an ordinary end
    }
    SUBCASE("waiting for the hub")
    {
        Run run({{"main.py", "import _live\nprint('on')\n_live.hub_eval('slow()')\n"}});
        REQUIRE_PYTHON(run);
        REQUIRE(run.until([&] { return !run.calls.empty() && run.calls.back().op == "eval"; }));
        run.process->stop();
        REQUIRE(run.finished());
        REQUIRE(run.result);
        CHECK(run.result->first);
    }
    SUBCASE("without hub calls")
    {
        Run run({{"main.py", "print('on')\nwhile True:\n    pass\n"}});
        REQUIRE_PYTHON(run);
        REQUIRE(run.until([&] { return run.out == "on\n"; }));
        run.process->stop();
        CHECK_FALSE(run.until([&] { return run.exitCode.has_value(); }, 500ms));
        run.process->kill();
        REQUIRE(run.finished());
        CHECK_FALSE(run.result);
    }
}

TEST_CASE("the hub's state, button presses and the end of the app reach the program")
{
    Run run({{"main.py", "import hub, time\n"
                         "@hub.buttons.on('center')\n"
                         "def pressed():\n"
                         "    print('pressed', hub.buttons.center())\n"
                         "print('ready')\n"
                         "while hub.battery.percent() != 20:\n"
                         "    time.sleep_ms(5)\n"
                         "time.sleep_ms(100)\n"
                         "print('battery', hub.battery.voltage())\n"}});
    REQUIRE_PYTHON(run, [&run](const LiveProcess::Call& c) { run.ok(c); });
    REQUIRE(run.until([&] { return run.out == "ready\n"; }));
    run.process->patch({{"buttons", 1}, {"presses", Json::array({"center"})}});
    REQUIRE(run.until([&] { return run.out.find("pressed True") != std::string::npos; }));
    run.process->patch({{"battery", Json::array({6800, 20, 1})}});
    REQUIRE(run.finished());
    CHECK(run.out.ends_with("battery 6800\n"));
}

TEST_CASE("input() reads what the console sends")
{
    Run run({{"main.py", "name = input('name? ')\nprint('hi', name)\n"}});
    REQUIRE_PYTHON(run);
    REQUIRE(run.until([&] { return run.out == "name? "; }));
    run.process->input("Ábel\n");
    REQUIRE(run.finished());
    CHECK(run.out == "name? hi Ábel\n");
}
