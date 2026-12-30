#include "TestList.h"

#include <algorithm>
#include <cmath>

namespace b2op::hwtest
{

using namespace std::chrono_literals;
using device::RemoteChanged;
using device::RemoteCleared;
using device::RemoteDefined;
using device::RemoteType;
using device::RemoteValue;

namespace
{

// ── Live values and live mode ────────────────────────────────────────────────────────────

void needLive(Context& t)
{
    if (!t.hub().supports(device::Kind::Live))
        Context::skip("oldFirmware");
}

std::string watch(Context& t)
{
    needLive(t);
    t.forgetLive();
    t.need(t.hub().watchLive(true));
    const std::vector<device::LiveSection>& sections = t.board().liveSections;
    std::string note;
    if (!sections.empty())
    {
        const auto has = [&](device::LiveSection section) {
            return std::ranges::find(sections, section) != sections.end();
        };
        t.waitFor([&] { return t.liveMessages() > 0; }, 2s);
        t.check(t.liveMessages() > 0, "the hub reports nothing");
        t.sleep(500ms);
        const device::LiveFrame live = t.live();
        t.check(!has(device::LiveSection::Buttons) || live.buttons, "no buttons");
        t.check(!has(device::LiveSection::Battery) || live.battery, "no battery");
        t.check(!has(device::LiveSection::Orientation) || live.orientation, "no orientation");
        note = fmt::format("{} messages", t.liveMessages());
    }
    // The inspector may start the stream again in just the wrong moment.
    for (int attempt = 0;; ++attempt)
    {
        t.need(t.hub().watchLive(false));
        t.sleep(150ms);
        t.forgetLive();
        t.sleep(400ms);
        if (t.liveMessages() == 0)
            return note;
        t.check(attempt < 2, "the hub goes on reporting");
    }
}

std::string session(Context& t)
{
    needLive(t);
    const std::string name = t.path("live.py");
    t.forgetEvents();
    t.need(t.hub().beginSession(name));
    t.waitFor([&] { return !t.started().empty(); }, 3s);
    t.check(t.started() == std::vector<std::string>{name}, "the start was not reported");
    if (!t.isSimulated())
    {
        t.need(t.execute("import time; _hwtest = 40"));
        t.check(t.value("_hwtest + 2") == "42", "the variable has gone");
        t.refused(t.execute("1/0"), "1/0", "ZeroDivisionError");
        t.need(t.execute("del _hwtest"));
        t.need(t.hub().writeFile(t.path("test.py"), device::asBytes("pass\n")));
        t.refused(t.hub().run(t.path("test.py")), "a program during live mode", "busy");
    }
    t.check(t.ended().empty(), "live mode has ended");
    t.need(t.hub().endSession());
    t.check(t.waitForEnd(5s).ok, "live mode ended with an error");
    return {};
}

std::string sessionFails(Context& t)
{
    needLive(t);
    t.forgetEvents();
    t.need(t.hub().beginSession(t.path("live.py")));
    t.waitFor([&] { return !t.started().empty(); }, 3s);
    t.need(t.hub().endSession(false, "Something went wrong"));
    t.check(!t.waitForEnd(5s).ok, "live mode ended without an error");
    t.refused(t.hub().endSession(), "ending live mode twice", "no session");
    return {};
}

// ── Remote controller ────────────────────────────────────────────────────────────────────

// Far from the numbers that a controller of the user has.
constexpr std::uint8_t kInt = 240;
constexpr std::uint8_t kFloat = 241;
constexpr std::uint8_t kBool = 242;
constexpr std::uint8_t kText = 243;
constexpr std::uint8_t kMessage = 244;

/// The controls of the tests, for as long as this exists.
class Controls
{
  public:
    explicit Controls(Context& t) : m_context(t)
    {
        if (!t.hub().supports(device::Kind::Remote))
            Context::skip("oldFirmware");
        t.need(t.hub().remoteDefine({{kInt, RemoteType::Int, "hwtest_int"},
                                     {kFloat, RemoteType::Float, "hwtest_float"},
                                     {kBool, RemoteType::Bool, "hwtest_bool"},
                                     {kText, RemoteType::Text, "hwtest_text"}}));
    }
    ~Controls() { (void)m_context.hub().remoteClear({kInt, kFloat, kBool, kText}); }
    Controls(const Controls&) = delete;
    Controls& operator=(const Controls&) = delete;

    std::string read(std::string_view name) const
    {
        return m_context.value(fmt::format("__import__('remote').get('hwtest_{}', 'missing')", name));
    }

