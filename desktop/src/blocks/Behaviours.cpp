// Ports Blockly 12's blocks/*.ts (logic, lists, math, text, procedures): Copyright 2012 Google LLC,
// Apache-2.0 (see third_party/licenses/Blockly.txt).

#include "Behaviours.h"

#include "blocks/JsValue.h"

#include "base/Strings.h"
#include "i18n/Translations.h"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <map>

namespace b2op::blocks::behaviour
{

namespace
{

// ── Small helpers in Blockly's terms ─────────────────────────────────────────────────────────

const std::string& msg(const Block& block, std::string_view key)
{
    return block.workspace().library().message(key);
}

/// Sets the text of a label field (block types set their own labels without checks).
void setLabel(Block& block, std::string_view name, const std::string& text)
{
    block.setFieldText(name, text);
}

Input& appendValue(Block& block, const std::string& name, Check check = std::nullopt)
{
    Input& input = block.appendInput(InputType::Value, name);
    input.setCheck(std::move(check));
    return input;
}

Check checkOf(std::string_view type)
{
    return std::vector<std::string>{std::string(type)};
}

bool isAtValue(const std::string& where)
{
    return where == "FROM_START" || where == "FROM_END";
}

bool hasValueInput(const Block& block, std::string_view name)
{
    const Input* input = block.input(name);
    return input && input->type() == InputType::Value;
}

std::string boolText(bool value)
{
    return value ? "true" : "false";
}

// ── Plus and minus buttons (@blockly/block-plus-minus and src/blocks/plusMinus.ts) ─────────

std::string n(int i)
{
    return std::to_string(i);
}

/// A plus or minus picture as the plugin makes them (15×15 plus Blockly's padding).
std::unique_ptr<Field> button(const char* kind, std::string name = {})
{
    return Field::image(kind, 15, 16, std::move(name));
}

// controls_if: our mutator over the plugin's, with a button for "else".

void ifSetElse(Block& b, bool on)
{
    b.state()["hasElse"] = on;
    if (on)
    {
        b.removeInput("ELSE_ADD", true);
        if (!b.input("ELSE"))
            b.appendInput(InputType::Statement, "ELSE").appendLabel(msg(b, "CONTROLS_IF_MSG_ELSE")).appendField(button("minus", "MINUS_ELSE"));
    }
    else
    {
        b.removeInput("ELSE", true);
        if (!b.input("ELSE_ADD"))
        {
            Input& add = b.appendInput(InputType::Dummy, "ELSE_ADD");
            add.appendField(button("plus", "PLUS_ELSE"));
            add.appendLabel(msg(b, "CONTROLS_IF_MSG_ELSE"));
        }
    }
}

void ifAddElseIf(Block& b)
{
    const int count = b.state().value("elseIfCount", 0) + 1;
    b.state()["elseIfCount"] = count;
    appendValue(b, "IF" + n(count), checkOf("Boolean")).appendLabel(msg(b, "CONTROLS_IF_MSG_ELSEIF")).appendField(button("minus", "MINUS" + n(count)));
    b.appendInput(InputType::Statement, "DO" + n(count)).appendLabel(msg(b, "CONTROLS_IF_MSG_THEN"));
    for (const char* name : {"ELSE", "ELSE_ADD"})
        if (b.input(name))
            b.moveInputBefore(name, std::nullopt);
}

/// The plugin's removeElseIf_: the blocks of later branches move up one branch.
void ifRemoveElseIf(Block& b, std::optional<int> index = std::nullopt)
{
    const int count = b.state().value("elseIfCount", 0);
    if (count == 0)
        return;
    Workspace& ws = b.workspace();
    if (index && *index != count)
    {
        const std::size_t first = static_cast<std::size_t>(*index) * 2;
        for (std::size_t k : {first, first + 1})
            if (k < b.inputs().size())
                if (Connection* c = b.inputs()[k]->connection(); c && c->target() && !c->target()->isShadow())
                    ws.disconnect(*c->target());
        for (std::size_t i = first + 2; i < b.inputs().size(); ++i)
        {
            Input& input = *b.inputs()[i];
            if (input.name() == "ELSE" || input.name() == "ELSE_ADD")
                break;
            Block* child = input.connection() ? input.connection()->target() : nullptr;
            if (!child || child->isShadow())
                continue;
            ws.disconnect(*child);
            if (Connection* to = b.inputs()[i - 2]->connection())
                ws.connect(*to, *child);
        }
    }
    b.removeInput("IF" + n(count));
    b.removeInput("DO" + n(count));
    b.state()["elseIfCount"] = count - 1;
}

void ifUpdateShape(Block& b, int elseIfs, bool hasElse)
{
    ifSetElse(b, hasElse);
    while (b.state().value("elseIfCount", 0) < elseIfs)
        ifAddElseIf(b);
    while (b.state().value("elseIfCount", 0) > elseIfs)
        ifRemoveElseIf(b);
}

// text_join, lists_create_with (the plugin's).

Input* itemsTop(Block& b)
{
    for (const auto& input : b.inputs())
        for (const auto& field : input->fields())
            if (field->name() == "PLUS")
                return input.get();
    return nullptr;
}

void itemsAdd(Block& b)
{
    const int count = b.state().value("itemCount", 0);
    const bool text = b.type() == "text_join";
    if (count == 0)
    {
        b.removeInput("EMPTY", true);
        Input& top = appendValue(b, "ADD0");
        top.appendField(button("plus", "PLUS"));
        top.appendLabel(msg(b, text ? "TEXT_JOIN_TITLE_CREATEWITH" : "LISTS_CREATE_WITH_INPUT_WITH"));
    }
    else
        appendValue(b, "ADD" + n(count));
    b.state()["itemCount"] = count + 1;
}

void itemsRemove(Block& b)
{
    const int count = b.state().value("itemCount", 0) - 1;
    b.state()["itemCount"] = count;
    b.removeInput("ADD" + n(count));
    if (count == 0)
    {
        Input& empty = b.appendInput(InputType::Dummy, "EMPTY");
        empty.appendField(button("plus", "PLUS"));
        if (b.type() == "text_join")
        {
            // Blockly's quote pictures (newQuote_).
            for (const char* quote : {"“", "”"})
                empty.appendField(Field::image(quote, 12, 13));
        }
        else
            empty.appendLabel(msg(b, "LISTS_CREATE_EMPTY_TITLE"));
    }
}

void itemsUpdateMinus(Block& b)
{
    const int count = b.state().value("itemCount", 0);
    Input* top = itemsTop(b);
    if (!top)
        return;
    if (!b.field("MINUS") && count > 0)
        top->insertField(1, button("minus", "MINUS"));
    else if (b.field("MINUS") && count < 1)
        top->removeField("MINUS");
}

void itemsUpdateShape(Block& b, int target)
{
    while (b.state().value("itemCount", 0) < target)
        itemsAdd(b);
    while (b.state().value("itemCount", 0) > target)
        itemsRemove(b);
    itemsUpdateMinus(b);
}

// ── lists_getIndex, lists_setIndex, lists_getSublist, text_charAt, text_getSubstring ─────────

void getIndexUpdateStatement(Block& b, bool statement)
{
    const bool old = b.output() == nullptr;
    if (statement == old)
        return;
    // unplug(true): the blocks below close the gap.
    if (b.parent())
    {
        Block* below = b.nextBlock();
        Connection* up = b.parentConnection();
        b.workspace().disconnect(b);
        if (below)
        {
            b.workspace().disconnect(*below);
            if (up && below->previous())
                b.workspace().connect(*up, *below);
        }
    }
    if (statement)
    {
        b.setOutput(false);
        b.setPrevious(true);
        b.setNext(true);
    }
    else
    {
        b.setPrevious(false);
        b.setNext(false);
        b.setOutput(true);
    }
}

void appendAt(Block& b, const std::string& at, const std::string& ordinal, bool isAt)
{
    if (isAt)
    {
        appendValue(b, at, checkOf("Number"));
        if (!msg(b, "ORDINAL_NUMBER_SUFFIX").empty())
            b.appendInput(InputType::Dummy, ordinal).appendLabel(msg(b, "ORDINAL_NUMBER_SUFFIX"));
    }
    else
        b.appendInput(InputType::Dummy, at);
}

void getIndexUpdateAt(Block& b, bool isAt)
{
    b.removeInput("AT");
    b.removeInput("ORDINAL", true);
    appendAt(b, "AT", "ORDINAL", isAt);
    if (!msg(b, "LISTS_GET_INDEX_TAIL").empty())
        b.moveInputBefore("TAIL", std::nullopt);
}

void setIndexUpdateAt(Block& b, bool isAt)
{
    b.removeInput("AT");
    b.removeInput("ORDINAL", true);
    appendAt(b, "AT", "ORDINAL", isAt);
    b.moveInputBefore("AT", "TO");
    if (b.input("ORDINAL"))
        b.moveInputBefore("ORDINAL", "TO");
}

void sublistUpdateAt(Block& b, int n, bool isAt)
{
    const std::string at = "AT" + std::to_string(n);
    const std::string ordinal = "ORDINAL" + std::to_string(n);
    b.removeInput(at);
    b.removeInput(ordinal, true);
    appendAt(b, at, ordinal, isAt);
    if (n == 1)
    {
        b.moveInputBefore("AT1", "WHERE2_INPUT");
        if (b.input("ORDINAL1"))
            b.moveInputBefore("ORDINAL1", "WHERE2_INPUT");
    }
    if (!msg(b, "LISTS_GET_SUBLIST_TAIL").empty())
        b.moveInputBefore("TAIL", std::nullopt);
}

void charAtUpdateAt(Block& b, bool isAt)
{
    b.removeInput("AT", true);
    b.removeInput("ORDINAL", true);
    if (isAt)
        appendAt(b, "AT", "ORDINAL", true);
    if (!msg(b, "TEXT_CHARAT_TAIL").empty())
    {
        b.removeInput("TAIL", true);
        b.appendInput(InputType::Dummy, "TAIL").appendLabel(msg(b, "TEXT_CHARAT_TAIL"));
    }
    b.state()["isAt"] = isAt;
}

void substringUpdateAt(Block& b, int n, bool isAt)
{
    const std::string at = "AT" + std::to_string(n);
    const std::string ordinal = "ORDINAL" + std::to_string(n);
    b.removeInput(at);
    b.removeInput(ordinal, true);
    appendAt(b, at, ordinal, isAt);
    if (n == 2 && !msg(b, "TEXT_GET_SUBSTRING_TAIL").empty())
    {
        b.removeInput("TAIL", true);
        b.appendInput(InputType::Dummy, "TAIL").appendLabel(msg(b, "TEXT_GET_SUBSTRING_TAIL"));
    }
    if (n == 1)
    {
        b.moveInputBefore("AT1", "WHERE2_INPUT");
        if (b.input("ORDINAL1"))
            b.moveInputBefore("ORDINAL1", "WHERE2_INPUT");
    }
}

// ── lists_split, math, text_prompt ───────────────────────────────────────────────────────────

void splitUpdateType(Block& b, const std::string& mode)
{
    if (b.fieldValue("MODE") != mode)
    {
        Input* input = b.input("INPUT");
        if (input && input->connection())
        {
            Connection& connection = *input->connection();
            b.workspace().setShadowState(connection, nullptr);
            if (Block* child = connection.target())
            {
                if (child->isShadow())
                    b.workspace().deleteBlock(*child);
                else
                    b.workspace().disconnect(*child);
            }
        }
    }
    if (mode == "SPLIT")
    {
        b.output()->setCheck(checkOf("Array"));
        b.input("INPUT")->setCheck(checkOf("String"));
    }
    else
    {
        b.output()->setCheck(checkOf("String"));
        b.input("INPUT")->setCheck(checkOf("Array"));
    }
}

void divisibleUpdateShape(Block& b, bool divisor)
{
    const bool exists = b.input("DIVISOR") != nullptr;
    if (divisor && !exists)
        appendValue(b, "DIVISOR", checkOf("Number"));
    else if (!divisor && exists)
        b.removeInput("DIVISOR");
}

void onListUpdateType(Block& b, const std::string& op)
{
    b.output()->setCheck(checkOf(op == "MODE" ? "Array" : "Number"));
}

void promptUpdateType(Block& b, const std::string& type)
{
    b.output()->setCheck(checkOf(type == "NUMBER" ? "Number" : "String"));
}

// ── Procedures ───────────────────────────────────────────────────────────────────────────────

bool isDefinition(const Block& b)
{
    return b.type() == "procedures_defnoreturn" || b.type() == "procedures_defreturn";
}

bool isCall(const Block& b)
{
    return b.type() == "procedures_callnoreturn" || b.type() == "procedures_callreturn";
}

std::vector<std::string> stringsOf(const Json& value)
{
    std::vector<std::string> out;
    if (value.is_array())
        for (const Json& v : value)
            out.push_back(v.is_string() ? v.get<std::string>() : jsString(v));
    return out;
}

// Definitions (the plugin's procedure_def_mutator): each parameter is a row named by its
// argId, with a minus, "variable:" and a text field (named by the argId too).

void callSetParameters(Block& b, const std::vector<std::string>& names);

/// Names of a definition's parameters, from their variables.
std::vector<std::string> defArgNames(const Block& b)
{
    std::vector<std::string> out;
    for (const Json& arg : b.state()["args"])
    {
        const Variable* v = b.workspace().variables().byId(arg.value("varId", ""));
        out.push_back(v ? v->name : std::string());
    }
    return out;
}

/// Blockly's Procedures.mutateCallers(): calls of this definition take its parameters.
void mutateCallers(Block& def)
{
    const std::string name = def.fieldValue("NAME");
    const std::vector<std::string> args = defArgNames(def);
    std::vector<Block*> calls;
    for (Block* top : def.workspace().topBlocks())
        top->forEachDescendant([&](Block& b) {
            if (isCall(b) && sameName(b.fieldValue("NAME"), name))
                calls.push_back(&b);
        });
    for (Block* call : calls)
        callSetParameters(*call, args);
}

/// Blockly's Variables.generateUniqueNameFromOptions().
std::string uniqueNameFrom(char start, const std::vector<std::string>& used)
{
    static constexpr std::string_view letters = "ijkmnopqrstuvwxyzabcdefgh";
    if (used.empty())
        return std::string(1, start);
    std::size_t index = letters.find(start);
    std::string suffix;
    std::string name(1, start);
    for (bool inUse = true; inUse;)
    {
        inUse = false;
        for (const std::string& u : used)
        {
            if (sameName(u, name))
            {
                if (++index == letters.size())
                {
                    index = 0;
                    suffix = std::to_string((suffix.empty() ? 0 : std::stoi(suffix)) + 1);
                }
                name = std::string(1, letters[index]) + suffix;
                inUse = true;
                break;
            }
        }
    }
    return name;
}

void defAddArg(Block& b, std::optional<std::string> name = std::nullopt, std::string varId = {}, std::string argId = {})
{
    Json& args = b.state()["args"];
    if (args.empty())
        if (Input* top = b.input("TOP"))
            top->appendField(Field::label("WITH", msg(b, "PROCEDURES_BEFORE_PARAMS")));
    if (!name || name->empty())
        name = uniqueNameFrom('x', defArgNames(b));
    const Variable& variable = b.workspace().getOrCreateVariable(varId, *name, "");
    if (argId.empty())
        argId = b.workspace().newId();
    Input& row = b.appendInput(InputType::Dummy, argId);
    row.setAlign(Align::Right);
    row.appendField(button("minus"));
    row.appendLabel(msg(b, "PROCEDURE_VARIABLE"));
    row.appendField(Field::text(argId, *name));
    b.moveInputBefore(argId, b.input("STACK") ? std::string_view("STACK") : std::string_view("RETURN"));
    args.push_back(Json{{"varId", variable.id}, {"argId", argId}});
}

void defRemoveArg(Block& b, const std::string& argId)
{
    if (!b.removeInput(argId, true))
        return;
    Json& args = b.state()["args"];
    if (args.size() == 1)
        if (Input* top = b.input("TOP"))
            top->removeField("WITH");
    Json kept = Json::array();
    for (const Json& arg : args)
        if (arg.value("argId", "") != argId)
            kept.push_back(arg);
    args = kept;
}

void defUpdateShape(Block& b, const std::vector<std::tuple<std::string, std::string, std::string>>& params)
{
    const Json old = b.state()["args"];
    for (auto it = old.rbegin(); it != old.rend(); ++it)
        defRemoveArg(b, it->value("argId", ""));
    b.state()["args"] = Json::array();
    for (const auto& [name, varId, argId] : params)
        defAddArg(b, name, varId, argId);
    mutateCallers(b);
}

/// The plugin's validator of a parameter's name field (without the clean-up after editing).
std::optional<Json> defArgValidate(Block& b, const Field& field, const Json& value)
{
    std::string name;
    bool space = false;
    for (char c : jsString(value))
    {
        const bool white = c == ' ' || c == '\t' || c == '\n' || c == '\r';
        if (white)
            space = true;
        else
        {
            if (space && !name.empty())
                name += ' ';
            space = false;
            name += c;
        }
    }
    Json& args = b.state()["args"];
    Json* datum = nullptr;
    for (Json& arg : args)
        if (arg.value("argId", "") == field.name())
            datum = &arg;
    if (!datum)
        return std::nullopt;
    for (const Json& arg : args)
    {
        if (arg.value("argId", "") == field.name())
            continue;
        const Variable* other = b.workspace().variables().byId(arg.value("varId", ""));
        if (other && sameName(other->name, name))
            name.clear();
    }
    if (name.empty())
    {
        mutateCallers(b);
        return std::nullopt;
    }
    const Variable* model = b.workspace().variables().byName(name, "");
    if (!model)
        model = &b.workspace().getOrCreateVariable({}, name, "");
    else if (model->name != name)
        b.workspace().renameVariable(model->id, name);
    (*datum)["varId"] = model->id;
    // mutateCallers() reads the field: let the new value count already.
    b.setFieldText(field.name(), name);
    mutateCallers(b);
    return name;
}

void callUpdateShape(Block& b)
{
    const std::vector<std::string> args = stringsOf(b.state()["arguments"]);
    for (std::size_t i = 0; i < args.size(); ++i)
    {
        const std::string fieldName = "ARGNAME" + std::to_string(i);
        if (b.field(fieldName))
            setLabel(b, fieldName, args[i]);
        else
        {
            Input& input = appendValue(b, "ARG" + std::to_string(i)).setAlign(Align::Right);
            input.appendField(Field::label(fieldName, args[i]));
        }
    }
    for (std::size_t i = args.size(); b.input("ARG" + std::to_string(i)); ++i)
        b.removeInput("ARG" + std::to_string(i));
    if (Input* top = b.input("TOPROW"))
    {
        if (!args.empty())
        {
            if (!b.field("WITH"))
            {
                top->appendField(Field::label("WITH", msg(b, "PROCEDURES_CALL_BEFORE_PARAMS")));
            }
        }
        else if (b.field("WITH"))
            top->removeField("WITH");
    }
}

void callSetParameters(Block& b, const std::vector<std::string>& names)
{
    if (stringsOf(b.state()["arguments"]) == names)
        return;
    for (const std::string& name : names)
        b.workspace().getOrCreateVariable({}, name, "");
    b.state()["arguments"] = names;
    callUpdateShape(b);
}

void callRename(Block& b, const std::string& oldName, const std::string& newName)
{
    if (sameName(oldName, b.fieldValue("NAME")))
        setLabel(b, "NAME", newName);
}

std::optional<Json> renameProcedure(Block& b, const Field& field, const Json& value)
{
    std::string name(base::trim(jsString(value)));
    const std::string legal = b.workspace().legalProcedureName(name, &b);
    const std::string old = field.value();
    if (old != name && old != legal)
    {
        std::vector<Block*> calls;
        for (Block* top : b.workspace().topBlocks())
            top->forEachDescendant([&](Block& other) {
                if (isCall(other))
                    calls.push_back(&other);
            });
        for (Block* call : calls)
            callRename(*call, old, legal);
    }
    return legal;
}

// ── Table ────────────────────────────────────────────────────────────────────────────────────

const std::vector<std::string_view>& typesWithExtraState()
{
    static const std::vector<std::string_view> types = {
        "controls_if", "text_join", "lists_create_with", "lists_getIndex", "lists_setIndex", "lists_getSublist",
        "lists_split", "math_number_property", "math_on_list", "text_charAt", "text_getSubstring", "text_prompt",
        "text_prompt_ext", "procedures_defnoreturn", "procedures_defreturn", "procedures_callnoreturn",
        "procedures_callreturn", "procedures_ifreturn",
    };
    return types;
}

} // namespace

// ── XML ──────────────────────────────────────────────────────────────────────────────────────

std::optional<std::string> XmlMutation::attribute(std::string_view name) const
{
    for (const auto& [key, value] : attributes)
        if (key == name)
            return value;
    return std::nullopt;
}

namespace
{

std::string unescapeXml(std::string_view text)
{
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] != '&')
        {
            out += text[i];
            continue;
        }
        const std::size_t end = text.find(';', i);
        if (end == std::string_view::npos)
        {
            out += text[i];
            continue;
        }
        const std::string_view entity = text.substr(i + 1, end - i - 1);
        if (entity == "amp")
            out += '&';
        else if (entity == "lt")
            out += '<';
        else if (entity == "gt")
            out += '>';
        else if (entity == "quot")
            out += '"';
        else if (entity == "apos")
            out += '\'';
        else
        {
            out += text.substr(i, end - i + 1);
        }
        i = end;
    }
    return out;
}

