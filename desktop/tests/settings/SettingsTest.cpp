#include "settings/Schema.h"
#include "settings/SettingsFile.h"

#include "TestSupport.h"
#include "base/Files.h"
#include "base/Strings.h"

#include <doctest/doctest.h>

using namespace b2op;
using namespace b2op::settings;
using namespace std::chrono_literals;

namespace
{

Settings parse(const char* text)
{
    return Settings(base::parseJson(text).value());
}

} // namespace

TEST_CASE("Missing settings have their defaults")
{
    const Settings s;
    CHECK(s.get(kDarkMode));
    CHECK(s.get(kLanguage) == "auto");
    CHECK(s.get(kToolboxBlockScale) == 0.75);
    CHECK(s.getInt(kFontSize) == 15);
    CHECK(s.get(kReloadPythonMode) == "off");
    CHECK(s.get(kReloadPythonDelay) == 2);
    CHECK(s.get(kAutoCloseQuotes) == "languageDefined");
    CHECK(s.tools().empty());
    CHECK(s.shortcuts().empty());
}

TEST_CASE("Values of the wrong kind or range count as missing or are clamped")
{
    const Settings s = parse(R"({"darkMode": "yes", "language": 5, "toolboxBlockScale": 99, "zoom": "big",
        "renderer": "quantum", "codeEditor": {"fontSize": 2, "cursorStyle": "block"}, "autoReload": 7,
        "tools": {"python3": "/opt/Saját/python", "ty": "", "esptool": 5, "other": "x"}, "shortcuts": []})");
    CHECK(s.get(kDarkMode));
    CHECK(s.get(kLanguage) == "auto");
    CHECK(s.get(kToolboxBlockScale) == 1.5);
    CHECK(s.get(kZoom) == 1);
    CHECK(s.get(kRenderer) == "auto");
    CHECK(s.getInt(kFontSize) == 8);
    CHECK(s.get(kCursorStyle) == "block");
    CHECK(s.get(kReloadBlocksMode) == "off");
    CHECK(s.tools().size() == 1);
    CHECK(s.tools().at(base::Tool::Python) == base::pathFromUtf8("/opt/Saját/python"));
    CHECK(s.shortcuts().empty());
    CHECK(Settings(base::Json(5)).get(kDarkMode));
}

TEST_CASE("Changes keep everything else, including unknown entries and their order")
{
    Settings s = parse(R"({"fromTheFuture": {"a": 1}, "darkMode": true, "codeEditor": {"hologram": true}})");
    s.set(kDarkMode, false);
    s.set(kFontSize, 18);
    s.set(kZoom, 1.1);
    s.set(kReloadBlocksMode, "delay");
    s.set(kReloadBlocksMode, "nonsense");
    s.setShortcut("view.zoomIn", "Ctrl+J");
    s.setTool(base::Tool::Ty, base::pathFromUtf8("/opt/ty"));
    CHECK(s.json().dump() ==
          R"({"fromTheFuture":{"a":1},"darkMode":false,"codeEditor":{"hologram":true,"fontSize":18},"zoom":1.1,)"
          R"("autoReload":{"blocks":{"mode":"delay"}},"shortcuts":{"view.zoomIn":"Ctrl+J"},"tools":{"ty":"/opt/ty"}})");

    s.reset(kFontSize.path);
    s.reset(kRenderer.path);
    s.resetShortcut("view.zoomIn");
    s.resetTool(base::Tool::Ty);
    CHECK(s.getInt(kFontSize) == 15);
    CHECK(s.json()["codeEditor"].dump() == R"({"hologram":true})");
    CHECK(s.shortcuts().empty());
    CHECK(s.tools().empty());
}

TEST_CASE("A reset takes groups that become empty out too")
{
    Settings s = parse(R"({"autoReload": {"blocks": {"mode": "delay"}, "python": {"mode": "focus"}}})");
    s.reset(kReloadBlocksMode.path);
    CHECK(s.json().dump() == R"({"autoReload":{"python":{"mode":"focus"}}})");
    s.reset(kReloadPythonMode.path);
    CHECK(s.json().dump() == "{}");
    CHECK_FALSE(s.isSet("autoReload"));
}

TEST_CASE("The revision grows only with real changes")
{
    Settings s;
    s.set(kDarkMode, true);
    const unsigned before = s.revision();
    s.set(kDarkMode, true);
    s.reset(kRenderer.path);
    CHECK(s.revision() == before);
    s.set(kDarkMode, false);
    CHECK(s.revision() > before);
}

TEST_CASE("The file is written once after the last change")
{
    const test::TemporaryDirectory directory;
    const std::filesystem::path path = directory.path() / "config" / "settings.json";
    SettingsFile file(path);
    CHECK_FALSE(file.error());
    const SettingsFile::Clock::time_point start{};
    REQUIRE(file.saveWhenSettled(start));
    CHECK_FALSE(std::filesystem::exists(path));

    file.settings().set(kZoom, 1.5);
    REQUIRE(file.saveWhenSettled(start));
    CHECK(file.nextSave() == start + SettingsFile::kDelay);
    file.settings().set(kZoom, 2);
    REQUIRE(file.saveWhenSettled(start + 400ms));
    REQUIRE(file.saveWhenSettled(start + 800ms));
    CHECK_FALSE(std::filesystem::exists(path));
    REQUIRE(file.saveWhenSettled(start + 900ms));
    CHECK(base::readFile(path).value() == "{\n  \"zoom\": 2\n}\n");
    CHECK_FALSE(file.nextSave());

    file.settings().set(kDarkMode, false);
    REQUIRE(file.save());
    CHECK(SettingsFile(path).settings().get(kZoom) == 2);
    CHECK_FALSE(SettingsFile(path).settings().get(kDarkMode));
}

TEST_CASE("A damaged file is kept aside")
{
    const test::TemporaryDirectory directory;
    const std::filesystem::path path = directory.path() / "settings.json";
    for (const char* content : {"{\"darkMode\": fal", "[1]"})
    {
        REQUIRE(base::writeFile(path, content));
        SettingsFile file(path);
        REQUIRE(file.error());
        CHECK(file.settings().get(kDarkMode));
        const std::filesystem::path kept = file.keepDamagedFile().value();
        CHECK(kept.filename() == "settings.damaged.json");
        CHECK(base::readFile(kept).value() == content);
        CHECK_FALSE(std::filesystem::exists(path));
    }
}
