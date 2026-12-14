#pragma once

#include "blocks/Model.h"

// Empty value inputs get a shadow, so every slot stays editable (src/blocks/autoShadow.ts).
namespace b2op::blocks
{

/// The shadow an input of `type` gets, or null: the toolbox's choice for that input, else
/// one by its check (0, "", true; none for lists).
Json defaultShadow(const Library& library, std::string_view type, std::string_view input, const Check& check);
/// Toolbox texts given as {"key": …} in the app's language.
Json translateKeys(const Json& state);
/// Fills the empty value inputs of one block.
void fillShadows(Block& block);
/// Of every block, as the web app does right after loading a file.
void fillAllShadows(Workspace& workspace);

} // namespace b2op::blocks
