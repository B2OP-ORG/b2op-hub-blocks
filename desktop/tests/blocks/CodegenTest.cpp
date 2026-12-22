// Python from blocks. The golden files come from the web app (npm run export-desktop): each case
// is a workspace and the Python the web app's workspaceToPython() wrote for it. The C++
// generator must write the same bytes.

#include "BlocksTestSupport.h"
#include "blocks/Codegen.h"
#include "blocks/PyText.h"
#include "blocks/Serialize.h"

#include "base/Files.h"
#include "base/Process.h"

#include "base/Strings.h"

#include <doctest/doctest.h>

#include <chrono>
#include <map>
#include <set>

using namespace b2op;
using namespace b2op::blocks;
using base::Json;

namespace
{

Json readGolden(const std::string& name)
{
    return base::readJsonFile(std::filesystem::path(B2OP_TEST_DATA) / "golden" / "codegen" / (name + ".json")).value();
}

/// Scenes, remote names and reserved modules of a golden file's "context" or of a case.
CodegenContext contextOf(const Json& c)
{
    CodegenContext out;
    for (const Json& s : c.value("scenes", Json::array()))
    {
        SceneInfo scene{s.value("module", "")};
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

/// "line N: expected … got …" for the first line that differs.
std::string firstDifference(const std::string& expected, const std::string& actual)
{
    std::size_t line = 1;
    std::size_t i = 0;
    while (i < expected.size() && i < actual.size() && expected[i] == actual[i])
    {
        if (expected[i] == '\n')
            ++line;
        ++i;
    }
    const auto lineAt = [](const std::string& text, std::size_t at) {
        const std::size_t start = text.rfind('\n', at == 0 ? 0 : at - 1);
        const std::size_t from = start == std::string::npos || at == 0 ? 0 : start + 1;
        return text.substr(from, text.find('\n', from) - from);
    };
    return "line " + std::to_string(line) + ":\n  expected: " + lineAt(expected, i) + "\n  actual:   " + lineAt(actual, i);
}

struct Outcome
{
    int cases = 0;
    std::vector<std::string> failures;
};

Outcome runGolden(const std::string& file)
{
    const Json golden = readGolden(file);
    const bool shared = golden.contains("context");
    const CodegenContext sharedContext = shared ? contextOf(golden["context"]) : CodegenContext{};
    Outcome out;
    for (const Json& c : golden["cases"])
    {
        ++out.cases;
        const std::string name = c.value("name", "");
        Workspace ws(test::library());
        const LoadReport report = loadWorkspace(ws, base::parseJson(c["workspace"].get<std::string>()).value());
        const CodegenContext context = shared ? sharedContext : contextOf(c);
        const auto python = workspaceToPython(ws, context);
        const std::string expected = c["python"].get<std::string>();
        if (!python)
            out.failures.push_back(name + ": " + python.error().detail);
        else if (python->code != expected)
            out.failures.push_back(name + ": " + firstDifference(expected, python->code));
        else if (!report.unknownTypes.empty())
            out.failures.push_back(name + ": unknown types");
    }
    return out;
}

void checkGolden(const std::string& file)
{
    const Outcome outcome = runGolden(file);
    std::string report;
    for (std::size_t i = 0; i < outcome.failures.size() && i < 20; ++i)
        report += outcome.failures[i] + "\n";
    INFO(outcome.failures.size(), " of ", outcome.cases, " cases differ:\n", report);
    CHECK(outcome.cases > 0);
    CHECK(outcome.failures.empty());
}

} // namespace

TEST_CASE("generated Python equals the web app's: every block type, input and precedence pair")
{
    checkGolden("blocks");
}

TEST_CASE("generated Python equals the web app's: random programs")
{
    checkGolden("random");
}

TEST_CASE("generated Python equals the web app's: the workspaces of its tests")
{
    checkGolden("tests");
}

TEST_CASE("the golden workspaces have every block type")
{
    std::set<std::string> seen;
    for (const char* file : {"blocks", "random", "tests"})
        for (const Json& c : readGolden(file)["cases"])
        {
            Workspace ws(test::library());
            loadWorkspace(ws, base::parseJson(c["workspace"].get<std::string>()).value());
            for (Block* top : ws.topBlocks())
                top->forEachDescendant([&](Block& b) { seen.insert(b.type()); });
        }
    std::vector<std::string> missing;
    for (const auto& [name, type] : test::library()->types())
        if (!seen.contains(name) && !name.ends_with("_container") && !name.ends_with("_item") && !name.starts_with("controls_if_") && name != "procedures_mutatorarg")
            missing.push_back(name);
    INFO("not in any golden case: ", missing.size());
    for (const std::string& m : missing)
        INFO(m);
    CHECK(missing.empty());
}

TEST_CASE("generated programs compile with CPython")
{
    const auto pythons = base::findPrograms("python3", base::Environment::forExternalPrograms());
    if (pythons.empty())
    {
        MESSAGE("python3 not found: skipped");
        return;
    }
    // Every golden program as the C++ generator writes it. Blocks put where Python doesn't
    // allow them (a "break" outside a loop: the block editor marks those) are the only errors.
    // Known in the web app as well: a "don't update screen" block outside a loop stays in
    // functions as a comment, and alone in a branch it leaves the branch empty; such programs
    // are left out until the web app changes.
    Json programs = Json::array();
    for (const char* file : {"blocks", "random", "tests"})
    {
        const Json golden = readGolden(file);
        const CodegenContext shared = golden.contains("context") ? contextOf(golden["context"]) : CodegenContext{};
        for (const Json& c : golden["cases"])
        {
            Workspace ws(test::library());
            loadWorkspace(ws, base::parseJson(c["workspace"].get<std::string>()).value());
            const auto python = workspaceToPython(ws, golden.contains("context") ? shared : contextOf(c));
            REQUIRE(python.has_value());
            if (python->code.find("#@b2op:no-screen-update") == std::string::npos && c["python"].get<std::string>().find("#@b2op:no-screen-update") == std::string::npos)
                programs.push_back({c.value("name", ""), python->code});
        }
    }
    const char* script = R"(
import json, sys
bad = []
for name, code in json.load(sys.stdin):
    try:
        compile(code, name, "exec")
    except SyntaxError as e:
        if not any(s in str(e) for s in ("outside loop", "not properly in loop", "outside function")):
            bad.append(name + ": " + str(e))
print("\n".join(bad))
)";
    auto out = base::runProcess({pythons.front(), {"-I", "-c", script}}, std::chrono::seconds(60), programs.dump());
    REQUIRE(out.has_value());
    INFO(out->error, out->output);
    CHECK(out->exitCode == 0);
    CHECK(base::trim(out->output).empty());
}

TEST_CASE("every block type has a generator")
{
    // Python from a workspace with one block of each type: only unknown types fail.
    for (const auto& [name, type] : test::library()->types())
    {
        if (name.ends_with("_container") || name.ends_with("_item") || name == "controls_if_if" || name == "controls_if_elseif" || name == "controls_if_else" ||
            name == "procedures_mutatorarg")
            continue;
        Workspace ws(test::library());
        Block& hat = ws.newBlock("when_program_starts");
        Block& block = ws.newBlock(name);
        if (block.previous())
            ws.connect(*hat.input("DO")->connection(), block);
        INFO(name);
        CHECK(workspaceToPython(ws, {}).has_value());
    }
}

TEST_CASE("an empty workspace gives no Python")
{
    Workspace ws(test::library());
    CHECK(workspaceToPython(ws, {}).value().code.empty());
}

TEST_CASE("unknown block types fail instead of writing wrong Python")
{
    Workspace ws(test::library());
    const Json state = {{"blocks", {{"languageVersion", 0}, {"blocks", Json::array({{{"type", "when_program_starts"}, {"inputs", {{"DO", {{"block", {{"type", "from_the_future"}}}}}}}}})}}}};
    loadWorkspace(ws, state);
    const auto python = workspaceToPython(ws, {});
    REQUIRE_FALSE(python.has_value());
    CHECK(python.error().key == "desktop.errors.codegenFailed");
    CHECK(python.error().detail.find("from_the_future") != std::string::npos);
}

TEST_CASE("lines of each statement block")
{
    const Json golden = readGolden("random");
    const CodegenContext context = contextOf(golden["context"]);
    int withLines = 0;
    for (const Json& c : golden["cases"])
    {
        Workspace ws(test::library());
        loadWorkspace(ws, base::parseJson(c["workspace"].get<std::string>()).value());
        const auto plain = workspaceToPython(ws, context).value();
        const auto marked = workspaceToPython(ws, context, true).value();
        INFO(c.value("name", ""));
        // Marking never changes the code.
        CHECK(marked.code == plain.code);
        if (!marked.lines.empty())
            ++withLines;
        const int lineCount = static_cast<int>(std::ranges::count(plain.code, '\n'));
        for (const BlockLines& l : marked.lines)
        {
            CHECK(ws.blockById(l.blockId) != nullptr);
            CHECK(l.first <= l.last);
            CHECK(l.last < lineCount);
        }
    }
    CHECK(withLines > 30);
}

TEST_CASE("lines of a block in a simple program")
{
    Workspace ws(test::library());
    const Json state = base::parseJson(R"({"blocks":{"languageVersion":0,"blocks":[{"type":"when_program_starts","id":"hat","x":0,"y":0,"inputs":{"DO":{"block":{"type":"controls_repeat_ext","id":"loop","inputs":{"TIMES":{"shadow":{"type":"math_number","id":"n","fields":{"NUM":3}}},"DO":{"block":{"type":"hub_wait","id":"wait","inputs":{"SECONDS":{"shadow":{"type":"math_number","id":"s","fields":{"NUM":1}}}},"next":{"block":{"type":"hub_quit","id":"quit"}}}}},"next":{"block":{"type":"hub_poweroff","id":"off"}}}}}}]}})").value();
    loadWorkspace(ws, state);
    const auto python = workspaceToPython(ws, {}, true).value();
    CHECK(python.code == "import time\nimport hub, lpf2\n\nfor count in range(3):\n    time.sleep(1)\n    hub.exit()\nhub.powerOff()\n");
    std::map<std::string, std::pair<int, int>> lines;
    for (const BlockLines& l : python.lines)
        lines[l.blockId] = {l.first, l.last};
    CHECK(lines["loop"] == std::pair{3, 5});
    CHECK(lines["wait"] == std::pair{4, 4});
    CHECK(lines["quit"] == std::pair{5, 5});
    CHECK(lines["off"] == std::pair{6, 6});
}

TEST_CASE("Python text helpers like Blockly's")
{
    CHECK(py::quote("it's") == "\"it's\"");
    CHECK(py::quote("say \"x\" it's") == "'say \"x\" it\\'s'");
    CHECK(py::quote("a\\b") == "'a\\\\b'");
    CHECK(py::quote("a\nb") == "'a\\\nb'");
    CHECK(py::safeName("") == "unnamed");
    CHECK(py::safeName("a b") == "a_b");
    CHECK(py::safeName("1st") == "my_1st");
    CHECK(py::safeName("héllo") == "h_C3_A9llo");
    CHECK(py::safeName("a%b") == "a_25b");
    CHECK(py::isNumber(" -1.5 "));
    CHECK_FALSE(py::isNumber("1."));
    CHECK_FALSE(py::isNumber("1e5"));
    CHECK(py::parseInt("2.9").value() == 2);
    CHECK(py::parseInt(" -7x").value() == -7);
    CHECK_FALSE(py::parseInt("x").has_value());
    CHECK(py::prefixLines("a\nb\n", "# ") == "# a\n# b\n");
    CHECK(py::prefixLines("a\n\nb", "  ") == "  a\n  \n  b");
    CHECK(py::wrap("short", 10) == "short");
    CHECK(py::wrap("aaa bbb ccc ddd eee fff", 8).find('\n') != std::string::npos);
}

TEST_CASE("generating a large program is fast enough")
{
    // The largest random program, many times over: 500 blocks should take under 20 ms.
    const Json golden = readGolden("random");
    const CodegenContext context = contextOf(golden["context"]);
    std::size_t biggest = 0;
    for (std::size_t i = 0; i < golden["cases"].size(); ++i)
        if (golden["cases"][i]["workspace"].get<std::string>().size() > golden["cases"][biggest]["workspace"].get<std::string>().size())
            biggest = i;
    Workspace ws(test::library());
    loadWorkspace(ws, base::parseJson(golden["cases"][biggest]["workspace"].get<std::string>()).value());
    const std::size_t blocks = ws.blockCount();
    const auto start = std::chrono::steady_clock::now();
    int runs = 0;
    for (std::size_t n = 0; n < 500; n += blocks, ++runs)
        REQUIRE(workspaceToPython(ws, context, true).has_value());
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    MESSAGE(runs, " runs of ", blocks, " blocks (with lines): ", ms, " ms");
#if defined(NDEBUG) && !defined(__SANITIZE_ADDRESS__)
    CHECK(ms < 20);
#endif
}
