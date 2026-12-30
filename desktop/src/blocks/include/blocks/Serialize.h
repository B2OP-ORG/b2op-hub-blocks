#pragma once

#include "blocks/Model.h"

#include <functional>
#include <string>
#include <vector>

// Blockly's JSON format (serialization.workspaces / serialization.blocks), read and written
// so that a file loaded and saved without edits keeps the structure Blockly gives it.
// Nothing is dropped: unknown block types become placeholders that keep their JSON, and
// members, fields and connections that don't fit are written back as they were.
namespace b2op::blocks
{

/// What did not load as a normal block, for a notice. The workspace is usable regardless.
struct LoadReport
{
    /// Block types this program doesn't know (shown as placeholders).
    std::vector<std::string> unknownTypes;
    /// Other problems in English, for the log.
    std::vector<std::string> problems;
    bool empty() const { return unknownTypes.empty() && problems.empty(); }
};

/// Replaces the workspace's contents with `state` (Blockly's workspace JSON).
LoadReport loadWorkspace(Workspace& workspace, const Json& state);
/// The workspace as Blockly's workspaces.save() writes it.
Json saveWorkspace(const Workspace& workspace);

/// Blockly's appendInternal(): a block with everything below it, connected to `parent` if
/// given (a placeholder if it doesn't fit there).
Block& loadBlockState(Workspace& workspace, const Json& state, Connection* parent, bool isShadow);
/// Blockly's blocks.save(). `full` also writes the names of variables.
Json saveBlockState(const Block& block, bool addCoordinates, bool full = true, bool saveIds = true);

/// Makes variable fields without a variable take their default one (Blockly's initModel()).
void initModel(Block& block);

/// Upgrades workspace JSON written by older versions of the web app (src/blocks/migrate.ts).
/// `remoteKind` gives the value kind ("number", "bool", "text") of a remote control name, or
/// "" when unknown.
Json migrateWorkspaceState(const Json& state, const std::function<std::string(const std::string&)>& remoteKind = {});

} // namespace b2op::blocks