/// Attributes of the tag starting at `pos` (after the name); moves `pos` past the tag.
std::vector<std::pair<std::string, std::string>> readAttributes(std::string_view xml, std::size_t& pos, bool& selfClosing)
{
    std::vector<std::pair<std::string, std::string>> out;
    selfClosing = false;
    while (pos < xml.size())
    {
        while (pos < xml.size() && std::isspace(static_cast<unsigned char>(xml[pos])))
            ++pos;
        if (pos >= xml.size())
            break;
        if (xml[pos] == '>')
        {
            ++pos;
            break;
        }
        if (xml.substr(pos, 2) == "/>")
        {
            selfClosing = true;
            pos += 2;
            break;
        }
        const std::size_t nameStart = pos;
        while (pos < xml.size() && xml[pos] != '=' && !std::isspace(static_cast<unsigned char>(xml[pos])) && xml[pos] != '>')
            ++pos;
        std::string name(xml.substr(nameStart, pos - nameStart));
        while (pos < xml.size() && std::isspace(static_cast<unsigned char>(xml[pos])))
            ++pos;
        if (pos >= xml.size() || xml[pos] != '=')
        {
            out.emplace_back(name, "");
            continue;
        }
        ++pos;
        while (pos < xml.size() && std::isspace(static_cast<unsigned char>(xml[pos])))
            ++pos;
        if (pos >= xml.size())
            break;
        const char quote = xml[pos];
        if (quote != '"' && quote != '\'')
            break;
        const std::size_t end = xml.find(quote, pos + 1);
        if (end == std::string_view::npos)
            break;
        out.emplace_back(name, unescapeXml(xml.substr(pos + 1, end - pos - 1)));
        pos = end + 1;
    }
    return out;
}

} // namespace

