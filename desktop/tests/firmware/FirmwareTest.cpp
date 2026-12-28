// Firmware updates without a hub: versions and the catalog (tests/firmwareVersions.spec.ts),
// manifests, the download store (a folder as the server), and esptool's command lines, output and
// a fake esptool.

#include "firmware/Catalog.h"
#include "firmware/ErrorKeys.h"
#include "firmware/Esptool.h"
#include "firmware/Store.h"

#include "TestSupport.h"
#include "base/Files.h"
#include "base/Http.h"
#include "base/Process.h"
#include "base/Sha256.h"
#include "base/Strings.h"

#include <doctest/doctest.h>

using namespace b2op;
using namespace b2op::firmware;
using base::Json;
namespace fs = std::filesystem;

namespace
{

const std::string kBase = "https://fw.b2op.com/bin";

/// A catalog as tools/fw_deploy.sh publishes it.
Json catalogJson()
{
    return Json::parse(R"({
      "B2OP Hub": {
        "v1.1.0": {
          "folder": "b2op_hub_v1.1.0", "latestFwVersion": "v2.7.0",
          "manifestFile": "https://fw.b2op.com/bin/b2op_hub_v1.1.0/v2.7.0/manifest.json",
          "versions": {"v2.6.0": "https://fw.b2op.com/bin/b2op_hub_v1.1.0/v2.6.0/manifest.json",
                       "v2.7.0": "https://fw.b2op.com/bin/b2op_hub_v1.1.0/v2.7.0/manifest.json"},
          "description": "The B2OP Hub (hardware revision v1.1.0).", "prepare": "Turn off the hub.", "category": "B2OP"
        },
        "v1.0.2": {"latestFwVersion": "v2.7.0", "manifestFile": "b2op_hub_v1.0.2/v2.7.0/manifest.json", "category": "B2OP"}
      },
      "Generic ESP32-S3": {
        "v1.0.0": {"latestFwVersion": "v2.7.0", "manifestFile": "https://fw.b2op.com/bin/generic_esp32s3/v2.7.0/manifest.json",
                   "category": "Generic modules", "aliases": ["esp32-s3-wroom-1"]}
      },
      "Broken": {"v1": {"description": "no version / manifest"}}
    })");
}

std::vector<std::string> names(const std::vector<Catalog::Group>& groups)
{
    std::vector<std::string> out;
    for (const Catalog::Group& g : groups)
        for (const Catalog::Board& b : g.boards)
            out.push_back(b.board);
    return out;
}

} // namespace

TEST_CASE("versions: semver, newer, development builds")
{
    CHECK(parseSemver("v1.2.3") == std::array{1, 2, 3});
    CHECK(parseSemver("1.2.3") == std::array{1, 2, 3});
    CHECK(parseSemver("v2") == std::array{2, 0, 0});
    CHECK(isNewer("v2.0.0", "v1.0.0"));
    CHECK(isNewer("v1.1.0", "v1.0.0"));
    CHECK(isNewer("v1.0.1", "v1.0.0"));
    CHECK_FALSE(isNewer("v1.0.0", "v1.0.0"));
    CHECK_FALSE(isNewer("v1.0.0", "v1.1.0"));
    CHECK_FALSE(isNewer("v1.9.0", "v2.0.0"));
    CHECK(isDevBuild("v1.1.0-dirty"));
    CHECK(isDevBuild("v1.1.0+abc1234"));
    CHECK_FALSE(isDevBuild("v1.1.0"));
    CHECK_FALSE(isDevBuild(""));
}

TEST_CASE("the catalog lists every board revision, skipping incomplete entries")
{
    const Catalog c = Catalog::parse(catalogJson(), kBase + "/manifest.json");
    CHECK(c.boards() == std::vector<std::string>{"B2OP Hub", "Generic ESP32-S3"});
    REQUIRE(c.find("B2OP Hub", "v1.1.0"));
    CHECK(c.find("B2OP Hub", "v1.1.0")->prepare == "Turn off the hub.");
    CHECK(c.find("Generic ESP32-S3", "v1.0.0")->manifestUrl == kBase + "/generic_esp32s3/v2.7.0/manifest.json");
    // Relative addresses against the catalog's.
    CHECK(c.find("B2OP Hub", "v1.0.2")->manifestUrl == kBase + "/b2op_hub_v1.0.2/v2.7.0/manifest.json");
    std::vector<std::string> revisions;
    for (const Entry* e : c.revisions("B2OP Hub"))
        revisions.push_back(e->revision);
    CHECK(revisions == std::vector<std::string>{"v1.1.0", "v1.0.2"});
    CHECK_FALSE(c.find("Broken", "v1"));
    CHECK(c.entries().size() == 3);
    CHECK(c.find("B2OP Hub", "v1.1.0")->manifestOf("v2.6.0") == kBase + "/b2op_hub_v1.1.0/v2.6.0/manifest.json");
    CHECK(c.find("B2OP Hub", "v1.1.0")->manifestOf("v9") == "");
    CHECK(Catalog::parse(Json::array(), "x").entries().empty());
}

