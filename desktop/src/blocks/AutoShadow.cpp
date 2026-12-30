#include "blocks/AutoShadow.h"

#include "blocks/Events.h"

#include "i18n/Translations.h"

#include <algorithm>

namespace b2op::blocks
{

Json translateKeys(const Json& state)
{
    if (state.is_object())
    {
        if (state.size() == 1 && state.contains("key") && state["key"].is_string())
            return i18n::tr(state["key"].get<std::string>());
        Json out = Json::object();
        for (const auto& [key, value] : state.items())
            out[key] = translateKeys(value);
        return out;
    }
    if (state.is_array())
    {
        Json out = Json::array();
        for (const Json& value : state)
            out.push_back(translateKeys(value));
        return out;
    }
    return state;
}

Json defaultShadow(const Library& library, std::string_view type, std::string_view input, const Check& check)
{
    const auto& table = library.toolbox().defaultShadows;
    if (const auto byType = table.find(type); byType != table.end())
        if (const auto it = byType->second.find(std::string(input)); it != byType->second.end())
            return translateKeys(it->second);
    // shadowForCheck(): untyped inputs of text blocks take text, others numbers.
    std::vector<std::string> kinds = check && !check->empty() ? *check : std::vector<std::string>{type.starts_with("text_") ? "String" : "Number"};
    if (std::ranges::find(kinds, "Array") != kinds.end())
        return nullptr;
    for (const std::string& kind : kinds)
    {
        if (kind == "Number")
            return Json{{"type", "math_number"}, {"fields", Json{{"NUM", 0}}}};
        if (kind == "String")
            return Json{{"type", "text"}, {"fields", Json{{"TEXT", ""}}}};
        if (kind == "Boolean")
            return Json{{"type", "logic_boolean"}, {"fields", Json{{"BOOL", "TRUE"}}}};
    }
    return nullptr;
}

void fillShadows(Block& block)
{
    if (block.isShadow() || block.isPlaceholder())
        return;
    // Inputs may change while shadows are added: go by name.
    std::vector<std::string> names;
    for (const auto& input : block.inputs())
        if (input->connection() && input->connection()->type() == ConnectionType::Value)
            names.push_back(input->name());
    for (const std::string& name : names)
    {
        Input* input = block.input(name);
        if (!input || !input->connection())
            continue;
        Connection& connection = *input->connection();
        if (connection.target() || !connection.shadowState().is_null())
            continue;
        const Json shadow = defaultShadow(block.workspace().library(), block.type(), name, connection.check());
        if (shadow.is_null())
            continue;
        block.workspace().setShadowState(connection, shadow);
        block.workspace().record({Event::Type::Shadow, block.id(), name, nullptr, connection.shadowState()});
    }
}

void fillAllShadows(Workspace& workspace)
{
    std::vector<Block*> blocks;
    for (Block* top : workspace.topBlocks())
        top->forEachDescendant([&](Block& b) { blocks.push_back(&b); });
    for (Block* block : blocks)
        fillShadows(*block);
}

} // namespace b2op::blocks
