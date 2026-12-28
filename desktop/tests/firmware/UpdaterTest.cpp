// The whole update against a simulated hub and a fake esptool: the hub lets go of the port, the
// files come from a folder as the server, the chip is checked, the parts written, the hub comes
// back with the new version. And every way it can go wrong.

#include "firmware/ErrorKeys.h"
#include "firmware/Updater.h"

#include "FakeLinks.h"
#include "TestSupport.h"
#include "base/Files.h"
#include "base/Http.h"
#include "base/Sha256.h"
#include "base/Strings.h"
#include "device/DeviceManager.h"
#include "i18n/Translations.h"

#include <doctest/doctest.h>

#include <thread>

using namespace b2op;
using namespace b2op::firmware;
using namespace std::chrono_literals;
using base::Json;
using device::DeviceManager;
using device::MockHub;
namespace fs = std::filesystem;

namespace
{

const char* kChipS3 = "esptool v5.7.0\nConnecting....\nConnected to ESP32-S3 on /dev/ttyACM0:\nChip type:          ESP32-S3 (QFN56) (revision v0.2)\n";

struct Setup
{
    explicit Setup(Json esptool)
    {
        i18n::setTranslations(i18n::Translations::load(fs::path(B2OP_SOURCE_DIR) / "data" / "generated" / "i18n").value());
        // The server.
        const fs::path server = dir.path() / "server";
        const Json manifest = {{"name", "B2OP Hub"},
                               {"version", "2.8.0"},
                               {"builds",
                                {{{"chipFamily", "ESP32-S3"},
                                  {"parts",
                                   {{{"path", "bootloader.bin"}, {"offset", 0}, {"sha256", base::sha256Hex("BOOT")}, {"size", 4}},
                                    {{"path", "micropython.bin"}, {"offset", 65536}}}}}}}};
        REQUIRE(base::writeFile(server / "hub" / "v2.8.0" / "manifest.json", manifest.dump()));
        REQUIRE(base::writeFile(server / "hub" / "v2.8.0" / "bootloader.bin", "BOOT"));
        REQUIRE(base::writeFile(server / "hub" / "v2.8.0" / "micropython.bin", std::string(5000, 'x')));
        const Json catalog = {{"B2OP Hub", {{"1.0.0", {{"latestFwVersion", "v2.8.0"}, {"manifestFile", "hub/v2.8.0/manifest.json"}, {"folder", "hub"}}}}}};
        REQUIRE(base::writeFile(server / "manifest.json", catalog.dump()));
        entry = *store.catalog(base::fileUrl(server / "manifest.json")).value().find("B2OP Hub", "1.0.0");
        // The fake esptool.
        fake = dir.path() / ("esptool" + test::helperProgram().extension().string());
        fs::copy_file(test::helperProgram(), fake);
        setEsptool(std::move(esptool));
        // The hub.
        MockHub::Options options;
        options.chipId = "0000000000AA";
        options.firmware = "v2.7.0";
        hub = std::make_shared<MockHub>(std::move(options));
        world->plug("/dev/ttyACM0", hub, "SAA");
        REQUIRE(until([&] { return !manager.found().empty(); }));
        std::optional<base::Result<std::string>> connected;
        manager.connect(manager.found().front(), [&](base::Result<std::string> r) { connected = std::move(r); });
        REQUIRE(until([&] { return connected.has_value(); }));
        key = connected->value();
    }
    void setEsptool(const Json& script)
    {
        fs::path file = fake;
        file += ".fake.json";
        REQUIRE(base::writeFile(file, script.dump()));
    }
    std::vector<std::string> esptoolCalls() const
    {
        fs::path file = fake;
        file += ".args";
        std::vector<std::string> out;
        for (const std::string_view line : base::splitLines(base::readFile(file).value_or("")))
            if (!line.empty())
                out.emplace_back(line);
        return out;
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
            updater.tick();
            std::this_thread::sleep_for(1ms);
        }
        return true;
    }
    Updater::Job job()
    {
        return {.entry = entry, .version = "v2.8.0", .port = "/dev/ttyACM0", .baud = 460800, .eraseAll = false, .folder = {}, .hubKey = key,
                .returnTime = 2s};
    }
    bool finished()
    {
        return until([&] { return !updater.running(); });
    }

    test::TemporaryDirectory dir;
    base::MainQueue queue;
    std::shared_ptr<test::FakeWorld> world = std::make_shared<test::FakeWorld>();
    DeviceManager manager{{.queue = queue, .serial = std::make_unique<test::FakeSerialPorts>(world), .portInterval = 10ms}};
    Store store{dir.path() / "cache"};
    fs::path fake;
    Updater updater{{.devices = manager,
                     .queue = queue,
                     .store = store,
                     .findEsptool =
                         [this] {
                             return [path = fake](std::stop_token stop) { return probeEsptool(path, {}, stop); };
                         }}};
    Entry entry;
    std::shared_ptr<MockHub> hub;
    std::string key;
};

Json esptool(const std::string& chip, Json write)
{
    return {{"version", {{"output", {"esptool v5.7.0\n5.7.0\n"}}}}, {"chip-id", {{"output", {chip}}}}, {"write-flash", std::move(write)}};
}