std::optional<XmlMutation> parseMutation(std::string_view xml)
{
    std::size_t pos = xml.find("<mutation");
    if (pos == std::string_view::npos)
        return std::nullopt;
    pos += 9;
    XmlMutation mutation;
    bool selfClosing = false;
    mutation.attributes = readAttributes(xml, pos, selfClosing);
    if (selfClosing)
        return mutation;
    while ((pos = xml.find('<', pos)) != std::string_view::npos)
    {
        if (xml.substr(pos, 2) == "</")
            break;
        std::size_t nameEnd = pos + 1;
        while (nameEnd < xml.size() && !std::isspace(static_cast<unsigned char>(xml[nameEnd])) && xml[nameEnd] != '>' && xml[nameEnd] != '/')
            ++nameEnd;
        std::string name(xml.substr(pos + 1, nameEnd - pos - 1));
        std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        pos = nameEnd;
        bool childClosing = false;
        auto attributes = readAttributes(xml, pos, childClosing);
        if (name == "arg")
            mutation.args.push_back(std::move(attributes));
    }
    return mutation;
}

std::string writeMutation(const std::vector<std::pair<std::string, std::string>>& attributes)
{
    std::string out = "<mutation";
    for (const auto& [name, value] : attributes)
    {
        out += " " + name + "=\"";
        for (char c : value)
        {
            switch (c)
            {
            case '&':
                out += "&amp;";
                break;
            case '<':
                out += "&lt;";
                break;
            case '>':
                out += "&gt;";
                break;
            case '"':
                out += "&quot;";
                break;
            default:
                out += c;
            }
        }
        out += "\"";
    }
    return out + "></mutation>";
}