TEST_CASE("boards are grouped by category and found by their aliases")
{
    const Catalog c = Catalog::parse(catalogJson(), kBase + "/manifest.json");
    std::vector<std::string> categories;
    for (const Catalog::Group& g : c.groups())
        categories.push_back(g.category);
    CHECK(categories == std::vector<std::string>{"B2OP", "Generic modules"});
    CHECK(names(c.groups("wroom")) == std::vector<std::string>{"Generic ESP32-S3"});
    CHECK(c.groups("wroom")[0].boards[0].matchedAliases == std::vector<std::string>{"esp32-s3-wroom-1"});
    CHECK(names(c.groups("esp32s3")) == std::vector<std::string>{"Generic ESP32-S3"});
    CHECK(names(c.groups("hub revision")) == std::vector<std::string>{"B2OP Hub"});
    CHECK(c.groups("nothing like it").empty());
}

TEST_CASE("a version's manifest: chip, parts with offsets, checksums when given")
{
    const Json json = Json::parse(R"({"name": "B2OP Hub", "version": "2.7.7", "builds": [{"chipFamily": "ESP32-S3", "parts": [
        {"path": "bootloader.bin", "offset": 0},
        {"path": "micropython.bin", "offset": 65536, "sha256": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "size": 12}]}]})");
    const Manifest m = parseManifest(json, kBase + "/b2op_hub/v2.7.7/manifest.json").value();
    CHECK(m.chipFamily == "ESP32-S3");
    REQUIRE(m.parts.size() == 2);
    CHECK(m.parts[1].url == kBase + "/b2op_hub/v2.7.7/micropython.bin");
    CHECK(m.parts[1].offset == 65536);
    CHECK(m.parts[1].size == 12);
    CHECK_FALSE(m.parts[0].sha256);
    CHECK_FALSE(m.verifiable());
    CHECK(chipArgument("ESP32-S3") == "esp32s3");
    CHECK(chipArgument("ESP32-C61") == "esp32c61");
    CHECK_FALSE(parseManifest(Json::parse(R"({"builds": []})"), "x"));
    CHECK_FALSE(parseManifest(Json::parse(R"({"builds": [{"chipFamily": "ESP32", "parts": [{"path": "../../etc/x", "offset": 0}]}]})"), "x"));
}

TEST_CASE("downloads go to the cache, are checked, and are there again offline")
{
    test::TemporaryDirectory dir;
    // A folder as the server.
    const fs::path server = dir.path() / "server";
    const std::string boot = "BOOT", app = "APPLICATION";
    REQUIRE(base::writeFile(server / "hub" / "v2" / "bootloader.bin", boot));
    REQUIRE(base::writeFile(server / "hub" / "v2" / "micropython.bin", app));
    const Json manifest = {{"name", "Hub"},
                           {"version", "2"},
                           {"builds",
                            {{{"chipFamily", "ESP32-S3"},
                              {"parts",
                               {{{"path", "bootloader.bin"}, {"offset", 0}, {"sha256", base::sha256Hex(boot)}, {"size", boot.size()}},
                                {{"path", "micropython.bin"}, {"offset", 65536}, {"sha256", base::sha256Hex(app)}, {"size", app.size()}}}}}}}};
    REQUIRE(base::writeFile(server / "hub" / "v2" / "manifest.json", manifest.dump()));
    const Json catalog = {{"Hub", {{"v1", {{"latestFwVersion", "v2"}, {"manifestFile", "hub/v2/manifest.json"}, {"folder", "hub"}}}}}};
    REQUIRE(base::writeFile(server / "manifest.json", catalog.dump()));

    const Store store(dir.path() / "cache");
    bool fromCache = true;
    const Catalog c = store.catalog(base::fileUrl(server / "manifest.json"), {}, &fromCache).value();
    CHECK_FALSE(fromCache);
    const Entry& entry = *c.find("Hub", "v1");
    std::uint64_t last = 0;
    const LocalFirmware got = store.fetch(entry, "v2", {}, [&](std::uint64_t done, std::optional<std::uint64_t> total) {
                                      last = done;
                                      CHECK(total == boot.size() + app.size());
                                  }).value();
    CHECK(got.verified);
    CHECK_FALSE(got.offline);
    CHECK(last == boot.size() + app.size());
    REQUIRE(got.files.size() == 2);
    CHECK(base::readFile(got.files[1]).value() == app);

    SUBCASE("again: from the cache, without downloading")
    {
        const LocalFirmware again = store.fetch(entry, "v2").value();
        CHECK(again.offline);
    }
    SUBCASE("the server gone: catalog and files from the cache")
    {
        fs::remove_all(server);
        const Catalog old = store.catalog(base::fileUrl(server / "manifest.json"), {}, &fromCache).value();
        CHECK(fromCache);
        const LocalFirmware offline = store.fetch(*old.find("Hub", "v1"), "v2").value();
        CHECK(offline.offline);
        CHECK(offline.verified);
    }
    SUBCASE("a damaged file on the server is refused")
    {
        fs::remove_all(dir.path() / "cache");
        REQUIRE(base::writeFile(server / "hub" / "v2" / "micropython.bin", "APPLICATIOM"));
        const base::Result<LocalFirmware> bad = store.fetch(entry, "v2");
        REQUIRE_FALSE(bad);
        CHECK(bad.error().key == errors::kChecksum);
        CHECK_FALSE(fs::exists(store.folderOf(entry, "v2") / "micropython.bin"));
    }
    SUBCASE("a folder the user chose")
    {
        const LocalFirmware local = Store::fromFolder(server / "hub" / "v2").value();
        CHECK(local.manifest.chipFamily == "ESP32-S3");
        CHECK(local.verified);
    }
}

