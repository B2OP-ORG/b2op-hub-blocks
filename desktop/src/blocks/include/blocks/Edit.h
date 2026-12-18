#pragma once

#include "blocks/Events.h"
#include "blocks/Model.h"

#include <optional>
#include <vector>
#include <string_view>

// What a user does to blocks, each as one undoable step (a group of events). The block editor
// calls these; tests call them the way the editor would.
namespace b2op::blocks
{

class Edits
{
  public:
    Edits(Workspace& workspace, History& history);
    ~Edits();
    Edits(const Edits&) = delete;
    Edits& operator=(const Edits&) = delete;

    Workspace& workspace() const { return m_workspace; }
    History& history() const { return m_history; }

    /// A new stack from Blockly JSON (from the toolbox, the trash, the clipboard).
    Block& create(const Json& state, Point at);
    /// Moves a stack's first block.
    void moveTo(Block& top, Point at);
    /// Plugs a stack's first block into a connection (Blockly's connect(): what was there goes
    /// below it or away).
    bool connect(Block& child, Connection& connection);
    /// Takes a block off its parent; with `heal`, the blocks below it close the gap (Blockly's
    /// unplug()).
    void unplug(Block& block, bool heal);
    /// Deletes a block with what is in its inputs; the blocks below it go too unless `heal`.
    void remove(Block& block, bool heal);
    /// Sets a field as the user does: checked, maybe changed, undoable. False when refused.
    bool setField(Block& block, std::string_view name, const Json& value);
    /// A plus or minus button of the block was clicked. False when nothing changed.
    bool click(Block& block, const Input& input, const Field& field);
    void setCollapsed(Block& block, bool collapsed);
    void setInline(Block& block, bool inline_);
    void setDisabled(Block& block, bool disabled, const std::string& reason = "MANUALLY_DISABLED");
    void setComment(Block& block, std::optional<BlockComment> comment);

    /// A new variable (the name must be free).
    const Variable& createVariable(const std::string& name, const std::string& type);
    /// Renames a variable. False when another variable of its type already has the name.
    bool renameVariable(std::string_view id, const std::string& name);
    /// Deletes a variable and the blocks that use it. False when it is a function's parameter
    /// (Blockly refuses that too).
    bool deleteVariable(std::string_view id);
    /// The name of the function the variable is a parameter of, if any.
    std::optional<std::string> parameterOf(std::string_view variableId) const;
    /// Blocks that use the variable: variable fields, parameters of definitions.
    std::vector<Block*> usesOf(std::string_view variableId) const;

    /// Changes a comment on the workspace (text, place, size, collapsed).
    void changeWorkspaceComment(const WorkspaceComment& comment);
    void removeWorkspaceComment(std::string_view id);
    void addWorkspaceComment(WorkspaceComment comment);

    bool undo() { return m_history.undo(m_workspace); }
    bool redo() { return m_history.redo(m_workspace); }

  private:
    Workspace& m_workspace;
    History& m_history;
};

/// Whether a field is one of the block's plus and minus buttons.
bool isShapeButton(const Block& block, const Input& input, const Field& field);
/// The block's extra state as saved (null for none), and loading one: for stand-ins that look
/// like a block (insertion markers).
Json extraStateOf(const Block& block);
void applyExtraState(Block& block, const Json& state);

/// The connection of a block's only value input, or null (Blockly's getOnlyValueConnection()).
Connection* onlyValueConnection(const Block& block);
/// The next connection at the end of a stack, or null when the last block has none.
Connection* lastConnectionInStack(Block& block);

} // namespace b2op::blocks