const Json kWrites = {{"output",
                       {"Connected to ESP32-S3 on /dev/ttyACM0:\nWriting at 0x00000000 [==] 100.0% 4/4 bytes...\r", 50,
                        "Wrote 4 bytes at 0x00000000 in 0.1 seconds\nWriting at 0x00010000 [=>   ] 50.0% 2500/5000 bytes...\r", 50,
                        "Wrote 5000 bytes at 0x00010000 in 0.1 seconds\nHash of data verified.\nHard resetting via RTS pin...\n"}}};

} // namespace

TEST_CASE("an update: the hub lets go, the files are checked, the chip, written, back with the new version")
{
    Setup s(esptool(kChipS3, kWrites));
    s.updater.start(s.job());
    CHECK(s.updater.phase() == Updater::Phase::Freeing);
    REQUIRE(s.until([&] { return s.updater.phase() == Updater::Phase::Writing || !s.updater.running(); }));
    REQUIRE(s.updater.phase() == Updater::Phase::Writing);
    CHECK_FALSE(s.manager.find(s.key));
    // The new firmware, as the board starts again after writing.
    s.hub->setFirmware("v2.8.0");
    REQUIRE(s.finished());
    INFO(base::Json(s.updater.log()).dump(2));
    CHECK(s.updater.phase() == Updater::Phase::Done);
    CHECK(s.updater.newVersion() == "v2.8.0");
    CHECK(s.manager.find(s.key));
    // Not every part had a checksum.
    CHECK_FALSE(s.updater.verified());
    const std::vector<std::string> calls = s.esptoolCalls();
    REQUIRE(calls.size() == 3);
    CHECK(calls[0] == "version");
    CHECK(calls[1] == "--port /dev/ttyACM0 --baud 460800 --before default-reset --after no-reset chip-id");
    const fs::path folder = s.store.folderOf(s.entry, "v2.8.0");
    CHECK(calls[2] == "--chip esp32s3 --port /dev/ttyACM0 --baud 460800 --before default-reset --after hard-reset write-flash 0x0 " +
                          base::pathToUtf8(folder / "bootloader.bin") + " 0x10000 " + base::pathToUtf8(folder / "micropython.bin"));
    const std::vector<std::string> log = s.updater.log();
    CHECK(std::ranges::find(log, "Hash of data verified.") != log.end());
}

TEST_CASE("what can go wrong: another chip, esptool fails, the old version, no return, cancel")
{
    SUBCASE("another chip: nothing is written")
    {
        Setup s(esptool("Chip is ESP32-C3 (QFN32) (revision v0.4)\n", kWrites));
        s.updater.start(s.job());
        REQUIRE(s.finished());
        REQUIRE(s.updater.error());
        CHECK(s.updater.error()->key == errors::kWrongChip);
        CHECK(s.esptoolCalls().size() == 2);
    }
    SUBCASE("no chip answers")
    {
        Setup s({{"version", {{"output", {"esptool v4.7.0\n"}}}}, {"chip_id", {{"output", {"A fatal error occurred: Failed to connect to Espressif device: No serial data received.\n"}}, {"exit", 2}}}});
        s.updater.start(s.job());
        REQUIRE(s.finished());
        REQUIRE(s.updater.error());
        CHECK(s.updater.error()->key == errors::kNoChip);
        CHECK(s.esptoolCalls().back().ends_with("--before default_reset --after no_reset chip_id"));
    }
    SUBCASE("writing fails: the error line")
    {
        Setup s(esptool(kChipS3, {{"output", {"Writing at 0x00010000 [=>] 10.0%\nA fatal error occurred: The chip stopped responding.\n"}}, {"exit", 2}}));
        s.updater.start(s.job());
        REQUIRE(s.finished());
        REQUIRE(s.updater.error());
        CHECK(s.updater.error()->key == errors::kFlashFailed);
        CHECK(s.updater.error()->detail == "A fatal error occurred: The chip stopped responding.");
    }
    SUBCASE("the hub still reports its old version")
    {
        Setup s(esptool(kChipS3, kWrites));
        s.updater.start(s.job());
        REQUIRE(s.finished());
        REQUIRE(s.updater.error());
        CHECK(s.updater.error()->key == errors::kOldVersion);
        CHECK(s.updater.newVersion() == "v2.7.0");
    }
    SUBCASE("the port does not come back")
    {
        Setup s(esptool(kChipS3, kWrites));
        s.updater.start(s.job());
        REQUIRE(s.until([&] { return s.updater.phase() == Updater::Phase::Writing; }));
        s.world->unplug("/dev/ttyACM0");
        REQUIRE(s.finished());
        REQUIRE(s.updater.error());
        CHECK(s.updater.error()->key == errors::kNotBack);
    }
    SUBCASE("cancel while writing")
    {
        Setup s(esptool(kChipS3, {{"output", {"Writing at 0x00000000 [=] 10.0%\r", 20000}}}));
        s.updater.start(s.job());
        const bool writing = s.until([&] { return s.updater.phase() == Updater::Phase::Writing && s.updater.fraction().value_or(0) > 0; });
        INFO(base::Json(s.updater.log()).dump(2) << " phase " << static_cast<int>(s.updater.phase()) << " " << s.updater.fraction().value_or(-1));
        REQUIRE(writing);
        const auto at = std::chrono::steady_clock::now();
        s.updater.cancel();
        CHECK(s.updater.phase() == Updater::Phase::Cancelled);
        s.until([] { return false; }, 200ms);
        CHECK(std::chrono::steady_clock::now() - at < 5s);
    }
}
