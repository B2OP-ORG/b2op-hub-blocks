#include "blocks/Serialize.h"

#include "Behaviours.h"
#include "blocks/Checks.h"
#include "blocks/JsValue.h"

#include <fmt/format.h>

#include <cmath>

namespace b2op::blocks
{

namespace
{

/// Problems of the load that is running (main thread only).
LoadReport* g_report = nullptr;

void problem(std::string text)
{
    if (g_report)
        g_report->problems.push_back(std::move(text));
}

/// Members of a block's JSON that this file reads.
bool isKnownMember(std::string_view key)
{
    static constexpr std::string_view known[] = {
        "type", "id", "x", "y", "collapsed", "deletable", "movable", "editable", "enabled", "disabledReasons",
        "inline", "data", "extraState", "icons", "fields", "inputs", "next",
    };
    for (std::string_view k : known)
        if (k == key)
            return true;
    return false;
}

double numberOr(const Json& value, double fallback)
{
    return value.is_number() ? value.get<double>() : fallback;
}

/// JavaScript truthiness of a JSON value.
bool truthy(const Json& value)
{
    if (value.is_null())
        return false;
    if (value.is_boolean())
        return value.get<bool>();
    if (value.is_number())
        return value.get<double>() != 0 && !std::isnan(value.get<double>());
    if (value.is_string())
        return !value.get<std::string>().empty();
    return true;
}

void loadAttributes(Block& block, const Json& state)
{
    if (truthy(state.value("collapsed", Json())))
        block.setCollapsed(true);
    if (state.contains("deletable") && state["deletable"] == false)
        block.setDeletable(false);
    if (state.contains("movable") && state["movable"] == false)
        block.setMovable(false);
    if (state.contains("editable") && state["editable"] == false)
        block.setEditable(false);
    if (state.contains("enabled") && state["enabled"] == false)
        block.setDisabledReason(true, "MANUALLY_DISABLED");
    if (state.contains("disabledReasons") && state["disabledReasons"].is_array())
        for (const Json& reason : state["disabledReasons"])
            block.setDisabledReason(true, jsString(reason));
    if (state.contains("inline") && state["inline"].is_boolean())
        block.setInputsInline(state["inline"].get<bool>());
    if (state.contains("data"))
    {
        if (state["data"].is_string())
            block.setData(state["data"].get<std::string>());
        else if (!state["data"].is_null())
            block.kept().members["data"] = state["data"];
    }
}

void loadIcons(Block& block, const Json& icons)
{
    if (!icons.is_object())
        return;
    for (const auto& [name, icon] : icons.items())
    {
        if (name != "comment" || !icon.is_object())
        {
            block.kept().members["icons"][name] = icon;
            continue;
        }
        BlockComment comment;
        comment.text = icon.contains("text") && !icon["text"].is_null() ? jsString(icon["text"]) : std::string();
        comment.width = numberOr(icon.value("width", Json()), 160);
        comment.height = numberOr(icon.value("height", Json()), 80);
        comment.pinned = icon.value("pinned", Json(false)) == true;
        if (icon.contains("x") && icon.contains("y") && icon["x"].is_number() && icon["y"].is_number())
            comment.position = Point{icon["x"].get<double>(), icon["y"].get<double>()};
        block.setComment(comment);
    }
}

void loadVariableField(Block& block, const Field& field, const Json& value)
{
    Json state = value;
    if (state.is_string())
        state = Json{{"name", state}};
    if (!state.is_object())
        return;
    std::string id = state.contains("id") && truthy(state["id"]) ? jsString(state["id"]) : std::string();
    std::optional<std::string> name;
    if (state.contains("name") && state["name"].is_string())
        name = state["name"].get<std::string>();
    const std::string type = state.contains("type") && truthy(state["type"]) ? jsString(state["type"]) : std::string();
    const Variable& variable = block.workspace().getOrCreateVariable(id, name, type);
    block.setFieldValue(field.name(), variable.id);
}

void loadFields(Block& block, const Json& fields)
{
    if (!fields.is_object())
        return;
    for (const auto& [name, value] : fields.items())
    {
        const Field* field = block.field(name);
        if (!field || !field->isSerializable())
        {
            // Blockly drops it with a warning; it is kept here.
            block.kept().fields[name] = value;
            continue;
        }
        if (field->kind() == FieldKind::Variable)
            loadVariableField(block, *field, value);
        else if (!block.setFieldValue(name, value))
            problem(fmt::format("{} {}: field {} refused {}", block.type(), block.id(), name, value.dump()));
    }
}

void loadConnection(Block& block, Connection& connection, const Json& state, const std::string& keptName)
{
    Workspace& workspace = block.workspace();
    if (!state.is_object())
        return;
    if (state.contains("shadow") && state["shadow"].is_object())
    {
        workspace.setShadowState(connection, state["shadow"]);
    }
    if (state.contains("block") && state["block"].is_object())
    {
        if (block.isShadow())
        {
            // Blockly refuses a real block below a shadow; keep it as it was.
            problem(fmt::format("{} {}: real block below a shadow", block.type(), block.id()));
            block.kept().blocks[keptName] = state["block"];
            return;
        }
        loadBlockState(workspace, state["block"], &connection, false);
    }
}

/// Connections for a placeholder: what its place in the tree needs.
void shapePlaceholder(Block& block, const Json& state, const Connection* parent)
{
    if (parent && parent->type() == ConnectionType::Value)
        block.setOutput(true);
    else if (parent || state.contains("next"))
    {
        block.setPrevious(true);
        block.setNext(true);
    }
}

} // namespace

void initModel(Block& block)
{
    if (!block.definition())
        return;
    for (const auto& input : block.inputs())
        for (const auto& field : input->fields())
        {
            if (field->kind() != FieldKind::Variable || !field->value().empty())
                continue;
            // A fixed default name, or a fresh one (i, j, k, …).
            const auto value = block.definition()->values.find(field->name());
            std::optional<std::string> name;
            if (value != block.definition()->values.end() && value->second.is_string() && !value->second.get<std::string>().empty())
                name = value->second.get<std::string>();
            const Variable& variable = block.workspace().getOrCreateVariable({}, name, field->spec()->defaultType);
            block.setFieldText(field->name(), variable.id);
        }
}

Block& loadBlockState(Workspace& workspace, const Json& state, Connection* parent, bool isShadow)
{
    const std::string type = state.contains("type") && state["type"].is_string() ? state["type"].get<std::string>() : std::string();
    const std::string id = state.contains("id") && state["id"].is_string() ? state["id"].get<std::string>() : std::string();
    Block& block = workspace.newBlock(type, id);
    block.setShadow(isShadow);

    if (block.isPlaceholder())
    {
        if (g_report)
            g_report->unknownTypes.push_back(type);
        Json kept = state;
        kept.erase("next");
        block.setPlaceholderJson(kept);
        shapePlaceholder(block, state, parent);
    }
    if (!parent)
        block.setPosition({numberOr(state.value("x", Json()), 0), numberOr(state.value("y", Json()), 0)});

    if (!block.isPlaceholder())
    {
        loadAttributes(block, state);
        if (state.contains("extraState") && truthy(state["extraState"]) && behaviour::hasExtraState(block))
            behaviour::loadExtraState(block, state["extraState"]);
    }

    if (parent)
    {
        Connection* own = parent->type() == ConnectionType::Value ? block.output() : block.previous();
        if (!own || !canConnect(*parent, *own) || !workspace.connect(*parent, block))
        {
            // Blockly stops loading here; the block is kept with its parent instead.
            problem(fmt::format("{} {} does not fit below {}", block.type(), block.id(), parent->owner().type()));
            Block& owner = parent->owner();
            std::string name;
            if (parent->type() == ConnectionType::Next)
                owner.kept().next = state;
            else
            {
                for (const auto& input : owner.inputs())
                    if (input->connection() == parent)
                        name = input->name();
                owner.kept().blocks[name] = state;
            }
            workspace.deleteBlock(block);
            return owner;
        }
    }

    if (block.isPlaceholder())
    {
        if (state.contains("next") && block.next())
            loadConnection(block, *block.next(), state["next"], {});
        return block;
    }

    if (state.contains("icons"))
        loadIcons(block, state["icons"]);
    if (state.contains("fields"))
        loadFields(block, state["fields"]);
    if (state.contains("inputs") && state["inputs"].is_object())
    {
        for (const auto& [name, connection] : state["inputs"].items())
        {
            Input* input = block.input(name);
            if (!input || !input->connection())
            {
                problem(fmt::format("{} {} has no input {}", block.type(), block.id(), name));
                block.kept().inputs[name] = connection;
                continue;
            }
            loadConnection(block, *input->connection(), connection, name);
        }
    }
    if (state.contains("next"))
    {
        if (!block.next())
        {
            problem(fmt::format("{} {} has no next connection", block.type(), block.id()));
            block.kept().next = state["next"];
        }
        else
            loadConnection(block, *block.next(), state["next"], {});
    }
    for (const auto& [key, value] : state.items())
        if (!isKnownMember(key))
            block.kept().members[key] = value;
    initModel(block);
    return block;
}

namespace
{

Json saveConnection(const Connection& connection, bool full, bool saveIds)
{
    Json shadow;
    const Block* child = connection.target();
    if (child && child->isInsertionMarker())
    {
        // The marker stands where the shadow is: the shadow counts.
        child = nullptr;
    }
    if (child && child->isShadow())
        shadow = saveBlockState(*child, false, true, true);
    else
        shadow = connection.shadowState();
    if (shadow.is_null() && !child)
        return nullptr;
    Json state = Json::object();
    if (!shadow.is_null())
        state["shadow"] = shadow;
    if (child && !child->isShadow())
        state["block"] = saveBlockState(*child, false, full, saveIds);
    return state;
}

Json saveField(const Block& block, const Field& field, bool full)
{
    switch (field.kind())
    {
    case FieldKind::Number:
        return jsonNumber(field.number());
    case FieldKind::Variable:
    {
        Json state = Json{{"id", field.value()}};
        if (full)
        {
            const Variable* variable = block.workspace().variables().byId(field.value());
            state["name"] = variable ? variable->name : std::string();
            state["type"] = variable ? variable->type : std::string();
        }
        return state;
    }
    default:
        return field.value();
    }
}

} // namespace

Json saveBlockState(const Block& block, bool addCoordinates, bool full, bool saveIds)
{
    Json state = Json::object();
    if (block.isPlaceholder())
    {
        state = block.placeholderJson();
        if (saveIds)
            state["id"] = block.id();
        if (addCoordinates)
        {
            state["x"] = jsonNumber(std::round(block.position().x));
            state["y"] = jsonNumber(std::round(block.position().y));
        }
        else
        {
            state.erase("x");
            state.erase("y");
        }
        if (block.next())
        {
            if (Json next = saveConnection(*block.next(), full, saveIds); !next.is_null())
                state["next"] = next;
        }
        return state;
    }

    state["type"] = block.type();
    if (saveIds)
        state["id"] = block.id();
    if (addCoordinates)
    {
        state["x"] = jsonNumber(std::round(block.position().x));
        state["y"] = jsonNumber(std::round(block.position().y));
    }
    // Attributes
    if (block.isCollapsed())
        state["collapsed"] = true;
    if (!block.isEnabled())
        state["disabledReasons"] = block.disabledReasons();
    if (!block.isDeletable())
        state["deletable"] = false;
    if (!block.isMovable())
        state["movable"] = false;
    if (!block.isEditable())
        state["editable"] = false;
    if (const auto setting = block.inputsInlineSetting(); setting && (!block.definition()->inputsInline || *block.definition()->inputsInline != *setting))
        state["inline"] = *setting;
    if (block.data() && !block.data()->empty())
        state["data"] = *block.data();
    else if (block.kept().members.contains("data"))
        state["data"] = block.kept().members["data"];
    // Extra state
    if (behaviour::hasExtraState(block))
        if (Json extra = behaviour::saveExtraState(block); !extra.is_null())
            state["extraState"] = extra;
    // Icons
    Json icons = Json::object();
    if (block.comment() && !block.comment()->text.empty())
    {
        const BlockComment& c = *block.comment();
        Json comment = Json{{"text", c.text}, {"pinned", c.pinned}, {"height", jsonNumber(c.height)}, {"width", jsonNumber(c.width)}};
        if (c.position)
        {
            comment["x"] = jsonNumber(c.position->x);
            comment["y"] = jsonNumber(c.position->y);
        }
        icons["comment"] = comment;
    }
    if (block.kept().members.contains("icons"))
        for (const auto& [name, icon] : block.kept().members["icons"].items())
            icons[name] = icon;
    if (!icons.empty())
        state["icons"] = icons;
    // Fields
    Json fields = Json::object();
    for (const auto& input : block.inputs())
        for (const auto& field : input->fields())
            if (field->isSerializable())
                fields[field->name()] = saveField(block, *field, full);
    for (const auto& [name, value] : block.kept().fields.items())
        if (!fields.contains(name))
            fields[name] = value;
    if (!fields.empty())
        state["fields"] = fields;
    // Inputs
    Json inputs = Json::object();
    for (const auto& input : block.inputs())
    {
        if (!input->connection())
            continue;
        Json connection = saveConnection(*input->connection(), full, saveIds);
        if (const auto kept = block.kept().blocks.find(input->name()); kept != block.kept().blocks.end())
        {
            if (connection.is_null())
                connection = Json::object();
            connection["block"] = kept.value();
        }
        if (!connection.is_null())
            inputs[input->name()] = connection;
    }
    for (const auto& [name, connection] : block.kept().inputs.items())
        if (!inputs.contains(name))
            inputs[name] = connection;
    if (!inputs.empty())
        state["inputs"] = inputs;
    // Next
    if (block.next())
    {
        if (Json next = saveConnection(*block.next(), full, saveIds); !next.is_null())
            state["next"] = next;
        else if (!block.kept().next.is_null())
            state["next"] = Json{{"block", block.kept().next}};
    }
    else if (!block.kept().next.is_null())
        state["next"] = block.kept().next;
    for (const auto& [key, value] : block.kept().members.items())
        if (key != "data" && key != "icons")
            state[key] = value;
    return state;
}

LoadReport loadWorkspace(Workspace& workspace, const Json& state)
{
    LoadReport report;
    g_report = &report;
    workspace.clear();
    if (!state.is_object())
    {
        g_report = nullptr;
        report.problems.push_back("the workspace is not a JSON object");
        return report;
    }
    // Blockly's order: variables, procedures, blocks, workspace comments.
    if (state.contains("variables") && state["variables"].is_array())
        for (const Json& v : state["variables"])
        {
            if (!v.is_object())
                continue;
            Variable variable;
            variable.name = v.contains("name") ? jsString(v["name"]) : std::string();
            variable.id = v.contains("id") ? jsString(v["id"]) : workspace.newId();
            variable.type = v.contains("type") && !v["type"].is_null() ? jsString(v["type"]) : std::string();
            if (!workspace.variables().byId(variable.id))
                workspace.variables().add(std::move(variable));
        }
    if (state.contains("blocks") && state["blocks"].is_object())
    {
        const Json& blocks = state["blocks"];
        for (const Json& block : blocks.value("blocks", Json::array()))
            if (block.is_object())
                loadBlockState(workspace, block, nullptr, false);
        for (const auto& [key, value] : blocks.items())
            if (key != "languageVersion" && key != "blocks")
                workspace.unknownMembers()["blocks"][key] = value;
    }
    if (state.contains("workspaceComments") && state["workspaceComments"].is_array())
        for (const Json& c : state["workspaceComments"])
        {
            if (!c.is_object())
                continue;
            WorkspaceComment comment;
            comment.id = c.contains("id") ? jsString(c["id"]) : workspace.newId();
            comment.text = c.contains("text") ? jsString(c["text"]) : std::string();
            comment.position = {numberOr(c.value("x", Json()), 0), numberOr(c.value("y", Json()), 0)};
            comment.width = numberOr(c.value("width", Json()), 120);
            comment.height = numberOr(c.value("height", Json()), 100);
            comment.collapsed = c.value("collapsed", Json(false)) == true;
            comment.editable = c.value("editable", Json(true)) != false;
            comment.movable = c.value("movable", Json(true)) != false;
            comment.deletable = c.value("deletable", Json(true)) != false;
            workspace.comments().push_back(std::move(comment));
        }
    for (const auto& [key, value] : state.items())
        if (key != "variables" && key != "blocks" && key != "workspaceComments")
            workspace.unknownMembers()[key] = value;
    g_report = nullptr;
    return report;
}

Json saveWorkspace(const Workspace& workspace)
{
    Json state = Json::object();
    if (!workspace.comments().empty())
    {
        Json comments = Json::array();
        for (const WorkspaceComment& c : workspace.comments())
        {
            Json comment = Json::object();
            comment["height"] = jsonNumber(c.height);
            comment["width"] = jsonNumber(c.width);
            comment["id"] = c.id;
            comment["x"] = jsonNumber(c.position.x);
            comment["y"] = jsonNumber(c.position.y);
            if (!c.text.empty())
                comment["text"] = c.text;
            if (c.collapsed)
                comment["collapsed"] = true;
            if (!c.editable)
                comment["editable"] = false;
            if (!c.movable)
                comment["movable"] = false;
            if (!c.deletable)
                comment["deletable"] = false;
            comments.push_back(std::move(comment));
        }
        state["workspaceComments"] = std::move(comments);
    }
    if (!workspace.topBlocks().empty())
    {
        Json blocks = Json::array();
        for (const Block* block : workspace.topBlocks())
            if (!block->isInsertionMarker())
                blocks.push_back(saveBlockState(*block, true, false, true));
        Json section = Json{{"languageVersion", 0}, {"blocks", std::move(blocks)}};
        if (workspace.unknownMembers().contains("blocks"))
            for (const auto& [key, value] : workspace.unknownMembers()["blocks"].items())
                section[key] = value;
        state["blocks"] = std::move(section);
    }
    if (!workspace.variables().empty())
    {
        Json variables = Json::array();
        for (const Variable* v : workspace.variables().all())
        {
            Json variable = Json{{"name", v->name}, {"id", v->id}};
            if (!v->type.empty())
                variable["type"] = v->type;
            variables.push_back(std::move(variable));
        }
        state["variables"] = std::move(variables);
    }
    for (const auto& [key, value] : workspace.unknownMembers().items())
        if (key != "blocks")
            state[key] = value;
    return state;
}

// ── Migration (src/blocks/migrate.ts) ────────────────────────────────────────────────────────

namespace
{

Json migrateBlock(const Json& b, const std::function<std::string(const std::string&)>& remoteKind)
{
    if (!b.is_object())
        return b;
    Json out = b;
    const std::string type = out.contains("type") && out["type"].is_string() ? out["type"].get<std::string>() : std::string();
    if (type == "remote_get")
    {
        // The untyped remote reporter was split per value kind.
        std::string kind;
        if (out.contains("fields") && out["fields"].contains("NAME") && out["fields"]["NAME"].is_string() && remoteKind)
            kind = remoteKind(out["fields"]["NAME"].get<std::string>());
        out["type"] = kind == "bool" ? "remote_get_bool" : kind == "text" ? "remote_get_text" : "remote_get_number";
    }
    else if (type == "hub_led_color" && out.contains("fields") && out["fields"].contains("COLOR") && out["fields"]["COLOR"].is_string())
    {
        // The colour dropdown became a value input with a colour shadow.
        const std::string colour = out["fields"]["COLOR"].get<std::string>();
        Json fields = out["fields"];
        fields.erase("COLOR");
        if (fields.empty())
            out.erase("fields");
        else
            out["fields"] = fields;
        Json inputs = out.value("inputs", Json::object());
        inputs["COLOR"] = Json{{"shadow", Json{{"type", "color_literal"}, {"fields", Json{{"COLOR", colour}}}}}};
        out["inputs"] = inputs;
    }
    if (out.contains("type") && out["type"].is_string() && out["type"].get<std::string>().starts_with("neopixel_"))
    {
        // Strips got names; old projects had one, "leds".
        if (!out.contains("fields") || !out["fields"].contains("STRIP"))
        {
            Json fields = out.value("fields", Json::object());
            fields["STRIP"] = Json{{"name", "leds"}, {"type", "NeoPixel"}};
            out["fields"] = fields;
        }
    }
    if (out.contains("inputs") && out["inputs"].is_object())
        for (auto& [name, connection] : out["inputs"].items())
        {
            if (connection.contains("block"))
                connection["block"] = migrateBlock(connection["block"], remoteKind);
            if (connection.contains("shadow"))
                connection["shadow"] = migrateBlock(connection["shadow"], remoteKind);
        }
    if (out.contains("next") && out["next"].is_object())
    {
        if (out["next"].contains("block"))
            out["next"]["block"] = migrateBlock(out["next"]["block"], remoteKind);
        if (out["next"].contains("shadow"))
            out["next"]["shadow"] = migrateBlock(out["next"]["shadow"], remoteKind);
    }
    return out;
}

} // namespace

Json migrateWorkspaceState(const Json& state, const std::function<std::string(const std::string&)>& remoteKind)
{
    if (!state.is_object() || !state.contains("blocks") || !state["blocks"].is_object() || !state["blocks"].contains("blocks") ||
        !state["blocks"]["blocks"].is_array())
        return state;
    Json out = state;
    for (Json& block : out["blocks"]["blocks"])
        block = migrateBlock(block, remoteKind);
    return out;
}

} // namespace b2op::blocks