// ── Entry points ─────────────────────────────────────────────────────────────────────────────

bool knowsExtraStateOf(std::string_view type)
{
    return std::ranges::find(typesWithExtraState(), type) != typesWithExtraState().end();
}

void init(Block& b)
{
    const std::string& type = b.type();
    if (type == "controls_if")
    {
        b.state()["elseIfCount"] = 0;
        b.state()["hasElse"] = false;
    }
    else if (type == "text_join")
        b.state()["itemCount"] = 2;
    else if (type == "lists_create_with")
        b.state()["itemCount"] = 3;
    else if (type == "text_charAt")
        b.state()["isAt"] = true;
    else if (isDefinition(b))
    {
        b.state()["args"] = Json::array();
        b.state()["hasStatements"] = true;
    }
    else if (isCall(b))
        b.state()["arguments"] = Json::array();
    else if (type == "procedures_ifreturn")
        b.state()["hasReturnValue"] = true;
}

bool hasExtraState(const Block& b)
{
    return knowsExtraStateOf(b.type());
}

void loadExtraState(Block& b, const Json& state)
{
    const std::string& type = b.type();
    // Types with a JSON loader (Blockly's loadExtraState) get every state through it, also
    // XML strings, whose members it then doesn't find. Only the others read XML.
    const bool jsonLoader = type == "controls_if" || type == "text_join" || type == "lists_create_with" || type == "lists_getIndex" ||
                            type == "lists_setIndex" || type == "lists_getSublist" || type == "lists_split" || isDefinition(b) || isCall(b);
    std::optional<XmlMutation> xml;
    if (state.is_string() && (!jsonLoader || type == "lists_getIndex"))
    {
        xml = parseMutation(state.get<std::string>());
        if (!xml)
            return;
    }
    const Json object = state.is_object() ? state : Json::object();

    if (type == "controls_if")
        ifUpdateShape(b, object.contains("elseIfCount") && object["elseIfCount"].is_number() ? object["elseIfCount"].get<int>() : 0,
                      object.contains("hasElse") && object["hasElse"] == true);
    else if (type == "text_join" || type == "lists_create_with")
    {
        // A missing count (an XML string) changes nothing but the minus.
        if (object.contains("itemCount") && object["itemCount"].is_number())
            itemsUpdateShape(b, object["itemCount"].get<int>());
        else
            itemsUpdateMinus(b);
    }
    else if (type == "lists_getIndex")
    {
        if (xml)
        {
            getIndexUpdateStatement(b, xml->attribute("statement") == "true");
            getIndexUpdateAt(b, xml->attribute("at") != "false");
        }
        else if (state.is_object() && object.value("isStatement", false))
            getIndexUpdateStatement(b, true);
    }
    else if (type == "lists_setIndex" || type == "lists_getSublist")
    {
        // Their loadExtraState does nothing: the fields decide.
    }
    else if (type == "lists_split")
    {
        const std::string mode = xml ? xml->attribute("mode").value_or("") : (state.is_object() ? object.value("mode", "") : "");
        splitUpdateType(b, mode);
    }
    else if (type == "math_number_property")
    {
        if (xml)
            divisibleUpdateShape(b, xml->attribute("divisor_input") == "true");
    }
    else if (type == "math_on_list")
    {
        if (xml)
            onListUpdateType(b, xml->attribute("op").value_or(""));
    }
    else if (type == "text_charAt")
    {
        if (xml)
            charAtUpdateAt(b, xml->attribute("at") != "false");
    }
    else if (type == "text_getSubstring")
    {
        if (xml)
        {
            substringUpdateAt(b, 1, xml->attribute("at1") == "true");
            substringUpdateAt(b, 2, xml->attribute("at2") == "true");
        }
    }
    else if (type == "text_prompt" || type == "text_prompt_ext")
    {
        if (xml)
            promptUpdateType(b, xml->attribute("type").value_or(""));
    }
    else if (isDefinition(b))
    {
        const bool hasStatements = !(object.contains("hasStatements") && object["hasStatements"] == false);
        b.state()["hasStatements"] = hasStatements;
        if (!hasStatements)
            b.removeInput("STACK");
        std::vector<std::tuple<std::string, std::string, std::string>> params;
        for (const Json& param : object.value("params", Json::array()))
        {
            const auto text = [&](const char* key) { return param.contains(key) && param[key].is_string() ? param[key].get<std::string>() : std::string(); };
            params.emplace_back(text("name"), text("id"), text("argId"));
        }
        defUpdateShape(b, params);
    }
    else if (isCall(b))
    {
        std::optional<std::string> name;
        std::optional<std::vector<std::string>> params;
        if (xml)
        {
            name = xml->attribute("name");
            std::vector<std::string> args;
            for (const auto& arg : xml->args)
                for (const auto& [key, value] : arg)
                    if (key == "name")
                        args.push_back(value);
            params = args;
        }
        else
        {
            if (object.contains("name") && !object["name"].is_null())
                name = jsString(object["name"]);
            if (object.contains("params") && object["params"].is_array() && !object["params"].empty())
                params = stringsOf(object["params"]);
        }
        if (name)
            callRename(b, b.fieldValue("NAME"), *name);
        if (params)
            callSetParameters(b, *params);
    }
    else if (type == "procedures_ifreturn")
    {
        if (xml)
        {
            const bool hasValue = xml->attribute("value") == "1";
            b.state()["hasReturnValue"] = hasValue;
            if (!hasValue)
            {
                b.removeInput("VALUE");
                b.appendInput(InputType::Dummy, "VALUE").appendLabel(msg(b, "PROCEDURES_DEFRETURN_RETURN"));
            }
        }
    }
}

