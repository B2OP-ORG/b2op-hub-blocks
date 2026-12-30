#include "base/ToolLocator.h"

#include "TestSupport.h"
#include "base/ErrorKeys.h"
#include "base/Files.h"

#include <doctest/doctest.h>

using namespace b2op::base;
using b2op::test::environmentWithPath;
using b2op::test::makeFakeProgram;
namespace fs = std::filesystem;

namespace
{

ToolLookup locate(Tool tool, Environment environment)
{
    ToolLocator::Options options;
    options.environment = std::move(environment);
    options.searchWellKnown = false;
    return ToolLocator(std::move(options)).locate(tool);
}

} // namespace

TEST_CASE("Tools are found in the PATH with their version")
{
    const b2op::test::TemporaryDirectory directory;
    const fs::path python = makeFakeProgram(directory.path(), "python3", "Python 3.12.3\n");
    const fs::path esptool = makeFakeProgram(directory.path(), "esptool", "esptool.py v4.7.0\n4.7.0\n");
    const fs::path ty = makeFakeProgram(directory.path(), "ty", "ty 1.3.0 (03388ac37 2026-12-07)\n");
    const Environment environment = environmentWithPath({directory.path()});

    const ToolLookup lookup = locate(Tool::Python, environment);
    REQUIRE(lookup.tool);
    CHECK(lookup.tool->program == python);
    CHECK(lookup.tool->version == Version{3, 12, 3, {}});
    CHECK(lookup.tool->origin == ToolOrigin::Path);
    CHECK(lookup.rejected.empty());
    CHECK(locate(Tool::Esptool, environment).tool.value().program == esptool);
    CHECK(locate(Tool::Ty, environment).tool.value().program == ty);
}

TEST_CASE("ty before 1.0 is not used: its settings differ")
{
    const b2op::test::TemporaryDirectory directory;
    makeFakeProgram(directory.path(), "ty", "ty 0.0.1-alpha.8 (abc 2025-05-01)\n");
    const ToolLookup lookup = locate(Tool::Ty, environmentWithPath({directory.path()}));
    REQUIRE(!lookup.tool);
    REQUIRE(lookup.rejected.size() == 1);
    CHECK(lookup.rejected[0].reason.key == b2op::base::errors::kToolTooOld);
}

TEST_CASE("Nothing installed")
{
    const b2op::test::TemporaryDirectory directory;
    const ToolLookup lookup = locate(Tool::Python, environmentWithPath({directory.path()}));
    REQUIRE_FALSE(lookup.tool);
    CHECK(lookup.tool.error().key == errors::kToolNotFound);
}

TEST_CASE("Versions outside the supported range")
{
    const b2op::test::TemporaryDirectory directory;
    const Environment environment = environmentWithPath({directory.path()});
    const auto check = [&](Tool tool, const char* name, const char* output) {
        makeFakeProgram(directory.path(), name, output);
        const ToolLookup lookup = locate(tool, environment);
        return lookup.tool ? std::string("ok") : lookup.tool.error().key;
    };
    CHECK(check(Tool::Python, "python3", "Python 3.9.18") == errors::kToolTooOld);
    CHECK(check(Tool::Python, "python3", "Python 3.10.0") == "ok");
    CHECK(check(Tool::Python, "python3", "Python 4.0.0") == errors::kToolTooNew);
    CHECK(check(Tool::Esptool, "esptool", "esptool.py v4.6.2") == errors::kToolTooOld);
    CHECK(check(Tool::Esptool, "esptool", "esptool v5.2.0") == "ok");
    CHECK(check(Tool::Esptool, "esptool", "esptool v6.0.0") == errors::kToolTooNew);
}

