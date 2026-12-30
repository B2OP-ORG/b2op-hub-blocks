#include "device/Reconnect.h"
#include "device/KnownDevices.h"
#include "device/Links.h"

#include "TestSupport.h"
#include "base/Files.h"

#include <doctest/doctest.h>

using namespace b2op;
using namespace b2op::device;
using namespace std::chrono_literals;

namespace
{

using Keys = std::vector<std::string>;
using Candidate = ReconnectPolicy::Candidate;

const ReconnectPolicy::Clock::time_point start = ReconnectPolicy::Clock::now();

} // namespace

TEST_CASE("Lost hubs are wanted until they are back")
{
    ReconnectPolicy policy;
    CHECK(policy.wanted({}, {}).empty());
    policy.linkLost("A", start);
    CHECK(policy.wanted({}, {}) == Keys{"A"});
    const Keys project{"B", "A"};
    CHECK(policy.wanted(project, {}) == Keys{"A", "B"});
    CHECK(policy.wanted(project, {"A"}) == Keys{"B"});
    policy.connected("A");
    CHECK(policy.wanted({}, {}).empty());
}

TEST_CASE("Hubs that the user disconnected, or that refused, stay away")
{
    ReconnectPolicy policy;
    const Keys project{"A", "B"};
    policy.hold("A");
    policy.refused("B");
    CHECK(policy.wanted(project, {}).empty());
    policy.connected("A"); // by hand
    CHECK(policy.wanted(project, {}) == Keys{"A"});
    policy.release("B");
    CHECK(policy.wanted(project, {}) == project);
}

TEST_CASE("Attempts over Bluetooth have growing pauses and take turns")
{
    ReconnectPolicy policy;
    const std::vector<Candidate> hubs{{"A", false, true}, {"B", false, true}};
    policy.linkLost("A", start);
    policy.linkLost("B", start + 1s);

    auto now = start + 1s;
    auto attempt = policy.next(hubs, now);
    REQUIRE(attempt);
    CHECK(attempt->key == "A");
    policy.failed(*attempt, now);
    attempt = policy.next(hubs, now);
    REQUIRE(attempt);
    CHECK(attempt->key == "B");
    policy.failed(*attempt, now);
    CHECK_FALSE(policy.next(hubs, now));
    CHECK(policy.nextTime(hubs) == now + 5s);

    const std::vector<Candidate> one{{"A", false, true}};
    for (const auto pause : {10s, 20s, 40s, 60s, 60s})
    {
        now = *policy.nextTime(one);
        attempt = policy.next(one, now);
        REQUIRE(attempt);
        policy.failed(*attempt, now);
        CHECK(policy.nextTime(one) == now + pause);
    }
    policy.linkLost("A", now); // was there meanwhile: from the beginning
    CHECK(policy.nextTime(one) == now);
}

TEST_CASE("Attempts over USB wait for the hub to start, and end")
{
    ReconnectPolicy policy;
    const std::vector<Candidate> both{{"A", true, true}};
    const std::vector<Candidate> usb{{"A", true, false}};
    policy.linkLost("A", start);
    CHECK_FALSE(policy.next(usb, start));
    auto now = start + ReconnectPolicy::kPlugDelay;
    CHECK(policy.next(both, now)->serial);
    for (int i = 0; i < ReconnectPolicy::kSerialTries; ++i)
    {
        const auto attempt = policy.next(usb, now);
        REQUIRE(attempt);
        policy.failed(*attempt, now);
        now += ReconnectPolicy::kSerialRetry;
    }
    CHECK_FALSE(policy.next(usb, now));
    CHECK_FALSE(policy.nextTime(usb));
    CHECK_FALSE(policy.next(both, now)->serial);
    policy.pluggedIn("A", now);
    CHECK(policy.next(usb, now + ReconnectPolicy::kPlugDelay));
}

TEST_CASE("Serial ports are recognized")
{
    SerialPort native{.vendorId = 0x303A, .productId = 0x1001, .serialNumber = "D4:8A:FC:99:A4:54", .location = "1-2"};
    SerialPort converter{.vendorId = 0x10C4, .productId = 0xEA60, .serialNumber = "0001", .location = "1-2"};
    CHECK(native.id() == "usb:303a:1001:D4:8A:FC:99:A4:54");
    CHECK(converter.id() == "usb:10c4:ea60:0001@1-2");
    native.location = "1-3"; // in another socket it is the same hub
    CHECK(native.id() == "usb:303a:1001:D4:8A:FC:99:A4:54");
}

TEST_CASE("Advertisements of hubs")
{
    CHECK(isHubAdvertisement("Rex", {{0xFFFF, {'B', '2', 1, 2, 3}}}));
    CHECK_FALSE(isHubAdvertisement("Rex", {{0xFFFF, {'B', '3'}}}));
    CHECK_FALSE(isHubAdvertisement("Rex", {{0xFFFF, {'B'}}}));
    CHECK_FALSE(isHubAdvertisement("Rex", {{0x004C, {'B', '2'}}}));
    CHECK(isHubAdvertisement("B2OP Hub", {}));
    CHECK(isHubAdvertisement("Hub 1", {}));
    CHECK_FALSE(isHubAdvertisement("", {}));
}

TEST_CASE("Known hubs are kept in a file")
{
    const test::TemporaryDirectory folder;
    const auto file = folder.path() / "devices.json";
    {
        KnownDevices known(file);
        CHECK(known.all().empty());
        known.remember({.key = "chip:1",
                        .chipId = "1",
                        .name = "Réx",
                        .model = "B2OP Hub",
                        .link = LinkKind::Bluetooth,
                        .bleAddress = "AA",
                        .lastSeen = 5});
        known.remember({.key = "chip:2", .name = "Bolt", .serialId = "usb:1"});
        known.remember({.key = "chip:1", .chipId = "1", .name = "Réx", .model = "B2OP Hub", .serialId = "usb:2"});
    }
    KnownDevices known(file);
    REQUIRE(known.all().size() == 2);
    CHECK(known.all()[0].key == "chip:1"); // the newest first
    CHECK(known.all()[0].name == "Réx");
    CHECK(known.all()[0].link == LinkKind::Serial);
    CHECK(known.all()[0].bleAddress == "AA"); // still known from before
    CHECK(known.findSerial("usb:1")->key == "chip:2");
    CHECK(known.findBle("AA")->key == "chip:1");

    // Another hub on the same port.
    known.remember({.key = "chip:3", .serialId = "usb:1"});
    CHECK(known.findSerial("usb:1")->key == "chip:3");
    known.rename("chip:2", "Max");
    known.forget("chip:1");
    const KnownDevices again(file);
    CHECK(again.find("chip:2")->name == "Max");
    CHECK_FALSE(again.find("chip:1"));
}

TEST_CASE("A damaged list of known hubs is like none")
{
    const test::TemporaryDirectory folder;
    const auto file = folder.path() / "devices.json";
    for (const char* text :
         {"{", "5", R"([5, {"key": 7}, {"key": "chip:1", "name": 3, "lastSeen": "x"}, {"key": "chip:1"}])"})
    {
        REQUIRE(base::writeFile(file, text));
        const KnownDevices known(file);
        CHECK(known.all().size() == (text[0] == '[' ? 1 : 0));
    }
}
