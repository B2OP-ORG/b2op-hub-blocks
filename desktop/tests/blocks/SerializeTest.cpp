// Loading and saving Blockly's JSON. The samples come from the web app's Blockly (npm run
// export-desktop): "input" is what was loaded there, "saved" what Blockly saved afterwards.

#include "BlocksTestSupport.h"
#include "Behaviours.h"
#include "blocks/AutoShadow.h"
#include "blocks/JsValue.h"
#include "blocks/Serialize.h"

#include "base/Files.h"

#include <doctest/doctest.h>

#include <cmath>
#include <map>
#include <set>

using namespace b2op;
using namespace b2op::blocks;
using base::Json;

namespace
{

/// Where two JSON values first differ, for a readable failure.
std::string firstDifference(const Json& a, const Json& b, const std::string& path = "")
{
    if (a.type() != b.type() && !(a.is_number() && b.is_number()))
        return path + ": " + a.dump() + " vs " + b.dump();
    if (a.is_object())
    {
        std::vector<std::string> ka, kb;
        for (const auto& [k, v] : a.items())
            ka.push_back(k);
        for (const auto& [k, v] : b.items())
            kb.push_back(k);
        if (ka != kb)
        {
            std::string sa, sb;
            for (auto& k : ka)
                sa += k + ",";
            for (auto& k : kb)
                sb += k + ",";
            return path + ": keys " + sa + " vs " + sb;
        }
        for (const auto& [k, v] : a.items())
            if (auto d = firstDifference(v, b[k], path + "/" + k); !d.empty())
                return d;
        return {};
    }
    if (a.is_array())
    {
        if (a.size() != b.size())
            return path + ": " + std::to_string(a.size()) + " items vs " + std::to_string(b.size());
        for (std::size_t i = 0; i < a.size(); ++i)
            if (auto d = firstDifference(a[i], b[i], path + "/" + std::to_string(i)); !d.empty())
                return d;
        return {};
    }
    if (a.is_number())
        return a.get<double>() == b.get<double>() ? std::string() : path + ": " + a.dump() + " vs " + b.dump();
    return a == b ? std::string() : path + ": " + a.dump() + " vs " + b.dump();
}

/// Ids that are not in `known` (made up while loading) become "new1", "new2", … in order:
/// block and variable ids, and parameter ids (argId), also where they name fields.
void renumberNewIds(Json& value, const std::set<std::string>& known, std::map<std::string, std::string>& names)
{
    if (value.is_object())
    {
        Json renamed = Json::object();
        for (auto& [key, member] : value.items())
        {
            if ((key == "id" || key == "argId") && member.is_string() && !known.contains(member.get<std::string>()))
            {
                auto [it, added] = names.try_emplace(member.get<std::string>(), "new" + std::to_string(names.size() + 1));
                renamed[key] = it->second;
                continue;
            }
            renumberNewIds(member, known, names);
            const auto it = names.find(key);
            renamed[it != names.end() ? it->second : key] = member;
        }
        value = renamed;
    }
    else if (value.is_array())
        for (Json& item : value)
            renumberNewIds(item, known, names);
}

void collectIds(const Json& value, std::set<std::string>& ids)
{
    if (value.is_object())
        for (const auto& [key, member] : value.items())
        {
            if ((key == "id" || key == "argId") && member.is_string())
                ids.insert(member.get<std::string>());
            collectIds(member, ids);
        }
    else if (value.is_array())
        for (const Json& item : value)
            collectIds(item, ids);
}

Json roundTrip(const Json& input, const std::string& language = "en")
{
    Workspace workspace(test::library(language));
    loadWorkspace(workspace, input);
    return saveWorkspace(workspace);
}

} // namespace

