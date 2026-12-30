#include "device/ErrorKeys.h"
#include "device/Links.h"

#include <doctest/doctest.h>

#include <stdlib.h>

using namespace b2op;
using namespace b2op::device;

// Everything that needs an adapter and a hub: tests/hardware/.

TEST_CASE("A system without Bluetooth gives an error, not a crash")
{
    const char* const before = ::getenv("DBUS_SYSTEM_BUS_ADDRESS");
    const std::string old = before ? before : "";
    ::setenv("DBUS_SYSTEM_BUS_ADDRESS", "unix:path=/nonexistent/bus", 1);

    const base::Result<> scanned = systemBluetooth()->scan([](const BleDevice&) {}, {});
    REQUIRE_FALSE(scanned);
    CHECK(scanned.error().key == errors::kNoBluetooth);

    const std::unique_ptr<Transport> hub = systemBluetooth()->transport("AA:BB:CC:DD:EE:FF", "Rex");
    CHECK(hub->name() == "Rex");
    const base::Result<> opened = hub->open({}, {});
    REQUIRE_FALSE(opened);
    CHECK(opened.error().key == errors::kNoBluetooth);
    CHECK_FALSE(hub->write(asBytes("x")));
    hub->close();

    if (before)
        ::setenv("DBUS_SYSTEM_BUS_ADDRESS", old.c_str(), 1);
    else
        ::unsetenv("DBUS_SYSTEM_BUS_ADDRESS");
}

TEST_CASE("How much fits into one Bluetooth write")
{
    CHECK(blePayload(0) == 20);
    CHECK(blePayload(23) == 20);
    CHECK(blePayload(185) == 182);
    CHECK(blePayload(515) == 512);
    CHECK(blePayload(517) == 512); // what most adapters agree on
}