Json saveExtraState(const Block& b)
{
    const std::string& type = b.type();
    const Json& s = b.state();
    if (type == "controls_if")
    {
        const int elseifs = s.value("elseIfCount", 0);
        const bool elses = s.value("hasElse", false);
        if (!elseifs && !elses)
            return nullptr;
        Json out = Json::object();
        if (elseifs)
            out["elseIfCount"] = elseifs;
        if (elses)
            out["hasElse"] = true;
        return out;
    }
    if (type == "text_join" || type == "lists_create_with")
        return Json{{"itemCount", s.value("itemCount", 0)}};
    if (type == "lists_getIndex")
        return b.output() ? Json(nullptr) : Json{{"isStatement", true}};
    if (type == "lists_setIndex" || type == "lists_getSublist")
        return nullptr;
    if (type == "lists_split")
        return Json{{"mode", b.fieldValue("MODE")}};
    if (type == "math_number_property")
        return writeMutation({{"divisor_input", boolText(b.fieldValue("PROPERTY") == "DIVISIBLE_BY")}});
    if (type == "math_on_list")
        return writeMutation({{"op", b.fieldValue("OP")}});
    if (type == "text_charAt")
        return writeMutation({{"at", boolText(s.value("isAt", true))}});
    if (type == "text_getSubstring")
        return writeMutation({{"at1", boolText(hasValueInput(b, "AT1"))}, {"at2", boolText(hasValueInput(b, "AT2"))}});
    if (type == "text_prompt" || type == "text_prompt_ext")
        return writeMutation({{"type", b.fieldValue("TYPE")}});
    if (isDefinition(b))
    {
        const Json& args = s["args"];
        const bool hasStatements = s.value("hasStatements", true);
        if (args.empty() && hasStatements)
            return nullptr;
        Json out = Json::object();
        if (!args.empty())
        {
            Json params = Json::array();
            for (const Json& arg : args)
            {
                const Variable* variable = b.workspace().variables().byId(arg.value("varId", ""));
                params.push_back(Json{{"name", variable ? variable->name : std::string()}, {"id", arg.value("varId", "")}, {"argId", arg.value("argId", "")}});
            }
            out["params"] = params;
        }
        if (!hasStatements)
            out["hasStatements"] = false;
        return out;
    }
    if (isCall(b))
    {
        Json out = Json::object();
        out["name"] = b.fieldValue("NAME");
        if (!s["arguments"].empty())
            out["params"] = s["arguments"];
        return out;
    }
    if (type == "procedures_ifreturn")
        return writeMutation({{"value", s.value("hasReturnValue", true) ? "1" : "0"}});
    return nullptr;
}

