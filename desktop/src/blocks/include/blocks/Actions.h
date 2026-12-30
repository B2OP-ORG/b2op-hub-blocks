#pragma once

#include "blocks/Edit.h"
#include "blocks/Layout.h"
#include "blocks/Model.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What the block editor's context menus and clipboard do, ported from Blockly 12's
// contextmenu_items.ts, the blocks' customContextMenu() and the clipboard: the rules for
// which items show, their texts, and the actions that need no screen.
namespace b2op::blocks
{

/// Blockly's snap radius, also the step pasted and duplicated blocks move by.
inline constexpr double kSnapRadius = 28;

/// Blockly's toCopyData(): the block with what is in its inputs, without the blocks below
/// it, without ids, at `position`. Variables are written in full, so a paste into another
/// program makes them.
Json copyState(const Block& block, Point position);
/// What goes on the system clipboard: the copy as Blockly JSON.
std::string clipboardText(const Json& state);
/// A copy from clipboard text, or nothing when the text is no block.
std::optional<Json> parseClipboard(std::string_view text);

/// Blockly's isCopyable(): its own flags allow deleting and moving it.
bool isCopyable(const Block& block);
/// Blockly's isDeletable(): a block that is no shadow and may be deleted.
bool canDelete(const Block& block);
/// The number in "Delete N blocks" of a block's menu: it and what is in its inputs, shadows
/// included (as Blockly counts), not the blocks below it.
std::size_t deleteCount(const Block& block);
/// What the workspace's "Delete N blocks" removes, in Blockly's order: every block of the
/// deletable stacks, shadows included, and the deletable ones inside stacks that are not.
std::vector<Block*> deletableBlocks(const Workspace& workspace);

/// Stacks from top to bottom, slightly left before right (Blockly's getTopBlocks(true)).
std::vector<Block*> orderedTopBlocks(const Workspace& workspace);
/// Blockly's cleanUp(): the stacks in a column at the left, one undo step.
void cleanUp(Edits& edits, LayoutCache& layouts);
/// Whether a block of the stacks' main lines (not those in inputs) is collapsed / expanded,
/// for "Expand blocks" / "Collapse blocks".
bool anyStackBlock(const Workspace& workspace, bool collapsed);
/// Collapses or expands the stacks' main lines, one undo step.
void setStacksCollapsed(Edits& edits, bool collapsed);

/// Whether "Inline inputs" / "External inputs" shows for a block.
bool canToggleInline(const Block& block);

/// An item a block type adds to its menu (its customContextMenu()).
struct CustomItem
{
    enum class Kind
    {
        /// Makes `state` next to the block.
        CreateBlock,
        /// Shows the definition of the function `name`.
        HighlightDefinition,
        /// Renames / deletes the variable `name` (its id) from the toolbox.
        RenameVariable,
        DeleteVariable,
    };
    Kind kind = Kind::CreateBlock;
    std::string text;
    Json state;
    std::string name;
};
/// The items a block's type adds, in Blockly's order; `inFlyout` for a block of the toolbox.
/// Rename and delete go before Blockly's own items, the others after them.
std::vector<CustomItem> customMenuItems(const Block& block, bool inFlyout);

/// The definition of a function by its name, or null.
Block* procedureDefinition(const Workspace& workspace, std::string_view name);

} // namespace b2op::blocks
