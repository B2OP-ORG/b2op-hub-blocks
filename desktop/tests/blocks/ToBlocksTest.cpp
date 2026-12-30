// Python → blocks. The golden files come from the web app (npm run export-desktop): Python, the
// workspace the web app's pythonToBlocks() makes of it, whether raw blocks remain, the Python
// of that workspace and whether it is the same program.

#include "BlocksTestSupport.h"
#include "blocks/Codegen.h"
#include "blocks/PythonToBlocks.h"
#include "ToBlocksCore.h"
#include "blocks/Serialize.h"
#include "python/Parser.h"

#include "base/Files.h"

#include <doctest/doctest.h>

#include <chrono>
#include <random>

using namespace b2op;
using namespace b2op::blocks;
using base::Json;

namespace
{

Json readGolden(const std::string& name)
{
    return base::readJsonFile(std::filesystem::path(B2OP_TEST_DATA) / "golden" / "codegen" / (name + ".json")).value();
}

CodegenContext contextOf(const Json& c)
{
    CodegenContext out;
    for (const Json& s : c.value("scenes", Json::array()))
    {
        SceneInfo scene{s.value("module", ""), {}};
        for (const Json& w : s.value("widgets", Json::array()))
            scene.widgets.push_back({w.value("name", ""), w.value("kind", "")});
        out.scenes.push_back(std::move(scene));
    }
    for (const Json& r : c.value("remotes", Json::array()))
        out.remotes.push_back({r.value("name", ""), r.value("id", 0), static_cast<RemoteType>(r.value("type", 0)), r.value("role", "")});
    if (c.contains("reserved"))
        out.reservedModules = c["reserved"].get<std::vector<std::string>>();
    return out;
}

/// Where two texts first differ.
std::string firstDifference(const std::string& expected, const std::string& actual)
{
    std::size_t i = 0;
    while (i < expected.size() && i < actual.size() && expected[i] == actual[i])
        ++i;
    const std::size_t from = i > 80 ? i - 80 : 0;
    return "at " + std::to_string(i) + ":\n  expected: …" + expected.substr(from, 200) + "\n  actual:   …" + actual.substr(from, 200);
}

void checkGolden(const std::string& file)
{
    const Json golden = readGolden(file);
    int cases = 0;
    std::vector<std::string> failures;
    for (const Json& c : golden["cases"])
    {
        ++cases;
        const std::string name = c.value("name", "");
        const CodegenContext context = contextOf(c);
        const std::string python = c["python"].get<std::string>();
        const PythonTranslation t = pythonToBlocks(python, context, test::library());
        const std::string workspace = t.workspace.dump(-1, ' ', false, Json::error_handler_t::replace);
        if (workspace != c["workspace"].get<std::string>())
        {
            failures.push_back(name + ": workspace " + firstDifference(c["workspace"].get<std::string>(), workspace));
            continue;
        }
        if (c.contains("hasRaw") && t.hasRaw != c["hasRaw"].get<bool>())
            failures.push_back(name + ": hasRaw");
        if (c.contains("regen"))
        {
            const TranslationCheck check = checkTranslation(python, context, test::library());
            if (check.regen != c["regen"].get<std::string>())
                failures.push_back(name + ": regen " + firstDifference(c["regen"].get<std::string>(), check.regen));
            else if (check.roundTripOk != c["roundTripOk"].get<bool>())
                failures.push_back(name + ": roundTripOk should be " + (c["roundTripOk"].get<bool>() ? "true" : "false"));
        }
    }
    std::string report;
    for (std::size_t i = 0; i < failures.size() && i < 15; ++i)
        report += failures[i] + "\n";
    INFO(failures.size(), " of ", cases, " cases differ:\n", report);
    CHECK(cases > 0);
    CHECK(failures.empty());
}

} // namespace

TEST_CASE("Python → blocks equals the web app's: generated programs and examples")
{
    checkGolden("toBlocks");
}

TEST_CASE("Python → blocks equals the web app's: the sources of its tests")
{
    checkGolden("toBlocksTests");
}

TEST_CASE("templates and a translation take moments")
{
    const auto start = std::chrono::steady_clock::now();
    CodegenContext context;
    context.scenes.push_back({"timing", {{"label0", "label"}, {"button0", "button"}}});
    const auto templates = buildTemplates(test::library(), context);
    const double build = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    const Json golden = readGolden("toBlocks");
    std::string longest;
    for (const Json& c : golden["cases"])
        if (c["python"].get<std::string>().size() > longest.size())
            longest = c["python"].get<std::string>();
    const auto t0 = std::chrono::steady_clock::now();
    const TranslationCheck check = checkTranslation(longest, context, test::library());
    const double translate = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    MESSAGE(templates->templates.size(), " templates in ", build, " ms; ", longest.size(), " bytes of Python checked in ", translate, " ms");
    CHECK(!check.regen.empty());
}
