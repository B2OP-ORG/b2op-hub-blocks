#include "blocks/Actions.h"

#include "blocks/Serialize.h"

#include "base/Json.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace b2op::blocks
{

namespace
{

std::string fill(std::string text, std::string_view value)
{
    if (const auto at = text.find("%1"); at != std::string::npos)
        text.replace(at, 2, value);
    return text;
}

std::size_t countOf(Block& block)
{
    std::size_t n = 0;
    block.forEachDescendant([&](Block&) { ++n; });
    return n;
}

/// A variable field's state as FieldVariable.saveState(true) writes it.
Json variableState(const Workspace& workspace, std::string_view id)
{
    const Variable* v = workspace.variables().byId(id);
    if (!v)
        return Json{{"id", std::string(id)}};
    return Json{{"id", v->id}, {"name", v->name}, {"type", v->type}};
}

struct Bounds
{
    double left = 0, top = 0, right = 0, bottom = 0;
    /// Blockly's Rect.intersects().
    bool intersects(const Bounds& o) const { return left <= o.right && right >= o.left && bottom >= o.top && top <= o.bottom; }
};

Bounds boundsOf(Block& top, LayoutCache& layouts)
{
    const Point at = top.position();
    const Point size = layouts.stackSize(top);
    return {at.x, at.y, at.x + size.x, at.y + size.y};
}

} // namespace

Json copyState(const Block& block, Point position)
{
    Json state = saveBlockState(block, true, true, false);
    state.erase("next");
    // Blockly's blocks.save() rounds the coordinates (Math.round()).
    state["x"] = std::floor(position.x + 0.5);
    state["y"] = std::floor(position.y + 0.5);
    return state;
}

std::string clipboardText(const Json& state)
{
    return state.dump();
}

std::optional<Json> parseClipboard(std::string_view text)
{
    const auto parsed = base::parseJson(text);
    if (!parsed || !parsed->is_object())
        return std::nullopt;
    Json state = *parsed;
    // Blockly's own copy data holds the block in "blockState".
    if (state.contains("blockState") && state["blockState"].is_object())
        state = state["blockState"];
    if (!state.contains("type") || !state["type"].is_string() || state["type"].get<std::string>().empty())
        return std::nullopt;
    return state;
}

bool isCopyable(const Block& block)
{
    return !block.isShadow() && !block.isInsertionMarker() && block.isDeletable() && block.isMovable();
}

bool canDelete(const Block& block)
{
    return block.isDeletable() && !block.isShadow() && !block.isInsertionMarker();
}

std::size_t deleteCount(const Block& block)
{
    Block& b = const_cast<Block&>(block);
    std::size_t count = countOf(b);
    if (Block* next = b.nextBlock())
        count -= countOf(*next);
    return count;
}

std::vector<Block*> deletableBlocks(const Workspace& workspace)
{
    std::vector<Block*> out;
    const auto add = [&](auto& self, Block& block) -> void {
        if (canDelete(block))
            block.forEachDescendant([&](Block& b) { out.push_back(&b); });
        else
            for (Block* child : block.children())
                self(self, *child);
    };
    for (Block* top : orderedTopBlocks(workspace))
        add(add, *top);
    return out;
}

std::vector<Block*> orderedTopBlocks(const Workspace& workspace)
{
    std::vector<Block*> out = workspace.topBlocks();
    // Workspace.SCAN_ANGLE is 3 degrees.
    const double offset = std::sin(3 * std::numbers::pi / 180);
    std::ranges::stable_sort(out, [&](const Block* a, const Block* b) {
        return a->position().y + offset * a->position().x < b->position().y + offset * b->position().x;
    });
    return out;
}

void cleanUp(Edits& edits, LayoutCache& layouts)
{
    History::Group group(edits.history());
    std::vector<Block*> movable, immovable;
    for (Block* top : orderedTopBlocks(edits.workspace()))
        (top->isMovable() ? movable : immovable).push_back(top);
    std::vector<Bounds> fixed;
    for (Block* block : immovable)
        fixed.push_back(boundsOf(*block, layouts));
    const auto conflict = [&](const Bounds& rect) -> const Bounds* {
        for (const Bounds& other : fixed)
            if (rect.intersects(other))
                return &other;
        return nullptr;
    };
    const double minBlockHeight = layouts.constants().minBlockHeight;
    double cursorY = 0;
    for (Block* block : movable)
    {
        edits.moveTo(*block, {0, cursorY});
        Bounds rect = boundsOf(*block, layouts);
        while (const Bounds* other = conflict(rect))
        {
            cursorY = other->bottom + minBlockHeight;
            edits.moveTo(*block, {0, cursorY});
            rect = boundsOf(*block, layouts);
        }
        cursorY = block->position().y + layouts.stackSize(*block).y + minBlockHeight;
    }
}

bool anyStackBlock(const Workspace& workspace, bool collapsed)
{
    for (Block* top : workspace.topBlocks())
        for (Block* b = top; b; b = b->nextBlock())
            if (b->isCollapsed() == collapsed)
                return true;
    return false;
}

void setStacksCollapsed(Edits& edits, bool collapsed)
{
    History::Group group(edits.history());
    for (Block* top : orderedTopBlocks(edits.workspace()))
        for (Block* b = top; b; b = b->nextBlock())
            edits.setCollapsed(*b, collapsed);
}

bool canToggleInline(const Block& block)
{
    if (!block.isMovable() || block.isCollapsed())
        return false;
    const auto& inputs = block.inputs();
    for (std::size_t i = 1; i < inputs.size(); ++i)
        if (inputs[i - 1]->type() != InputType::Statement && inputs[i]->type() != InputType::Statement)
            return true;
    return false;
}

Block* procedureDefinition(const Workspace& workspace, std::string_view name)
{
    for (Block* top : workspace.topBlocks())
        if ((top->type() == "procedures_defnoreturn" || top->type() == "procedures_defreturn") && top->fieldValue("NAME") == name)
            return top;
    return nullptr;
}

std::vector<CustomItem> customMenuItems(const Block& block, bool inFlyout)
{
    std::vector<CustomItem> out;
    const BlockType* type = block.definition();
    if (!type)
        return out;
    const Workspace& workspace = block.workspace();
    const Library& library = workspace.library();
    const auto variableName = [&](std::string_view id) {
        const Variable* v = workspace.variables().byId(id);
        return v ? v->name : std::string();
    };
    const auto getter = [&](std::string_view id, std::string_view getType = "variables_get") {
        return Json{{"type", std::string(getType)}, {"fields", Json{{"VAR", variableState(workspace, id)}}}};
    };

    // Blockly's variables.ts / variables_dynamic.ts: the opposite block, or in the toolbox
    // renaming and deleting the variable.
    const bool plain = type->hasExtension("contextMenu_variableSetterGetter");
    if (plain || type->hasExtension("contextMenu_variableDynamicSetterGetter"))
    {
        const std::string id = block.fieldValue("VAR");
        const bool get = block.type().starts_with("variables_get");
        if (!inFlyout)
        {
            const std::string opposite = get ? (plain ? "variables_set" : "variables_set_dynamic") : (plain ? "variables_get" : "variables_get_dynamic");
            out.push_back({CustomItem::Kind::CreateBlock,
                           fill(library.message(get ? "VARIABLES_GET_CREATE_SET" : "VARIABLES_SET_CREATE_GET"), variableName(id)),
                           getter(id, opposite), {}});
        }
        else if (get)
        {
            out.push_back({CustomItem::Kind::DeleteVariable, fill(library.message("DELETE_VARIABLE"), variableName(id)), nullptr, id});
            out.push_back({CustomItem::Kind::RenameVariable, library.message("RENAME_VARIABLE"), nullptr, id});
        }
        return out;
    }
    if (inFlyout)
        return out;

    // @blockly/block-plus-minus's procedure definitions: a call, and a getter per parameter.
    if (type->hasExtension("procedure_context_menu"))
    {
        const std::string name = block.fieldValue("NAME");
        Json params = Json::array();
        std::vector<std::string> ids;
        for (const Json& arg : block.state().value("args", Json::array()))
        {
            ids.push_back(arg.value("varId", ""));
            params.push_back(variableName(ids.back()));
        }
        const std::string callType = block.type() == "procedures_defreturn" ? "procedures_callreturn" : "procedures_callnoreturn";
        out.push_back({CustomItem::Kind::CreateBlock, fill(library.message("PROCEDURES_CREATE_DO"), name),
                       Json{{"type", callType}, {"extraState", Json{{"name", name}, {"params", params}}}}, {}});
        if (!block.isCollapsed())
            for (const std::string& id : ids)
                out.push_back({CustomItem::Kind::CreateBlock, fill(library.message("VARIABLES_SET_CREATE_GET"), variableName(id)), getter(id), {}});
        return out;
    }
    // Calls: where the function is defined.
    if (block.type() == "procedures_callnoreturn" || block.type() == "procedures_callreturn")
    {
        out.push_back({CustomItem::Kind::HighlightDefinition, library.message("PROCEDURES_HIGHLIGHT_DEF"), nullptr, block.fieldValue("NAME")});
        return out;
    }
    // Loops with a counter: a getter of it.
    if (type->hasExtension("contextMenu_newGetVariableBlock") && !block.isCollapsed())
    {
        const std::string id = block.fieldValue("VAR");
        out.push_back({CustomItem::Kind::CreateBlock, fill(library.message("VARIABLES_SET_CREATE_GET"), variableName(id)), getter(id), {}});
    }
    return out;
}

} // namespace b2op::blocks
