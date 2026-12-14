#pragma once

#include "blocks/Model.h"

// Which connections fit together: Blockly's ConnectionChecker (safety and type checks).
namespace b2op::blocks
{

/// Both say nothing, or they share a type.
bool checksMatch(const Check& a, const Check& b);
/// Blockly's doTypeChecks() between two connections.
bool typesMatch(const Connection& a, const Connection& b);
/// Whether `a` and `b` may be joined: opposite kinds, other blocks, no real block below a
/// shadow, and matching types (Blockly's canConnect() without the dragging rules).
bool canConnect(const Connection& a, const Connection& b);

} // namespace b2op::blocks
