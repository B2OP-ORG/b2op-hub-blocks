#include "TestList.h"

#include "device/ErrorKeys.h"
#include "device/Messages.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <thread>

namespace b2op::hwtest
{

using namespace std::chrono_literals;

namespace
{

double millisecondsSince(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

std::string ping(Context& t)
{
    constexpr int count = 50;
    double all = 0;
    double longest = 0;
    for (int i = 0; i < count; ++i)
    {
        const auto start = Clock::now();
        t.need(t.hub().ping());
        const double time = millisecondsSince(start);
        all += time;
        longest = std::max(longest, time);
    }
    return fmt::format("{:.1f} ms, at most {:.1f} ms", all / count, longest);
}

std::string hello(Context& t)
{
    const device::Hello& before = t.hub().hello();
    const device::Hello now = t.need(t.hub().requestHello());
    t.check(now.chipId == before.chipId && now.boardName == before.boardName && now.version == before.version,
            "HELLO has changed: {} {}", now.chipId, now.boardName);
    t.check(!now.boardName.empty() && !now.boardVersion.empty() && !now.firmware.empty() && !now.deviceName.empty(),
            "HELLO has empty fields");
    t.check(now.chipId.size() == 12 &&
                std::ranges::all_of(now.chipId, [](unsigned char c) { return std::isxdigit(c) != 0; }),
            "chip id \"{}\"", now.chipId);
    t.check(now.caps.has_value(), "HELLO without features and pins");
    return fmt::format("{} {}, firmware {}, protocol {}, features: {}, {} pins", now.boardName, now.boardVersion,
                       now.firmware, now.version.toString(), device::formatFeatureList(now.caps->features),
                       now.caps->pins.size());
}

std::string mtu(Context& t)
{
    const std::size_t mtu = t.need(t.hub().requestMtu());
    t.check(mtu <= 517, "MTU {}", mtu);
    if (t.hub().transport().kind() != device::LinkKind::Bluetooth)
        return fmt::format("{}", mtu);
    return fmt::format("{}, largest fast write {}", mtu, t.hub().transport().maxPayload());
}

/// Answers have to find the one who asked.
std::string parallel(Context& t)
{
    std::atomic<int> failed = 0;
    const auto start = Clock::now();
    {
        std::vector<std::jthread> threads;
        for (int i = 0; i < 4; ++i)
        {
            threads.emplace_back([&, i] {
                for (int round = 0; round < 15; ++round)
                {
                    // Every thread expects another kind of answer.
                    bool good = false;
                    if (i == 0)
                        good = t.hub().ping().has_value();
                    else if (i == 1)
                        good = t.hub().requestHello().has_value();
                    else if (i == 2)
                        good = t.hub().listFolder(t.folder()).has_value();
                    else
                        good = !t.hub().readFile(t.path("missing")).has_value();
                    failed += !good;
                }
            });
        }
    }
    t.check(failed == 0, "{} of 60 requests failed", failed.load());
    return fmt::format("60 requests in {:.0f} ms", millisecondsSince(start));
}

std::string clock(Context& t)
{
    // Sets the clock, if the hub is new enough.
    t.need(t.hub().requestHello());
    const auto wanted = std::chrono::sys_time<std::chrono::milliseconds>(
        std::chrono::milliseconds(static_cast<long long>(device::localTimeForHub())));
    const std::string text = t.value("'%d-%d-%d %d:%d:%d'%__import__('time').localtime()[:6]");
    std::array<int, 6> n{};
    t.check(std::sscanf(text.c_str(), "'%d-%d-%d %d:%d:%d'", &n[0], &n[1], &n[2], &n[3], &n[4], &n[5]) == 6,
            "time \"{}\"", text);
    const std::chrono::year_month_day day{std::chrono::year{n[0]}, std::chrono::month{static_cast<unsigned>(n[1])},
                                          std::chrono::day{static_cast<unsigned>(n[2])}};
    t.check(day.ok(), "date \"{}\"", text);
    const auto time =
        std::chrono::sys_days{day} + std::chrono::hours{n[3]} + std::chrono::minutes{n[4]} + std::chrono::seconds{n[5]};
    const auto off = std::chrono::duration_cast<std::chrono::seconds>(time - wanted).count();
    t.check(std::abs(off) <= 5, "the hub's clock says {}, which is wrong by {} s", text, off);
    return text.substr(1, text.size() - 2);
}

std::string echo(Context& t)
{
    const base::Result<bool> on = t.hub().setBleEcho(true);
    if (t.hub().transport().kind() == device::LinkKind::Bluetooth)
        return t.refused(on, "ECHO_BLE over Bluetooth", "USB only");
    t.check(t.need(on), "the echo is still off");
    t.check(!t.need(t.hub().setBleEcho(false)), "the echo is still on");
    return {};
}

std::string refusals(Context& t)
{
    t.refused(t.hub().readFile(t.path("missing")), "reading a missing file", "no such file");
    t.refused(t.hub().run(t.path("missing.py")), "running a missing file");
    t.refused(t.hub().makeFolder("relative/path"), "a relative folder", "bad path");
    const device::Bytes unknown{0xEE};
    t.refused(t.hub().command(unknown), "an unknown command", "CMD");
    // Older firmware never answers again after this.
    if (!t.isSimulated() && t.hub().hello().version >= device::ProtocolVersion{1, 8, 0})
        t.refused(t.execute("a='" + std::string(2100, 'x') + "'", 5s), "a request that is too long", "too long");
    t.need(t.hub().ping());
    return {};
}

constexpr Test kTests[] = {
    {"connection", "ping", ping},         {"connection", "hello", hello},
    {"connection", "mtu", mtu},           {"connection", "parallel", parallel},
    {"connection", "refusals", refusals}, {"connection", "clock", clock, {.python = true}},
    {"connection", "echo", echo},
};

} // namespace

std::span<const Test> connectionTests()
{
    return kTests;
}

} // namespace b2op::hwtest
