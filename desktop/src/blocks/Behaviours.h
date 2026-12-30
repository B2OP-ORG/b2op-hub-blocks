#pragma once

#include "blocks/Model.h"

#include <optional>
#include <string>

// What particular block types do beyond their definition, ported from Blockly's blocks/*.ts
// and the web app's src/blocks/defs/: extra state, changing shape, field validators.
namespace b2op::blocks::behaviour
{

/// Right after a block was made from its definition.
void init(Block& block);
/// Whether the type saves extra state at all (Blockly: saveExtraState or mutationToDom).
bool hasExtraState(const Block& block);
/// Blockly's loadExtraState() / domToMutation() (for a string in the old XML form).
void loadExtraState(Block& block, const Json& state);
/// Blockly's saveExtraState() / mutationToDom(); null for nothing.
Json saveExtraState(const Block& block);
/// The field validator of the block type, run before a field takes `value`: the value to use
/// (maybe changed), or nothing to refuse it. May change the block.
std::optional<Json> validate(Block& block, const Field& field, const Json& value);
/// Blockly's updateVarName(): a variable was renamed (procedure definitions show the new name
/// of a parameter).
void updateVarName(Block& block, std::string_view variableId);
/// A plus or minus button (an image field with a name, or the minus of a parameter row) was
/// clicked: the block changes its shape. False when it has no such button there.
bool click(Block& block, const Input& input, const Field& field);
/// Whether a field is such a button.
bool isButton(const Block& block, const Input& input, const Field& field);
/// Text of fields whose text is not simply their value (pins, remote names, …).
std::string fieldText(const Block& block, const Field& field);
/// Block types this file knows the extra state of.
bool knowsExtraStateOf(std::string_view type);

/// Attributes of a <mutation> element in the old XML form, and its <arg> children.
struct XmlMutation
{
    std::vector<std::pair<std::string, std::string>> attributes;
    std::vector<std::vector<std::pair<std::string, std::string>>> args;
    std::optional<std::string> attribute(std::string_view name) const;
};
std::optional<XmlMutation> parseMutation(std::string_view xml);
/// `<mutation a="1" b="2"></mutation>` as Blockly writes it.
std::string writeMutation(const std::vector<std::pair<std::string, std::string>>& attributes);

} // namespace b2op::blocks::behaviour
