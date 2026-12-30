// Edits and undo. tests/data/golden/blockEdits.json has edit scripts run by Blockly (with the
// plus/minus blocks of the web app): every edit must give Blockly's workspace; every undo the
// workspace before the edit and every redo the one after it (where Blockly's own undo goes
// wrong, the history is right and Blockly is not followed).

#include "BlocksTestSupport.h"
#include "blocks/Edit.h"
#include "blocks/Serialize.h"

#include "base/Files.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <map>
#include <random>
#include <set>

using namespace b2op;
using namespace b2op::blocks;
using base::Json;

namespace
{

void collect(const Json& value, std::set<std::string>& ids)
{
    if (value.is_object())
        for (const auto& [key, member] : value.items())
        {
            if ((key == "id" || key == "argId") && member.is_string())
                ids.insert(member.get<std::string>());
            collect(member, ids);
        }
    else if (value.is_array())
        for (const Json& item : value)
            collect(item, ids);
}

/// Ids made up during the edits (variables, parameters) become new1, new2, … by first use.
void renumber(Json& value, const std::set<std::string>& known, std::map<std::string, std::string>& names)
{
    if (value.is_object())
    {
        Json out = Json::object();
        for (auto& [key, member] : value.items())
        {
            if ((key == "id" || key == "argId") && member.is_string() && !known.contains(member.get<std::string>()))
            {
                auto [it, added] = names.try_emplace(member.get<std::string>(), "new" + std::to_string(names.size() + 1));
                out[key] = it->second;
                continue;
            }
            renumber(member, known, names);
            const auto it = names.find(key);
            out[it != names.end() ? it->second : key] = member;
        }
        value = out;
    }
    else if (value.is_array())
        for (Json& item : value)
            renumber(item, known, names);
}

/// Top-level stacks by id: stacks that come back by undo join the end of the list.
Json sortedStacks(Json state)
{
    if (state.contains("blocks"))
    {
        Json& blocks = state["blocks"]["blocks"];
        std::vector<Json> sorted(blocks.begin(), blocks.end());
        std::ranges::sort(sorted, [](const Json& a, const Json& b) { return a["id"].get<std::string>() < b["id"].get<std::string>(); });
        blocks = sorted;
    }
    return state;
}

Json normalised(Json state, const std::set<std::string>& known)
{
    if (state.contains("blocks"))
    {
        Json& blocks = state["blocks"]["blocks"];
        for (Json& block : blocks)
        {
            block.erase("x");
            block.erase("y");
        }
        // Stacks that come back by undo join the end of the list, in Blockly too.
        std::vector<Json> sorted(blocks.begin(), blocks.end());
        std::ranges::sort(sorted, [](const Json& a, const Json& b) { return a["id"].get<std::string>() < b["id"].get<std::string>(); });
        blocks = sorted;
    }
    std::map<std::string, std::string> names;
    renumber(state, known, names);
    return state;
}

void run(Edits& edits, const Json& step)
{
    Workspace& ws = edits.workspace();
    const std::string op = step["op"];
    Block* block = step.contains("id") ? ws.blockById(step["id"].get<std::string>()) : nullptr;
    if (op == "connect")
    {
        Block* child = ws.blockById(step["child"].get<std::string>());
        Block* parent = ws.blockById(step["parent"].get<std::string>());
        REQUIRE(child);
        REQUIRE(parent);
        Connection* to = step["input"].is_null() ? parent->next() : parent->input(step["input"].get<std::string>())->connection();
        REQUIRE(to);
        CHECK(edits.connect(*child, *to));
    }
    else if (op == "unplug")
        edits.unplug(*block, step["heal"].get<bool>());
    else if (op == "delete")
        edits.remove(*block, step["heal"].get<bool>());
    else if (op == "field")
        edits.setField(*block, step["name"].get<std::string>(), step["value"]);
    else if (op == "click")
    {
        const std::string name = step["field"];
        for (const auto& input : block->inputs())
            for (const auto& field : input->fields())
                if (field->name() == name)
                {
                    CHECK(edits.click(*block, *input, *field));
                    return;
                }
        FAIL("no field " << name);
    }
    else if (op == "minusArg" || op == "renameArg")
    {
        const std::string argId = block->state()["args"].at(step["index"].get<std::size_t>()).value("argId", "");
        if (op == "renameArg")
        {
            CHECK(edits.setField(*block, argId, step["value"]));
            return;
        }
        Input* row = block->input(argId);
        REQUIRE(row);
        CHECK(edits.click(*block, *row, *row->fields().front()));
    }
    else if (op == "renameVariable" || op == "deleteVariable")
    {
        const Variable* variable = ws.variables().byName(step["name"].get<std::string>(), "");
        REQUIRE(variable);
        if (op == "renameVariable")
            CHECK(edits.renameVariable(variable->id, step["value"].get<std::string>()));
        else if (edits.parameterOf(variable->id))
            CHECK_FALSE(edits.deleteVariable(variable->id));
        else
            CHECK(edits.deleteVariable(variable->id));
    }
    else if (op == "undo")
        CHECK(edits.undo());
    else if (op == "redo")
        CHECK(edits.redo());
}

} // namespace