void updateVarName(Block& b, std::string_view variableId)
{
    // The plugin's updateVarName(): the parameter's field shows the new name; its validator
    // updates the callers.
    if (!isDefinition(b))
        return;
    const Variable* variable = b.workspace().variables().byId(variableId);
    if (!variable)
        return;
    for (const Json& arg : b.state()["args"])
        if (arg.value("varId", "") == variableId)
        {
            const std::string argId = arg.value("argId", "");
            const std::string name = variable->name;
            b.setFieldValue(argId, name);
            return;
        }
}

std::optional<Json> validate(Block& b, const Field& field, const Json& value)
{
    const std::string& type = b.type();
    const std::string& name = field.name();
    const std::string text = value.is_string() ? value.get<std::string>() : std::string();
    if (type == "lists_getIndex")
    {
        if (name == "MODE")
            getIndexUpdateStatement(b, text == "REMOVE");
        else if (name == "WHERE" && isAtValue(text) != isAtValue(field.value()))
            getIndexUpdateAt(b, isAtValue(text));
    }
    else if (type == "lists_setIndex")
    {
        if (name == "WHERE" && isAtValue(text) != isAtValue(field.value()))
            setIndexUpdateAt(b, isAtValue(text));
    }
    else if (type == "lists_getSublist" || type == "text_getSubstring")
    {
        if ((name == "WHERE1" || name == "WHERE2") && isAtValue(text) != isAtValue(field.value()))
        {
            const int n = name == "WHERE1" ? 1 : 2;
            if (type == "lists_getSublist")
                sublistUpdateAt(b, n, isAtValue(text));
            else
                substringUpdateAt(b, n, isAtValue(text));
        }
    }
    else if (type == "text_charAt")
    {
        if (name == "WHERE" && isAtValue(text) != b.state().value("isAt", true))
            charAtUpdateAt(b, isAtValue(text));
    }
    else if (type == "lists_split")
    {
        if (name == "MODE")
            splitUpdateType(b, text);
    }
    else if (type == "math_number_property")
    {
        if (name == "PROPERTY")
            divisibleUpdateShape(b, text == "DIVISIBLE_BY");
    }
    else if (type == "math_on_list")
    {
        if (name == "OP")
            onListUpdateType(b, text);
    }
    else if (type == "text_prompt" || type == "text_prompt_ext")
    {
        if (name == "TYPE")
            promptUpdateType(b, text);
    }
    else if (isDefinition(b) && name == "NAME")
        return renameProcedure(b, field, value);
    else if (isDefinition(b) && field.kind() == FieldKind::Text)
        return defArgValidate(b, field, value);
    return value;
}