TEST_CASE("serialize: the web app's samples load and save as in Blockly")
{
    for (const std::string name : {"toolbox", "allTypes", "mutations", "program", "comments"})
    {
        CAPTURE(name);
        const Json sample = test::readSample(name);
        Workspace workspace(test::library());
        const LoadReport report = loadWorkspace(workspace, sample["input"]);
        CHECK(report.unknownTypes.empty());
        for (const auto& p : report.problems)
            MESSAGE(p);
        // Variables made while loading got random ids, there and here.
        Json saved = saveWorkspace(workspace);
        Json expected = sample["saved"];
        std::set<std::string> known;
        collectIds(sample["input"], known);
        for (Json* state : {&saved, &expected})
        {
            std::map<std::string, std::string> names;
            renumberNewIds(*state, known, names);
        }
        const std::string difference = firstDifference(saved, expected);
        CHECK_MESSAGE(difference.empty(), difference);
        // Byte for byte, as JSON.stringify writes it.
        CHECK(saved.dump() == expected.dump());
    }
}

TEST_CASE("serialize: saving again changes nothing")
{
    // Loading Blockly's output may still change it as Blockly would: an empty procedure name
    // becomes "unnamed", and the next time calls with an empty name follow. Then nothing changes.
    for (const std::string name : {"toolbox", "allTypes", "mutations", "program", "comments"})
    {
        CAPTURE(name);
        const Json once = roundTrip(roundTrip(test::readSample(name)["saved"]));
        const Json again = roundTrip(once);
        CHECK_MESSAGE(again.dump() == once.dump(), firstDifference(again, once));
        // In Hungarian, Blockly saves fields in the order of the Hungarian text; the content
        // is the same.
        const Json hu = roundTrip(once, "hu");
        CHECK(nlohmann::json::parse(hu.dump()) == nlohmann::json::parse(once.dump()));
    }
}

TEST_CASE("serialize: older workspaces are migrated as by the web app")
{
    const Json sample = test::readSample("legacy");
    const Json migrated = migrateWorkspaceState(sample["input"], [](const std::string&) { return std::string(); });
    CHECK(firstDifference(migrated, sample["migrated"]).empty());
    // The colour shadow and the strip the migration adds have no ids: Blockly gave them random ones.
    Json saved = roundTrip(migrated);
    Json expected = sample["saved"];
    std::set<std::string> known;
    collectIds(migrated, known);
    for (Json* state : {&saved, &expected})
    {
        std::map<std::string, std::string> names;
        renumberNewIds(*state, known, names);
    }
    const std::string difference = firstDifference(saved, expected);
    CHECK_MESSAGE(difference.empty(), difference);
}

TEST_CASE("serialize: unknown types and members are kept")
{
    const Json input = Json::parse(R"({
      "blocks": {"languageVersion": 0, "blocks": [
        {"type": "when_program_starts", "id": "a", "x": 5, "y": 6, "future": {"x": 1},
         "inputs": {"DO": {"block": {"type": "from_the_future", "id": "u", "fields": {"Q": 1},
                                     "inputs": {"X": {"block": {"type": "hub_quit", "id": "q"}}},
                                     "next": {"block": {"type": "hub_wait", "id": "w"}}}},
                    "NOT_THERE": {"block": {"type": "hub_quit", "id": "n"}}}},
        {"type": "math_arithmetic", "id": "m", "x": 0, "y": 0, "fields": {"OP": "ADD", "GONE": 3}},
        {"type": "unknown_value", "id": "v", "x": 1, "y": 2, "extraState": {"k": 1}}
      ]},
      "plugin": {"keep": true}
    })");
    Workspace workspace(test::library());
    const LoadReport report = loadWorkspace(workspace, input);
    CHECK(report.unknownTypes == std::vector<std::string>{"from_the_future", "unknown_value"});
    REQUIRE(workspace.blockById("u"));
    CHECK(workspace.blockById("u")->isPlaceholder());
    // The block after the placeholder is a normal block again.
    REQUIRE(workspace.blockById("w"));
    CHECK(workspace.blockById("w")->parent() == workspace.blockById("u"));
    const Json saved = saveWorkspace(workspace);
    const Json& top = saved["blocks"]["blocks"][0];
    CHECK(top["future"] == input["blocks"]["blocks"][0]["future"]);
    CHECK(top["inputs"]["DO"]["block"]["inputs"] == input["blocks"]["blocks"][0]["inputs"]["DO"]["block"]["inputs"]);
    CHECK(top["inputs"]["DO"]["block"]["next"]["block"]["type"] == "hub_wait");
    CHECK(top["inputs"]["NOT_THERE"] == input["blocks"]["blocks"][0]["inputs"]["NOT_THERE"]);
    CHECK(saved["blocks"]["blocks"][1]["fields"]["GONE"] == 3);
    CHECK(saved["blocks"]["blocks"][2] == input["blocks"]["blocks"][2]);
    CHECK(saved["plugin"] == input["plugin"]);
}