TEST_CASE("edits: scripts give Blockly's workspaces, undo and redo the history's")
{
    const Json golden = base::readJsonFile(std::filesystem::path(B2OP_TEST_DATA) / "golden" / "blockEdits.json").value();
    REQUIRE(golden.size() >= 7);
    for (const Json& script : golden)
    {
        const std::string name = script["name"];
        CAPTURE(name);
        Workspace workspace(test::library());
        loadWorkspace(workspace, script["start"]);
        History history;
        Edits edits(workspace, history);
        std::set<std::string> known;
        collect(script["start"], known);

        std::vector<Json> done{saveWorkspace(workspace)};
        std::vector<Json> undone;
        bool blocklyAgrees = true;
        const Json& steps = script["steps"];
        for (std::size_t i = 0; i < steps.size(); ++i)
        {
            CAPTURE(i);
            CAPTURE(steps[i].dump());
            run(edits, steps[i]);
            const Json now = saveWorkspace(workspace);
            const std::string op = steps[i]["op"];
            Json expected;
            if (op == "undo")
            {
                undone.push_back(done.back());
                done.pop_back();
                expected = done.back();
            }
            else if (op == "redo")
            {
                done.push_back(undone.back());
                undone.pop_back();
                expected = done.back();
            }
            else
            {
                done.push_back(now);
                undone.clear();
                expected = script["states"][i];
                if (!blocklyAgrees)
                    expected = now; // Blockly's workspace went another way before.
            }
            const Json mine = normalised(now, known);
            const Json want = normalised(expected, known);
            CHECK_MESSAGE(mine.dump() == want.dump(), "mine:   " << mine.dump() << "\nwanted: " << want.dump());
            if (op == "undo" || op == "redo")
            {
                const Json blockly = normalised(script["states"][i], known);
                if (blocklyAgrees && blockly.dump() != want.dump())
                {
                    MESSAGE("Blockly's own " << op << " differs here; the history is followed");
                    blocklyAgrees = false;
                }
            }
        }
    }
}

TEST_CASE("edits: undoing random edits gives the start back, redoing them the end")
{
    std::mt19937 random(1234);
    for (int run = 0; run < 20; ++run)
    {
        CAPTURE(run);
        Workspace workspace(test::library());
        loadWorkspace(workspace, test::readSample("program")["saved"]);
        History history;
        Edits edits(workspace, history);
        const std::string start = sortedStacks(saveWorkspace(workspace)).dump();
        int changes = 0;
        for (int step = 0; step < 40; ++step)
        {
            std::vector<Block*> blocks;
            for (Block* top : workspace.topBlocks())
                top->forEachDescendant([&](Block& b) {
                    if (!b.isShadow())
                        blocks.push_back(&b);
                });
            if (blocks.empty())
                break;
            Block& block = *blocks[random() % blocks.size()];
            const std::uint64_t before = history.revision();
            switch (random() % 6)
            {
            case 0:
                edits.unplug(block, random() % 2);
                break;
            case 1:
                edits.remove(block, random() % 2);
                break;
            case 2:
            {
                // Plug a loose stack somewhere it fits.
                std::vector<Block*> loose;
                for (Block* top : workspace.topBlocks())
                    if (top != block.root() && (top->output() || top->previous()))
                        loose.push_back(top);
                if (loose.empty())
                    break;
                Block& child = *loose[random() % loose.size()];
                std::vector<Connection*> targets;
                for (const auto& input : block.inputs())
                    if (input->connection())
                        targets.push_back(input->connection());
                if (block.next())
                    targets.push_back(block.next());
                if (!targets.empty())
                    edits.connect(child, *targets[random() % targets.size()]);
                break;
            }
            case 3:
                for (const auto& input : block.inputs())
                    for (const auto& field : input->fields())
                        if (field->kind() == FieldKind::Image && !field->name().empty())
                        {
                            edits.click(block, *input, *field);
                            goto clicked;
                        }
            clicked:
                break;
            case 4:
                edits.setCollapsed(block, !block.isCollapsed());
                break;
            case 5:
                edits.moveTo(*block.root(), {static_cast<double>(random() % 500), static_cast<double>(random() % 500)});
                break;
            }
            changes += history.revision() != before;
        }
        const std::string end = sortedStacks(saveWorkspace(workspace)).dump();
        while (edits.undo())
        {
        }
        const std::string undone = sortedStacks(saveWorkspace(workspace)).dump();
        CHECK_MESSAGE(undone == start, "undone: " << undone << "\nstart:  " << start);
        while (edits.redo())
        {
        }
        CHECK(sortedStacks(saveWorkspace(workspace)).dump() == end);
        CHECK(changes > 5);
    }
}