bool isButton(const Block& b, const Input& input, const Field& field)
{
    if (field.kind() != FieldKind::Image || (field.value() != "plus" && field.value() != "minus"))
        return false;
    if (b.type() == "controls_if" || b.type() == "text_join" || b.type() == "lists_create_with")
        return !field.name().empty();
    // A definition: its plus, or the minus of a parameter row (named by the parameter's argId).
    return isDefinition(b) && (field.name() == "PLUS" || (field.name().empty() && b.field(input.name())));
}

bool click(Block& b, const Input& input, const Field& field)
{
    if (!isButton(b, input, field))
        return false;
    const std::string& name = field.name();
    const std::string& type = b.type();
    if (type == "controls_if")
    {
        if (name == "PLUS")
            ifAddElseIf(b);
        else if (name == "PLUS_ELSE")
            ifSetElse(b, true);
        else if (name == "MINUS_ELSE")
            ifSetElse(b, false);
        else if (name.starts_with("MINUS"))
            ifRemoveElseIf(b, std::atoi(name.c_str() + 5));
        else
            return false;
        return true;
    }
    if (type == "text_join" || type == "lists_create_with")
    {
        if (name == "PLUS")
            itemsAdd(b);
        else if (name == "MINUS")
        {
            if (b.state().value("itemCount", 0) == 0)
                return false;
            itemsRemove(b);
        }
        else
            return false;
        itemsUpdateMinus(b);
        return true;
    }
    if (isDefinition(b))
    {
        if (name == "PLUS")
            defAddArg(b);
        else if (name.empty() && field.value() == "minus" && !b.state()["args"].empty())
            defRemoveArg(b, std::string(input.name())); // a copy: the input goes
        else
            return false;
        mutateCallers(b);
        return true;
    }
    return false;
}

