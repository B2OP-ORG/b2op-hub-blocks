#include "TestList.h"

#include "device/ErrorKeys.h"

#include <thread>

namespace b2op::hwtest
{

using namespace std::chrono_literals;
using device::asBytes;
using device::asText;

namespace
{

constexpr std::uint8_t kControl = 245;

/// What has to be there afterwards, and what must not.
void prepare(Context& t, std::string_view content)
{
    t.nameBefore = t.need(t.hub().requestHello()).deviceName;
    t.need(t.hub().writeFile(t.path("kept.txt"), asBytes(content)));
    if (!t.hub().supports(device::Kind::Remote))
        return;
    t.need(t.hub().remoteDefine({{kControl, device::RemoteType::Int, "hwtest_kept"}}));
    t.need(t.hub().remoteSet({{kControl, std::int32_t{7}}}));
}

std::string control(Context& t)
{
    return t.value("__import__('remote').get('hwtest_kept','gone')");
}

void compare(Context& t, std::string_view content)
{
    if (t.nameBefore.empty())
        Context::skip("testBefore");
    const std::string name = t.need(t.hub().requestHello()).deviceName;
    t.check(name == t.nameBefore, "the name was \"{}\" and is \"{}\"", t.nameBefore, name);
    const std::string kept(asText(t.need(t.hub().readFile(t.path("kept.txt")))));
    t.check(kept == content, "the file contains \"{}\"", kept);
    const Context::Ending ending = t.runProgram("print(\"works\")\n");
    t.check(ending.ok && ending.output == "works\n", "a program ends with \"{}\" {}", ending.output, ending.message);
}

std::string disconnect(Context& t)
{
    prepare(t, "disconnected");
    t.wanted = HardwareTests::Next::Disconnect;
    return {};
}

std::string reconnected(Context& t)
{
    compare(t, "disconnected");
    // Nobody steers any more, so a robot has to stop. Behind a USB-serial converter, the hub
    // cannot know.
    const bool notices = t.hub().transport().kind() == device::LinkKind::Bluetooth;
    const std::string value = control(t);
    (void)t.hub().remoteClear({kControl});
    t.check(value == "0" || (value == "7" && !notices), "the control is at {}", value);
    return {};
}

std::string restart(Context& t)
{
    prepare(t, "restarted");
    t.startProgram("import machine, time\n"
                   "print('restarting')\n"
                   "time.sleep_ms(300)\n"
                   "machine.reset()\n");
    const auto start = Clock::now();
    // The link breaks only if it ends in the chip itself. Over Bluetooth that takes a while.
    while (!t.isLost() && Clock::now() - start < 40s && !t.stop().stop_requested())
    {
        if (t.hasRestarted())
        {
            t.need(t.hub().requestHello());
            return fmt::format("ready after {:.1f} s", std::chrono::duration<double>(Clock::now() - start).count());
        }
        std::this_thread::sleep_for(10ms);
    }
    t.check(t.isLost() || t.stop().stop_requested(), "the hub has not restarted");
    t.wanted = HardwareTests::Next::Reconnect;
    return {};
}

std::string restarted(Context& t)
{
    const std::string now = t.value("__import__('time').ticks_ms()");
    compare(t, "restarted");
    t.check(control(t) == "'gone'", "the hub still knows the control");
    const std::string cause = t.value("__import__('machine').reset_cause()");
    return fmt::format("started {} ms ago, cause {}", now, cause);
}

constexpr Test kTests[] = {
    {"restart", "disconnect", disconnect, {.restart = true, .python = true}},
    {"restart", "reconnected", reconnected, {.restart = true, .python = true, .after = "disconnect"}},
    {"restart", "restart", restart, {.restart = true, .python = true}},
    {"restart", "restarted", restarted, {.restart = true, .python = true, .after = "restart"}},
};

} // namespace

std::span<const Test> restartTests()
{
    return kTests;
}

} // namespace b2op::hwtest