TEST_CASE("esptool 4 and 5: command lines")
{
    const Esptool four{"esptool.py", {}, {4, 7, 0, {}}};
    const Esptool five{"python3", {"-I", "start.py"}, {5, 7, 0, {}}};
    FlashOptions options{.chip = "esp32s3", .port = "/dev/ttyACM0", .baud = 460800, .eraseAll = false, .parts = {{0, "boot.bin"}, {65536, "app.bin"}}};
    CHECK(writeArguments(four, options) == std::vector<std::string>{"--chip", "esp32s3", "--port", "/dev/ttyACM0", "--baud", "460800", "--before", "default_reset",
                                                                    "--after", "hard_reset", "write_flash", "0x0", "boot.bin", "0x10000", "app.bin"});
    options.eraseAll = true;
    CHECK(writeArguments(five, options) == std::vector<std::string>{"-I", "start.py", "--chip", "esp32s3", "--port", "/dev/ttyACM0", "--baud", "460800", "--before",
                                                                    "default-reset", "--after", "hard-reset", "write-flash", "--erase-all", "0x0", "boot.bin",
                                                                    "0x10000", "app.bin"});
    CHECK(chipIdArguments(four, "COM3", 115200) ==
          std::vector<std::string>{"--port", "COM3", "--baud", "115200", "--before", "default_reset", "--after", "no_reset", "chip_id"});
    CHECK(chipIdArguments(five, "COM3", 115200).back() == "chip-id");
}

TEST_CASE("esptool's output: version, chip, progress; unknown lines are kept")
{
    CHECK(esptoolVersionIn("esptool v5.7.0\n5.7.0\n")->toString() == "5.7.0");
    CHECK(esptoolVersionIn("esptool.py v4.7.0\n4.7.0")->major == 4);
    CHECK_FALSE(esptoolVersionIn("command not found"));
    CHECK(chipIn("Connecting....\nChip is ESP32-S3 (QFN56) (revision v0.2)\n") == "ESP32-S3");
    CHECK(chipIn("Chip type:          ESP32-C3 (QFN32) (revision v0.4)") == "ESP32-C3");
    CHECK_FALSE(chipIn("No serial data received."));
    CHECK(sameChip("ESP32-S3", "esp32s3"));
    CHECK_FALSE(sameChip("ESP32-S3", "ESP32-S2"));

    // Two parts of 100 and 300 bytes.
    SUBCASE("version 4")
    {
        FlashProgress p({{0, 100}, {0x10000, 300}});
        p.feed("esptool.py v4.7.0\nSerial port /dev/ttyACM0\nConnecting...\nChip is ESP32-S3\nWriting at 0x00000000... (100 %)\r");
        p.feed("Wrote 100 bytes (90 compressed) at 0x00000000 in 0.1 seconds\nWriting at 0x00010000... (50 ");
        p.feed("%)\rsomething new\n");
        CHECK(p.stage() == FlashProgress::Stage::Writing);
        CHECK(p.fraction() == doctest::Approx(0.625));
        const std::vector<std::string> lines = p.takeLines();
        CHECK(std::ranges::find(lines, "something new") != lines.end());
        p.feed("Wrote 300 bytes at 0x00010000 in 1 seconds\nHash of data verified.\nHard resetting via RTS pin...\n");
        CHECK(p.fraction() == doctest::Approx(1.0));
        CHECK(p.stage() == FlashProgress::Stage::Restarting);
    }
    SUBCASE("version 5")
    {
        FlashProgress p({{0, 100}, {0x10000, 300}});
        p.feed("esptool v5.7.0\nConnected to ESP32-S3 on /dev/ttyACM0:\nWriting at 0x00010000 [=====>        ]  25.0% 75/300 bytes...\r");
        CHECK(p.fraction() == doctest::Approx((100 + 75) / 400.0));
        p.feed("\nA fatal error occurred: The chip stopped responding.\n");
        CHECK(p.error() == "A fatal error occurred: The chip stopped responding.");
    }
}