std::string fieldText(const Block& b, const Field& field)
{
    switch (field.kind())
    {
    case FieldKind::Pin:
    {
        const std::string& value = field.value();
        const bool adc = field.spec() && field.spec()->adc;
        std::vector<std::pair<int, std::string>> pins;
        if (b.workspace().providers().pins)
            pins = b.workspace().providers().pins(adc);
        if (pins.empty())
        {
            // Unknown board: every GPIO of an ESP32-S3, analog ones 1–20 (src/blocks/defs/pins.ts).
            for (int gpio = 0; gpio <= 48; ++gpio)
                if (!adc || (gpio >= 1 && gpio <= 20))
                    pins.emplace_back(gpio, std::string());
        }
        for (const auto& [gpio, label] : pins)
            if (std::to_string(gpio) == value)
                return "GPIO " + value + (label.empty() ? std::string() : " · " + label);
        return i18n::tr("blockFields.pinNotOnBoard", {{"pin", value}});
    }
    case FieldKind::RemoteName:
        if (field.value().empty())
            return i18n::tr("blockFields.none");
        // A name the layouts don't define says so (FieldRemoteName.getText_()).
        if (const auto& remotes = b.workspace().providers().remotes; remotes && field.spec())
            if (!remoteNameDefined(*field.spec(), field.value(), remotes()))
                return i18n::tr("blockFields.notDefined", {{"name", field.value()}});
        return field.value();
    case FieldKind::SceneRef:
        if (field.value().empty())
            return i18n::tr("blockFields.none");
        // A scene or widget the project doesn't have (or of another kind) says so; without the
        // project's scenes, none is there (as in the web app with no scenes).
        if (field.spec())
        {
            const auto& scenes = b.workspace().providers().scenes;
            if (!sceneRefProblem(b.workspace().library(), *field.spec(), field.value(), scenes ? scenes() : std::vector<SceneInfo>{}).empty())
                return i18n::tr("blockFields.notDefined", {{"name", field.value()}});
        }
        return field.value();
    case FieldKind::HubName:
    {
        if (field.value().empty())
            return i18n::tr("blockFields.everyHub");
        // The web app's FieldHubName: a name the project doesn't have says so.
        if (const auto& hubs = b.workspace().providers().hubNames)
        {
            const std::vector<std::string> names = hubs();
            if (std::ranges::find(names, field.value()) == names.end())
                return i18n::tr("blockFields.hubNotInProject", {{"name", field.value()}});
        }
        return field.value();
    }
    case FieldKind::Number:
    case FieldKind::Text:
    case FieldKind::Label:
    case FieldKind::LabelSerializable:
    case FieldKind::Image:
    default:
        return field.value();
    }
}

} // namespace b2op::blocks::behaviour