TEST_CASE("Unusable programs are skipped and reported")
{
    const b2op::test::TemporaryDirectory directory;
    const fs::path old = makeFakeProgram(directory.path() / "old", "python3", "Python 3.8.1");
    const fs::path crashing = makeFakeProgram(directory.path() / "crashing", "python3", "Python 3.12.0", 1);
    const fs::path silent = makeFakeProgram(directory.path() / "silent", "python3", "");
    const fs::path broken = b2op::test::programFile(directory.path() / "broken", "python3");
    REQUIRE(writeFile(broken, "\x7f"
                              "ELF nonsense"));
    fs::permissions(broken, fs::perms::owner_all);
    const std::initializer_list<fs::path> badPath = {broken.parent_path(), crashing.parent_path(), silent.parent_path(),
                                                     old.parent_path()};

    ToolLookup lookup = locate(Tool::Python, environmentWithPath(badPath));
    REQUIRE_FALSE(lookup.tool);
    REQUIRE(lookup.rejected.size() == 4);
    CHECK(lookup.rejected[0].program == broken);
    CHECK(lookup.rejected[0].reason.key == errors::kToolBroken);
    CHECK(lookup.rejected[1].reason.detail.find("exit code 1") != std::string::npos);
    CHECK(lookup.rejected[2].reason.key == errors::kToolBroken);
    CHECK(lookup.rejected[3].reason.key == errors::kToolTooOld);
    CHECK(lookup.rejected[3].reason.values == std::vector<std::pair<std::string, std::string>>{
                                                  {"tool", "python3"}, {"version", "3.8.1"}, {"needed", "3.10 – 3.x"}});

    const fs::path good = makeFakeProgram(directory.path() / "good", "python", "Python 3.13.0");
    lookup = locate(Tool::Python, environmentWithPath({old.parent_path(), good.parent_path()}));
    REQUIRE(lookup.tool);
    CHECK(lookup.tool->program == good);
    CHECK(lookup.rejected.size() == 1);
}

TEST_CASE("Search order: settings, bundled, PATH")
{
    const b2op::test::TemporaryDirectory directory;
    const fs::path inPath = makeFakeProgram(directory.path() / "path", "ty", "ty 1.3.0");
    const fs::path bundled = makeFakeProgram(directory.path() / "tools", "ty", "ty 1.2.0");
    const fs::path chosen = makeFakeProgram(directory.path() / "Saját", "my-ty", "ty 1.1.0");

    ToolLocator::Options options;
    options.searchWellKnown = false;
    options.environment = environmentWithPath({inPath.parent_path()});
    CHECK(ToolLocator(options).locate(Tool::Ty).tool.value().origin == ToolOrigin::Path);

    options.bundledTools = bundled.parent_path();
    ToolInfo found = ToolLocator(options).locate(Tool::Ty).tool.value();
    CHECK(found.program == bundled);
    CHECK(found.origin == ToolOrigin::Bundled);

    options.settings[Tool::Ty] = chosen;
    found = ToolLocator(options).locate(Tool::Ty).tool.value();
    CHECK(found.program == chosen);
    CHECK(found.origin == ToolOrigin::Settings);

    // A wrong setting is reported, not replaced by another program behind the user's back.
    options.settings[Tool::Ty] = directory.path() / "missing";
    const ToolLookup lookup = ToolLocator(options).locate(Tool::Ty);
    REQUIRE_FALSE(lookup.tool);
    CHECK(lookup.rejected.at(0).origin == ToolOrigin::Settings);
}

#ifdef _WIN32
TEST_CASE("The Microsoft Store's placeholder is not Python")
{
    const b2op::test::TemporaryDirectory directory;
    const fs::path aliases = directory.path() / "Microsoft" / "WindowsApps";
    makeFakeProgram(aliases, "python", "Python was not found; run without arguments to install", 9009);
    const Environment onlyAlias = environmentWithPath({aliases});
    ToolLookup lookup = locate(Tool::Python, onlyAlias);
    REQUIRE_FALSE(lookup.tool);
    CHECK(lookup.tool.error().key == errors::kToolNotFound);
    CHECK(lookup.rejected.at(0).reason.key == errors::kToolStorePlaceholder);

    // Python installed from the Store uses the same folder.
    makeFakeProgram(aliases, "python", "Python 3.12.1");
    CHECK(locate(Tool::Python, onlyAlias).tool.value().version == Version{3, 12, 1, {}});
}
#endif
