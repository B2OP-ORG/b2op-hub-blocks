// What the block editor's menus and clipboard do (contextmenu_items.ts, the blocks'
// customContextMenu(), Blockly's toCopyData() and cleanUp()), against Blockly where it can say:
// blockLayouts.json holds the copies of the program sample's blocks and where "Clean up" puts
// its stacks, from Blockly's zelos renderer in jsdom with text 8 units per character.

#include "BlocksTestSupport.h"
#include "blocks/Actions.h"
#include "blocks/Serialize.h"

#include "base/Files.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>

using namespace b2op;
using namespace b2op::blocks;
using base::Json;

namespace
{

Json layoutsGolden()
{
    return base::readJsonFile(std::filesystem::path(B2OP_TEST_DATA) / "golden" / "blockLayouts.json").value();
}

std::shared_ptr<test::FakeText> fakeText(const Json& golden)
{
    return std::make_shared<test::FakeText>(golden["charWidth"].get<double>(), golden["textHeight"].get<double>(), golden["textBaseline"].get<double>());
}

std::vector<std::string> texts(const std::vector<CustomItem>& items)
{
    std::vector<std::string> out;
    for (const CustomItem& item : items)
        out.push_back(item.text);
    return out;
}

} // namespace

TEST_CASE("actions: a copy is Blockly's toCopyData()")
{
    const Json golden = layoutsGolden();
    auto text = fakeText(golden);
    Workspace workspace(test::library());
    loadWorkspace(workspace, test::readSample("program")["input"]);
    LayoutCache layouts(Constants::make(test::library()->theme(), *text), text);
    std::unordered_map<const Block*, Point> positions;
    for (Block* top : workspace.topBlocks())
        layouts.positions(*top, positions);
    REQUIRE(golden["copies"].size() > 10);
    for (const auto& [id, expected] : golden["copies"].items())
    {
        CAPTURE(id);
        const Block* block = workspace.blockById(id);
        REQUIRE(block);
        const Json copy = copyState(*block, positions.at(block));
        CHECK_MESSAGE(copy == expected, "mine:    " << copy.dump() << "\nBlockly: " << expected.dump());
        // Through the clipboard and back.
        CHECK(parseClipboard(clipboardText(copy)) == copy);
    }
}

TEST_CASE("actions: clipboard text that is no block is refused")
{
    CHECK_FALSE(parseClipboard(""));
    CHECK_FALSE(parseClipboard("hello"));
    CHECK_FALSE(parseClipboard("[1,2]"));
    CHECK_FALSE(parseClipboard(R"({"x":1})"));
    CHECK_FALSE(parseClipboard(R"({"type":""})"));
    CHECK(parseClipboard(R"({"type":"hub_wait"})"));
    // Blockly's copy data as a whole.
    CHECK((*parseClipboard(R"({"paster":"block","blockState":{"type":"hub_wait"}})"))["type"] == "hub_wait");
}

TEST_CASE("actions: clean up puts the stacks in a column as Blockly does")
{
    const Json golden = layoutsGolden();
    auto text = fakeText(golden);
    for (const Json& expected : golden["cleanUps"])
    {
        Workspace workspace(test::library());
        Json input = test::readSample("program")["input"];
        input.erase("workspaceComments");
        loadWorkspace(workspace, input);
        if (!expected["immovable"].is_null())
            workspace.blockById(expected["immovable"].get<std::string>())->setMovable(false);
        History history;
        Edits edits(workspace, history);
        LayoutCache layouts(Constants::make(test::library()->theme(), *text), text);
        cleanUp(edits, layouts);
        for (const auto& [id, at] : expected["positions"].items())
        {
            CAPTURE(id);
            const Point p = workspace.blockById(id)->position();
            CHECK(std::abs(p.x - at[0].get<double>()) < 1e-6);
            CHECK(std::abs(p.y - at[1].get<double>()) < 1e-6);
        }
        // One step back.
        const Json before = saveWorkspace(workspace);
        CHECK(edits.undo());
        CHECK_FALSE(history.canUndo());
        CHECK(edits.redo());
        CHECK(saveWorkspace(workspace) == before);
    }
}

