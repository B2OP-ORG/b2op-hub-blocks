#include "setup/Setup.h"

#include "FakeLinks.h"
#include "TestSupport.h"
#include "base/BuildInfo.h"
#include "base/ErrorKeys.h"
#include "base/Files.h"

#include <doctest/doctest.h>

#include <algorithm>

using namespace b2op;
using setup::Item;
using State = setup::Finding::State;
namespace fs = std::filesystem;

namespace
{

/// A computer with nothing on it.
struct Computer
{
    Computer()
    {
        needs.paths = base::locatePaths().value();
        needs.paths.tools.reset();
        needs.tools.environment = test::environmentWithPath({directory.path()});
        needs.tools.searchWellKnown = false;
        needs.bluetooth = &bluetooth;
        needs.serial = &serial;
    }
    setup::Finding check(Item item) { return setup::check(item, needs); }

    test::TemporaryDirectory directory;
    std::shared_ptr<test::FakeWorld> world = std::make_shared<test::FakeWorld>();
    test::FakeBluetooth bluetooth{world};
    test::FakeSerialPorts serial{world};
    setup::Needs needs;
};

} // namespace

TEST_CASE_FIXTURE(Computer, "The program's own files")
{
    CHECK(check(Item::Program).state == State::Fine);
    CHECK(check(Item::Program).detail.contains(base::appVersion()));
    // A half copied installation names what is not there.
    fs::create_directories(directory.path() / "resources/generated");
    needs.paths.resources = directory.path() / "resources";
    const setup::Finding broken = check(Item::Program);
    CHECK(broken.state == State::Problem);
    CHECK(broken.problem);
    CHECK(broken.detail.contains("fonts"));
    needs.paths.resources.reset();
    CHECK(check(Item::Program).state == State::Problem);
}

TEST_CASE_FIXTURE(Computer, "Other programs: missing, too old, found")
{
    for (const Item item : {Item::Python, Item::LanguageServer, Item::Esptool})
    {
        CAPTURE(setup::itemName(item));
        const setup::Finding missing = check(item);
        CHECK(missing.state == State::Problem);
        REQUIRE(missing.problem);
        CHECK(missing.problem->key == base::errors::kToolNotFound);
    }
    test::makeFakeProgram(directory.path(), "ty", "ty 0.0.1-alpha.8 (abc 2025-05-01)\n");
    CHECK(check(Item::LanguageServer).state == State::Problem);
    test::makeFakeProgram(directory.path(), "python3", "Python 3.12.3\n");
    const setup::Finding python = check(Item::Python);
    CHECK(python.state == State::Fine);
    CHECK(python.detail.starts_with("3.12.3"));
}

TEST_CASE_FIXTURE(Computer, "The esptool that comes with the program needs only Python")
{
    needs.paths.tools = directory.path() / "tools";
    REQUIRE(base::writeFile(directory.path() / "tools/esptool-wheels/index.json", "{}"));
    CHECK(check(Item::Esptool).state == State::Problem);
    test::makeFakeProgram(directory.path(), "python3", "Python 3.12.3\n");
    CHECK(check(Item::Esptool).state == State::Fine);
    // A path in the settings is meant: a wrong one is not hidden.
    needs.tools.settings[base::Tool::Esptool] = directory.path() / "nothing";
    CHECK(check(Item::Esptool).state == State::Problem);
}

TEST_CASE_FIXTURE(Computer, "Bluetooth and USB ports")
{
    CHECK(check(Item::Bluetooth).state == State::Fine);
    world->bluetoothError = base::fail(device::errors::kBluetoothOff, "off").error();
    const setup::Finding off = check(Item::Bluetooth);
    CHECK(off.state == State::Problem);
    CHECK(off.problem->key == device::errors::kBluetoothOff);
    needs.bluetooth = nullptr;
    CHECK(check(Item::Bluetooth).problem->key == device::errors::kNoBluetooth);

    CHECK(check(Item::UsbPorts).state == State::Unknown);
    world->plug("/dev/ttyACM0", nullptr);
    world->plug("/dev/ttyACM1", nullptr, "S2");
    CHECK(check(Item::UsbPorts).state == State::Fine);
    // One of two is enough to say so, in any order.
    for (const char* port : {"/dev/ttyACM0", "/dev/ttyACM1"})
    {
        world->portErrors.clear();
        world->portErrors[port] = base::fail(device::errors::kPortDenied, "denied").error();
        const setup::Finding denied = check(Item::UsbPorts);
        CHECK(denied.state == State::Problem);
        CHECK(denied.detail.contains("/dev/ttyACM1"));
    }
}