TEST_CASE("serialize: blocks that don't fit stay with their parent")
{
    // A boolean block in a number input, and a value block as a statement.
    const Json input = Json::parse(R"({"blocks": {"languageVersion": 0, "blocks": [
        {"type": "hub_wait", "id": "w", "x": 0, "y": 0,
         "inputs": {"SECONDS": {"shadow": {"type": "math_number", "id": "s", "fields": {"NUM": 1}},
                                "block": {"type": "logic_boolean", "id": "b", "fields": {"BOOL": "TRUE"}}}},
         "next": {"block": {"type": "math_number", "id": "n", "fields": {"NUM": 2}}}}]}})");
    Workspace workspace(test::library());
    const LoadReport report = loadWorkspace(workspace, input);
    CHECK(report.problems.size() == 2);
    CHECK(workspace.blockCount() == 2); // hub_wait and its shadow
    CHECK(saveWorkspace(workspace) == input);
}

TEST_CASE("serialize: numbers as JavaScript writes them")
{
    CHECK(jsNumberToString(5) == "5");
    CHECK(jsNumberToString(0.1) == "0.1");
    CHECK(jsNumberToString(-2.5) == "-2.5");
    CHECK(jsNumberToString(1e21) == "1e+21");
    CHECK(jsNumberToString(1e20) == "100000000000000000000");
    CHECK(jsNumberToString(1.5e-7) == "1.5e-7");
    CHECK(jsNumberToString(0.000001) == "0.000001");
    CHECK(jsNumberToString(0.1 + 0.2) == "0.30000000000000004");
    CHECK(jsStringToNumber(" 12 ") == 12.0);
    CHECK(jsStringToNumber("") == 0.0);
    CHECK_FALSE(jsStringToNumber("abc"));
    CHECK(jsonNumber(3.0).is_number_integer());
    CHECK(jsonNumber(3.5).is_number_float());
}

TEST_CASE("serialize: number fields round and limit as Blockly")
{
    Workspace workspace(test::library());
    Block& block = workspace.newBlock("math_number");
    CHECK(block.setFieldValue("NUM", "1,000"));
    CHECK(block.fieldValue("NUM") == "1000");
    CHECK(block.setFieldValue("NUM", "O.5"));
    CHECK(block.fieldValue("NUM") == "0.5");
    CHECK_FALSE(block.setFieldValue("NUM", "x"));
    CHECK(block.fieldValue("NUM") == "0.5");
}

TEST_CASE("serialize: empty inputs get the web app's default shadows")
{
    const Json sample = test::readSample("filled");
    Workspace workspace(test::library());
    loadWorkspace(workspace, sample["input"]);
    fillAllShadows(workspace);
    Json saved = saveWorkspace(workspace);
    Json expected = sample["saved"];
    std::set<std::string> known;
    collectIds(sample["input"], known);
    for (Json* state : {&saved, &expected})
    {
        std::map<std::string, std::string> names;
        renumberNewIds(*state, known, names);
    }
    const std::string difference = firstDifference(saved, expected);
    CHECK_MESSAGE(difference.empty(), difference);
}