TEST_CASE("actions: menu rules of blocks and the workspace")
{
    const auto lib = test::library();
    Workspace workspace(lib);
    loadWorkspace(workspace, test::readSample("program")["input"]);
    History history;
    Edits edits(workspace, history);

    // "Delete N blocks": the block with its inputs (shadows count, as in Blockly), not the
    // blocks below it.
    CHECK(deleteCount(*workspace.blockById("b2")) == 2);  // set count to 0
    CHECK(deleteCount(*workspace.blockById("b12")) == 2); // start motor at 50, not the wait below
    std::size_t all = 0;
    for (Block* top : workspace.topBlocks())
        all += deleteCount(*top);
    CHECK(deletableBlocks(workspace).size() == all);
    CHECK(all == workspace.blockCount());
    // A stack that can't be deleted keeps its first block; the rest can go.
    workspace.blockById("b1")->setDeletable(false);
    const std::vector<Block*> deletable = deletableBlocks(workspace);
    CHECK(std::ranges::find(deletable, workspace.blockById("b1")) == deletable.end());
    CHECK(std::ranges::find(deletable, workspace.blockById("b2")) != deletable.end());
    CHECK(deletable.size() == all - 1);

    // Copy needs the block's own flags; shadows are never copied.
    CHECK(isCopyable(*workspace.blockById("b2")));
    CHECK_FALSE(isCopyable(*workspace.blockById("b3")));
    CHECK_FALSE(canDelete(*workspace.blockById("b3")));
    CHECK_FALSE(isCopyable(*workspace.blockById("b1")));

    // Inline inputs: two inputs side by side that aren't statements.
    CHECK(canToggleInline(*workspace.blockById("b9")));       // compare: A op B
    CHECK_FALSE(canToggleInline(*workspace.blockById("b1"))); // a hat with one statement input
    CHECK(canToggleInline(*workspace.blockById("b14")));       // wait: the number, then "seconds"
    CHECK_FALSE(canToggleInline(*workspace.blockById("b10"))); // a variable alone

    // Collapse / expand the stacks' main lines.
    CHECK(anyStackBlock(workspace, false));
    CHECK_FALSE(anyStackBlock(workspace, true));
    setStacksCollapsed(edits, true);
    CHECK(workspace.blockById("b4")->isCollapsed());
    CHECK_FALSE(workspace.blockById("b5")->isCollapsed()); // inside a stack, not on its main line
    CHECK_FALSE(anyStackBlock(workspace, false));
    CHECK(edits.undo());
    CHECK_FALSE(workspace.blockById("b4")->isCollapsed());
    CHECK_FALSE(history.canUndo());
}

TEST_CASE("actions: the items block types add to their menus")
{
    const auto lib = test::library();
    Workspace workspace(lib);
    loadWorkspace(workspace, test::readSample("program")["input"]);

    // Variables: the opposite block, with the variable written in full.
    auto items = customMenuItems(*workspace.blockById("b2"), false);
    REQUIRE(items.size() == 1);
    CHECK(items[0].text == "Create 'get count'");
    CHECK(items[0].state == Json::parse(R"({"type":"variables_get","fields":{"VAR":{"id":"v-count","name":"count","type":""}}})"));
    items = customMenuItems(*workspace.blockById("b10"), false);
    REQUIRE(items.size() == 1);
    CHECK(items[0].text == "Create 'set count'");
    CHECK(items[0].state["type"] == "variables_set");
    // In the toolbox: delete, then rename.
    items = customMenuItems(*workspace.blockById("b10"), true);
    REQUIRE(items.size() == 2);
    CHECK(items[0].kind == CustomItem::Kind::DeleteVariable);
    CHECK(items[0].text == "Delete the 'count' variable");
    CHECK(items[1].kind == CustomItem::Kind::RenameVariable);
    CHECK(items[1].name == "v-count");
    CHECK(customMenuItems(*workspace.blockById("b2"), true).empty());

    // A definition: a call (as the plus-minus plugin makes it), then a getter per parameter.
    Block* def = workspace.blockById("b26");
    items = customMenuItems(*def, false);
    CHECK(texts(items) == std::vector<std::string>{"Create 'blink'", "Create 'get x'"});
    CHECK(items[0].state == Json::parse(R"({"type":"procedures_callnoreturn","extraState":{"name":"blink","params":["x"]}})"));
    CHECK(items[1].state["fields"]["VAR"]["id"] == "v-x");
    def->setCollapsed(true);
    CHECK(customMenuItems(*def, false).size() == 1);
    // A call: its definition.
    items = customMenuItems(*workspace.blockById("b24"), false);
    REQUIRE(items.size() == 1);
    CHECK(items[0].kind == CustomItem::Kind::HighlightDefinition);
    CHECK(procedureDefinition(workspace, items[0].name) == def);
    // A loop's counter.
    CHECK(texts(customMenuItems(*workspace.blockById("b27"), false)) == std::vector<std::string>{"Create 'get i'"});
    CHECK(customMenuItems(*workspace.blockById("b6"), false).empty());
}

TEST_CASE("actions: stacks in Blockly's order")
{
    Workspace workspace(test::library());
    loadWorkspace(workspace, test::readSample("program")["input"]);
    std::vector<std::string> order;
    for (Block* b : orderedTopBlocks(workspace))
        order.push_back(b->id());
    // b26 is at the top on the right: just below b1 at the left (3 degrees).
    CHECK(order == std::vector<std::string>{"b1", "b26", "b4"});
}
