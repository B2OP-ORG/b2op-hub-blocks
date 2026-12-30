#include "base/Paths.h"

#include "TestSupport.h"
#include "base/Files.h"
#include "base/Strings.h"

#include <doctest/doctest.h>

using namespace b2op::base;
namespace fs = std::filesystem;

TEST_CASE("This program's paths")
{
    const Paths paths = locatePaths().value();
    CHECK(fs::exists(paths.executable));
    for (const fs::path& directory : {paths.config, paths.data, paths.state, paths.cache, paths.documents})
        CHECK(directory.is_absolute());
}

TEST_CASE("Resources are found next to the program")
{
    const b2op::test::TemporaryDirectory directory;
#ifdef _WIN32
    const fs::path program = directory.path() / "b2op-hub-editor.exe";
    const fs::path resources = directory.path() / "resources";
    const fs::path tools = directory.path() / "tools";
#else
    const fs::path program = directory.path() / "usr/bin/b2op-hub-editor";
    const fs::path resources = directory.path() / "usr/share/b2op-hub-editor";
    const fs::path tools = directory.path() / "usr/lib/b2op-hub-editor/tools";
#endif
    CHECK_FALSE(locatePaths(program, Environment::current()).value().tools.has_value());

    REQUIRE(writeFile(resources / "generated" / "version.json", "{}"));
    fs::create_directories(tools);
    const Paths paths = locatePaths(program, Environment::current()).value();
    CHECK(paths.resources == resources);
    CHECK(paths.tools == tools);
}

#ifndef _WIN32
TEST_CASE("XDG directories")
{
    const b2op::test::TemporaryDirectory home;
    Environment environment;
    environment.set("HOME", pathToUtf8(home.path()));

    SUBCASE("defaults")
    {
        const Paths paths = locatePaths("/usr/bin/x", environment).value();
        CHECK(paths.config == home.path() / ".config/b2op-hub-editor");
        CHECK(paths.data == home.path() / ".local/share/b2op-hub-editor");
        CHECK(paths.state == home.path() / ".local/state/b2op-hub-editor");
        CHECK(paths.cache == home.path() / ".cache/b2op-hub-editor");
        CHECK(paths.documents == home.path() / "Documents");
    }
    SUBCASE("variables, where relative ones do not count")
    {
        environment.set("XDG_CONFIG_HOME", "/etc/me");
        environment.set("XDG_STATE_HOME", "relative");
        environment.set("XDG_CACHE_HOME", "");
        const Paths paths = locatePaths("/usr/bin/x", environment).value();
        CHECK(paths.config == "/etc/me/b2op-hub-editor");
        CHECK(paths.state == home.path() / ".local/state/b2op-hub-editor");
        CHECK(paths.cache == home.path() / ".cache/b2op-hub-editor");
    }
    SUBCASE("translated documents folder")
    {
        REQUIRE(writeFile(home.path() / ".config/user-dirs.dirs",
                          "# comment\nXDG_DESKTOP_DIR=\"$HOME/Asztal\"\nXDG_DOCUMENTS_DIR=\"$HOME/Saját fájlok\"\n"));
        CHECK(locatePaths("/usr/bin/x", environment).value().documents == home.path() / "Saját fájlok");

        REQUIRE(writeFile(home.path() / ".config/user-dirs.dirs", "XDG_DOCUMENTS_DIR=\"/data/docs\"\n"));
        CHECK(locatePaths("/usr/bin/x", environment).value().documents == "/data/docs");
    }
}
#endif