  private:
    Context& m_context;
};

std::string controls(Context& t)
{
    {
        const Controls controls(t);
        t.check(controls.read("int") == "0" && controls.read("text") == "''", "a new control is not empty");
        t.need(t.hub().remoteSet(
            {{kInt, std::int32_t{-123456}}, {kFloat, 0.5F}, {kBool, true}, {kText, std::string("Árvíztűrő")}}));
        t.check(controls.read("int") == "-123456", "the number is {}", controls.read("int"));
        t.check(controls.read("float") == "0.5", "the decimal number is {}", controls.read("float"));
        t.check(controls.read("bool") == "True", "the switch is {}", controls.read("bool"));
        t.check(t.value("__import__('remote').get('hwtest_text')=='\\xc1rv\\xedzt\\u0171r\\u0151'") == "True",
                "the text is {}", controls.read("text"));
        const std::string age = t.value("__import__('remote').age_ms('hwtest_int') < 60000");
        t.check(age == "True", "the age is wrong");
    }
    t.check(t.value("__import__('remote').get('hwtest_int', 'gone')") == "'gone'", "the control was not removed");
    return {};
}

/// As while somebody moves a slider.
std::string stream(Context& t)
{
    const Controls controls(t);
    constexpr int count = 100;
    const auto start = Clock::now();
    for (int i = 1; i <= count; ++i)
    {
        t.need(t.hub().remoteStream({{kInt, std::int32_t{i}}, {kFloat, static_cast<float>(i)}}));
        t.sleep(10ms);
    }
    const auto sent = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    const std::string wanted = std::to_string(count);
    t.waitFor([&] { return controls.read("int") == wanted; }, 1s);
    t.check(controls.read("int") == wanted, "the last value is {} instead of {}", controls.read("int"), wanted);
    return fmt::format("{} values in {:.0f} ms", count, sent);
}

/// The newest value that the hub has sent for a number.
std::optional<RemoteValue> received(Context& t, std::uint8_t id)
{
    std::optional<RemoteValue> value;
    for (const device::RemoteEvent& event : t.remoteEvents())
    {
        if (const auto* changed = std::get_if<RemoteChanged>(&event))
        {
            for (const device::RemoteEntry& entry : changed->values)
            {
                if (entry.id == id)
                    value = entry.value;
            }
        }
    }
    return value;
}

std::string messages(Context& t)
{
    if (!t.hub().supports(device::Kind::Remote))
        Context::skip("oldFirmware");
    t.startProgram(fmt::format("import remote, time\n"
                               "for i, (n, k, v) in enumerate((('i', int, -7), ('f', float, 2.5), ('b', bool, True),"
                               " ('s', str, 'Árvíz'))):\n"
                               "    remote.create_message({0} + i, 'hwtest_' + n, k)\n"
                               "    remote.send({0} + i, v)\n"
                               "for i in range(30):\n"
                               "    remote.send({0}, i)\n"
                               "    time.sleep_ms(10)\n"
                               "print('sent')\n"
                               "while True:\n"
                               "    time.sleep_ms(50)\n",
                               kMessage));
    t.waitForOutput("sent");
    t.waitFor([&] { return received(t, kMessage) == RemoteValue(std::int32_t{29}); }, 1s);
    std::vector<device::RemoteDefinition> defined;
    for (const device::RemoteEvent& event : t.remoteEvents())
    {
        if (const auto* define = std::get_if<RemoteDefined>(&event))
            defined.insert(defined.end(), define->definitions.begin(), define->definitions.end());
    }
    t.check(defined.size() == 4 && defined[1].name == "hwtest_f" && defined[1].type == RemoteType::Float,
            "{} messages instead of 4", defined.size());
    t.check(received(t, kMessage) == RemoteValue(std::int32_t{29}), "the last number has not arrived");
    t.check(received(t, kMessage + 1) == RemoteValue(2.5F), "the decimal number is wrong");
    t.check(received(t, kMessage + 2) == RemoteValue(true), "the truth value is wrong");
    t.check(received(t, kMessage + 3) == RemoteValue(std::string("Árvíz")), "the text is wrong");
    t.stopProgram();
    t.waitFor(
        [&] {
            return std::ranges::any_of(t.remoteEvents(), [](const device::RemoteEvent& event) {
                return std::holds_alternative<RemoteCleared>(event);
            });
        },
        1s);
    t.check(std::holds_alternative<RemoteCleared>(t.remoteEvents().back()), "the messages outlive the program");
    return {};
}

std::string sliderMoves(Context& t)
{
    const Controls controls(t);
    t.startProgram(fmt::format("import remote, time\n"
                               "remote.send({}, 77)\n"
                               "print('sent')\n"
                               "while remote.hwtest_float != 1.5:\n"
                               "    time.sleep_ms(10)\n"
                               "print('got it')\n",
                               kInt));
    t.waitForOutput("sent");
    t.waitFor([&] { return received(t, kInt).has_value(); }, 1s);
    t.check(received(t, kInt) == RemoteValue(std::int32_t{77}), "the program's value has not arrived");
    t.need(t.hub().remoteSet({{kFloat, 1.5F}}));
    t.waitForOutput("got it");
    t.check(t.waitForEnd().ok, "the program ended with an error");
    return {};
}

constexpr Test kTests[] = {
    {"live", "watch", watch},
    {"live", "session", session},
    {"live", "sessionFails", sessionFails},
    {"remote", "controls", controls, {.python = true}},
    {"remote", "stream", stream, {.python = true}},
    {"remote", "messages", messages, {.python = true}},
    {"remote", "sliderMoves", sliderMoves, {.python = true}},
};

} // namespace

std::span<const Test> liveTests()
{
    return kTests;
}

} // namespace b2op::hwtest