TEST_CASE("a fake esptool: the version, and its arguments as given")
{
    test::TemporaryDirectory dir;
    const fs::path fake = dir.path() / ("esptool" + test::helperProgram().extension().string());
    fs::copy_file(test::helperProgram(), fake);
    fs::path script = fake;
    script += ".fake.json";
    REQUIRE(base::writeFile(script, R"({"version": {"output": ["esptool v5.7.0\n5.7.0\n"]}, "*": {"output": ["?"], "exit": 2}})"));
    const base::Result<Esptool> probed = probeEsptool(fake);
    INFO((probed ? std::string() : probed.error().key + " " + probed.error().detail));
    REQUIRE(probed);
    const Esptool tool = *probed;
    CHECK(tool.major() == 5);
    REQUIRE(base::writeFile(script, R"({"version": {"output": ["esptool v6.0.0\n"]}})"));
    const base::Result<Esptool> tooNew = probeEsptool(fake);
    REQUIRE_FALSE(tooNew);
    CHECK(tooNew.error().key == errors::kEsptoolVersion);
    fs::path args = fake;
    args += ".args";
    CHECK(base::readFile(args).value() == "version\nversion\n");
}

TEST_CASE("the bundled esptool: wheels unpacked once for this Python, run by it")
{
    std::optional<fs::path> python;
    for (const char* name : {"python3", "python"})
        if (const auto found = base::findPrograms(name, base::Environment::current()); !found.empty() && !python)
            python = found.front();
    if (!python)
    {
        MESSAGE("no Python here: skipped");
        return;
    }
    test::TemporaryDirectory dir;
    const fs::path wheels = dir.path() / "esptool wheels";
    fs::create_directories(wheels);
    fs::copy_file(fs::path(B2OP_SOURCE_DIR) / "tools" / "esptool-bundle" / "unpack.py", wheels / "unpack.py");
    // A wheel that plays esptool 5.
    const fs::path wheel = wheels / "esptool-5.1.0-py3-none-any.whl";
    base::ProcessOptions make;
    make.program = *python;
    make.arguments = {"-I", "-c",
                      "import sys, zipfile\n"
                      "with zipfile.ZipFile(sys.argv[1], 'w') as z:\n"
                      "    z.writestr('esptool/__init__.py', 'import sys\\ndef _main():\\n    print(\"esptool v5.1.0\")\\n    return 0\\n')\n",
                      base::pathToUtf8(wheel)};
    REQUIRE(base::runProcess(make, std::chrono::seconds(30)).value().exitCode == 0);
    const Json index = {{"distributions", {"esptool"}},
                        {"wheels", {{{"file", "esptool-5.1.0-py3-none-any.whl"}, {"sha256", base::sha256Hex(base::readFile(wheel).value())}}}}};
    REQUIRE(base::writeFile(wheels / "index.json", index.dump()));
    EsptoolSources sources;
    sources.wheels = wheels;
    sources.unpackTarget = dir.path() / "data" / "esptool";
    sources.python = [&](std::stop_token) -> base::Result<fs::path> { return *python; };
    sources.locator.searchWellKnown = false;
    sources.locator.environment.set("PATH", "");
    const base::Result<Esptool> tool = findEsptool(sources);
    INFO((tool ? std::string() : tool.error().key + " " + tool.error().detail));
    REQUIRE(tool);
    CHECK(tool->version.toString() == "5.1.0");
    CHECK(tool->program == *python);
    REQUIRE(tool->prefix.size() == 2);
    CHECK(tool->prefix[1].ends_with("run_esptool.py"));
    // A damaged wheel is refused; nothing else is found here.
    fs::remove_all(sources.unpackTarget);
    REQUIRE(base::writeFile(wheels / "index.json",
                            Json{{"distributions", {"esptool"}}, {"wheels", {{{"file", "esptool-5.1.0-py3-none-any.whl"}, {"sha256", std::string(64, '0')}}}}}.dump()));
    CHECK_FALSE(findEsptool(sources));
    // A Python the wheels don't cover: exit 3.
    REQUIRE(base::writeFile(wheels / "index.json", Json{{"distributions", {"esptool", "cffi"}}, {"wheels", Json::array()}}.dump()));
    const base::Result<Esptool> none = findEsptool(sources);
    REQUIRE_FALSE(none);
    CHECK(none.error().key == errors::kNoWheels);
}
