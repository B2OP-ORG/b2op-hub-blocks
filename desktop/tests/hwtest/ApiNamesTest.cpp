#include "hwtest/ApiNames.h"

#include "base/Paths.h"
#include "docs/Library.h"

#include <doctest/doctest.h>

#include <map>

using namespace b2op;
using Names = std::vector<std::string>;

namespace
{

const std::vector<std::pair<std::string, std::string>> kStubs{
    {"hub/__init__.pyi", "from machine import I2C\n"
                         "from . import imu as imu, board as board\n"
                         "fw_version: str\n"
                         "\"\"\"The version.\"\"\"\n"
                         "i2c: I2C\n"
                         "\"\"\"A bus.\n\nMissing\non boards without one.\"\"\"\n"},
    {"hub/imu.pyi", "\"\"\"Motion.\n\nMissing on boards without a sensor.\"\"\"\npitch: float\n"},
    {"hub/board.pyi", "\"\"\"The board.\"\"\"\nHAS_AUDIO: int\n"},
    {"machine.pyi", "Id = Union[int, str]\n"
                    "class _Mem: ...\n"
                    "class I2C:\n"
                    "    \"\"\"A bus.\"\"\"\n"
                    "    FAST: int\n"
                    "    def __init__(self) -> None: ...\n"
                    "    def scan(self) -> list: ...\n"
                    "    @property\n"
                    "    def speed(self) -> int: ...\n"
                    "class SoftI2C(I2C):\n"
                    "    def stop(self) -> None:\n"
                    "        \"\"\"Missing on some chips.\"\"\"\n"},
};

hwtest::NameCheck check(const std::map<std::string, Names>& hub, Names* asked = nullptr)
{
    const docs::Reference stubs(kStubs, {.roots = {"hub", "machine"}, .titles = {}});
    return hwtest::checkNames(stubs, [&](const std::string& path) {
        CAPTURE(path);
        REQUIRE(hub.contains(path));
        if (asked)
            asked->push_back(path);
        return hub.at(path);
    });
}

const std::map<std::string, Names> kHub{
    {"hub", {"__class__", "__name__", "board", "fw_version", "i2c", "imu"}},
    {"hub.imu", {"__name__", "pitch"}},
    {"machine", {"__name__", "I2C", "SoftI2C"}},
    {"machine.I2C", {"__name__", "FAST", "scan"}},
    {"machine.SoftI2C", {"__name__", "FAST", "_instances", "scan", "stop"}},
};

} // namespace

TEST_CASE("A hub with the names of the stubs")
{
    Names asked;
    const hwtest::NameCheck result = check(kHub, &asked);
    CHECK(result.notOnHub.empty());
    CHECK(result.notInStubs.empty());
    CHECK(result.missingHere.empty());
    CHECK(result.found == 10);
    CHECK(asked == Names{"hub", "hub.imu", "machine", "machine.I2C", "machine.SoftI2C"}); // not hub.board
}

TEST_CASE("Names that only some boards have may be missing")
{
    auto hub = kHub;
    hub["hub"] = {"board", "fw_version"};
    hub.erase("hub.imu");
    hub["machine.SoftI2C"] = {"FAST", "scan"};
    const hwtest::NameCheck result = check(hub);
    CHECK(result.missingHere == Names{"hub.imu", "hub.i2c", "machine.SoftI2C.stop"});
    CHECK(result.notOnHub.empty());
    CHECK(result.notInStubs.empty());
}

TEST_CASE("Every other difference is found")
{
    auto hub = kHub;
    hub["hub"] = {"board", "i2c", "imu", "fw_versoin"};
    hub["hub.imu"] = {"pitch", "yaw"};
    hub["machine"] = {"SoftI2C"};
    hub.erase("machine.I2C");
    hub["machine.SoftI2C"] = {"stop", "start"};
    const hwtest::NameCheck result = check(hub);
    CHECK(result.notOnHub == Names{"hub.fw_version", "machine.I2C"});
    CHECK(result.notInStubs == Names{"hub.imu.yaw", "hub.fw_versoin", "machine.SoftI2C.start"});
    CHECK(result.missingHere.empty());
}

TEST_CASE("The app's stubs have all four packages")
{
    const auto stubs = docs::loadReference(base::locatePaths().value().resources.value() / "stubs",
                                           {.roots = {"hub", "lpf2", "machine", "remote"}, .titles = {}});
    REQUIRE(stubs);
    CHECK((*stubs)->roots().size() == 4);
}
