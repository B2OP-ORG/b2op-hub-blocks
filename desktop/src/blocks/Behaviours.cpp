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

/// JavaScript's parseInt(text, 10) || 0.
int parseIntOrZero(const std::optional<std::string>& text)
{
    if (!text)
        return 0;
    const char* begin = text->c_str();
    while (*begin == ' ' || *begin == '\t' || *begin == '\n')
        ++begin;
    return std::atoi(begin);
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

// ── controls_if ──────────────────────────────────────────────────────────────────────────────

void ifUpdateShape(Block& b)
{
    if (b.input("ELSE"))
        b.removeInput("ELSE");
    for (int i = 1; b.input("IF" + std::to_string(i)); ++i)
    {
        b.removeInput("IF" + std::to_string(i));
        b.removeInput("DO" + std::to_string(i));
    }
    const int elseifs = b.state().value("elseifCount", 0);
    for (int i = 1; i <= elseifs; ++i)
    {
        appendValue(b, "IF" + std::to_string(i), checkOf("Boolean")).appendLabel(msg(b, "CONTROLS_IF_MSG_ELSEIF"));
        b.appendInput(InputType::Statement, "DO" + std::to_string(i)).appendLabel(msg(b, "CONTROLS_IF_MSG_THEN"));
    }
    if (b.state().value("elseCount", 0))
        b.appendInput(InputType::Statement, "ELSE").appendLabel(msg(b, "CONTROLS_IF_MSG_ELSE"));
}

// ── text_join, lists_create_with ─────────────────────────────────────────────────────────────

void itemsUpdateShape(Block& b)
{
    const int count = b.state().value("itemCount", 0);
    const bool text = b.type() == "text_join";
    if (count && b.input("EMPTY"))
        b.removeInput("EMPTY");
    else if (!count && !b.input("EMPTY"))
    {
        Input& empty = b.appendInput(InputType::Dummy, "EMPTY");
        if (text)
        {
            // Blockly's two quote pictures (newQuote_).
            for (const char* quote : {"\u201c", "\u201d"})
                empty.appendField(Field::image(quote, 12, 13));
        }
        else
            empty.appendLabel(msg(b, "LISTS_CREATE_EMPTY_TITLE"));
    }
    for (int i = 0; i < count; ++i)
    {
        const std::string name = "ADD" + std::to_string(i);
        if (b.input(name))
            continue;
        Input& input = appendValue(b, name).setAlign(Align::Right);
        if (i == 0)
            input.appendLabel(msg(b, text ? "TEXT_JOIN_TITLE_CREATEWITH" : "LISTS_CREATE_WITH_INPUT_WITH"));
    }
    for (int i = count; b.input("ADD" + std::to_string(i)); ++i)
        b.removeInput("ADD" + std::to_string(i));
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

void defUpdateParams(Block& b)
{
    const std::vector<std::string> args = stringsOf(b.state()["arguments"]);
    std::string text;
    if (!args.empty())
    {
        text = msg(b, "PROCEDURES_BEFORE_PARAMS") + " ";
        for (std::size_t i = 0; i < args.size(); ++i)
            text += (i ? ", " : "") + args[i];
    }
    setLabel(b, "PARAMS", text);
}

void defSetStatements(Block& b, bool hasStatements)
{
    if (b.state().value("hasStatements", false) == hasStatements && b.state().contains("hasStatements"))
        return;
    if (hasStatements)
    {
        b.appendInput(InputType::Statement, "STACK").appendLabel(msg(b, "PROCEDURES_DEFNORETURN_DO"));
        if (b.input("RETURN"))
            b.moveInputBefore("STACK", "RETURN");
    }
    else
        b.removeInput("STACK", true);
    b.state()["hasStatements"] = hasStatements;
}

void callSetParameters(Block& b, const std::vector<std::string>& names);

/// Blockly's Procedures.mutateCallers(): calls of this definition take its parameters.
void mutateCallers(Block& def)
{
    const std::string name = def.fieldValue("NAME");
    const std::vector<std::string> args = stringsOf(def.state()["arguments"]);
    std::vector<Block*> calls;
    for (Block* top : def.workspace().topBlocks())
        top->forEachDescendant([&](Block& b) {
            if (isCall(b) && sameName(b.fieldValue("NAME"), name))
                calls.push_back(&b);
        });
    for (Block* call : calls)
        callSetParameters(*call, args);
}

void defLoadParams(Block& b, const std::vector<std::pair<std::string, std::string>>& params, bool hasStatements)
{
    Json names = Json::array();
    Json ids = Json::array();
    for (const auto& [id, name] : params)
    {
        const Variable& variable = b.workspace().getOrCreateVariable(id, name, "");
        names.push_back(variable.name);
        ids.push_back(variable.id);
    }
    b.state()["arguments"] = names;
    b.state()["argumentIds"] = ids;
    defUpdateParams(b);
    mutateCallers(b);
    defSetStatements(b, hasStatements);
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
        b.state()["elseifCount"] = 0;
        b.state()["elseCount"] = 0;
    }
    else if (type == "text_join")
        b.state()["itemCount"] = 2;
    else if (type == "lists_create_with")
        b.state()["itemCount"] = 3;
    else if (type == "text_charAt")
        b.state()["isAt"] = true;
    else if (isDefinition(b))
    {
        b.state()["arguments"] = Json::array();
        b.state()["argumentIds"] = Json::array();
        b.state()["hasStatements"] = true;
        // Not through the validator: Blockly gives the first name in the constructor.
        if (b.field("NAME"))
            b.setFieldText("NAME", b.workspace().legalProcedureName("", &b));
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
    {
        if (xml)
        {
            b.state()["elseifCount"] = parseIntOrZero(xml->attribute("elseif"));
            b.state()["elseCount"] = parseIntOrZero(xml->attribute("else"));
        }
        else
        {
            b.state()["elseifCount"] = object.value("elseIfCount", 0);
            b.state()["elseCount"] = object.value("hasElse", false) ? 1 : 0;
        }
        ifUpdateShape(b);
    }
    else if (type == "text_join" || type == "lists_create_with")
    {
        if (xml)
            b.state()["itemCount"] = parseIntOrZero(xml->attribute("items"));
        else
            b.state()["itemCount"] = object.value("itemCount", 0);
        itemsUpdateShape(b);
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
        std::vector<std::pair<std::string, std::string>> params;
        bool hasStatements = true;
        if (xml)
        {
            for (const auto& arg : xml->args)
            {
                std::string name, id;
                for (const auto& [key, value] : arg)
                {
                    if (key == "name")
                        name = value;
                    else if ((key == "varid" || key == "varId") && id.empty())
                        id = value;
                }
                params.emplace_back(id, name);
            }
            hasStatements = xml->attribute("statements") != "false";
        }
        else if (state.is_object())
        {
            for (const Json& param : object.value("params", Json::array()))
                params.emplace_back(param.value("id", ""), param.value("name", ""));
            hasStatements = !(object.contains("hasStatements") && object["hasStatements"] == false);
        }
        defLoadParams(b, params, hasStatements);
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
        const int elseifs = s.value("elseifCount", 0);
        const int elses = s.value("elseCount", 0);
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
        const Json& names = s["arguments"];
        const bool hasStatements = s.value("hasStatements", true);
        if (names.empty() && hasStatements)
            return nullptr;
        Json out = Json::object();
        if (!names.empty())
        {
            Json params = Json::array();
            const Json& ids = s["argumentIds"];
            for (std::size_t i = 0; i < names.size(); ++i)
            {
                // Names come from the variables: they follow renames.
                const std::string id = i < ids.size() ? ids[i].get<std::string>() : std::string();
                const Variable* variable = b.workspace().variables().byId(id);
                params.push_back(Json{{"name", variable ? variable->name : names[i].get<std::string>()}, {"id", id}});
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
    return value;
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
    case FieldKind::SceneRef:
        if (field.value().empty())
            return i18n::tr("blockFields.none");
        return field.value();
    case FieldKind::HubName:
        if (field.value().empty())
            return i18n::tr("blockFields.everyHub");
        return field.value();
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
