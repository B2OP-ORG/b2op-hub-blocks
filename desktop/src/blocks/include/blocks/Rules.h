#pragma once

#include "blocks/Model.h"

#include <string>

// What blocks check about themselves after a change (Blockly's onchange handlers of the
// built-in blocks and the web app's warning extensions).
namespace b2op::blocks
{

/// After blocks moved or came (Blockly: BLOCK_MOVE, BLOCK_CREATE): "break" outside a loop and
/// "return" outside a function are disabled with a warning; "return" takes the shape of its
/// function. Not recorded for undo, as in Blockly.
void applyMoveRules(Workspace& workspace);
/// The warnings of the web app's extensions, for every block: message names, event reporters
/// outside their hat, pins the board doesn't have.
void updateWarnings(Workspace& workspace);

} // namespace b2op::blocks
