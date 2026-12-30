#include "blocks/Library.h"

#include "blocks/ErrorKeys.h"

#include "base/Files.h"
#include "base/Strings.h"

#include <fmt/format.h>

#include <algorithm>
#include <charconv>

namespace b2op::blocks
{

namespace
{

using base::fail;
using base::Result;

/// Errors in the exported data are bugs of this program, not of the user.
std::unexpected<base::Error> badData(const std::filesystem::path& file, const std::string& detail)
{
    return fail(errors::kBlockData, fmt::format("{}: {}", base::pathToUtf8(file), detail));
}

std::string text(const Json& value, std::string_view key)
{
    const auto it = value.find(key);
    return it != value.end() && it->is_string() ? it->get<std::string>() : std::string();
}

Check checkOf(const Json& value)
{
    if (value.is_null())
        return std::nullopt;
    std::vector<std::string> types;
    if (value.is_string())
        types.push_back(value.get<std::string>());
    else if (value.is_array())
        for (const Json& t : value)
            if (t.is_string())
                types.push_back(t.get<std::string>());
    return types;
}

std::optional<ConnectionSpec> connectionOf(const Json& block, std::string_view key)
{
    const auto it = block.find(key);
    if (it == block.end() || !it->is_object())
        return std::nullopt;
    return ConnectionSpec{checkOf(it->value("check", Json()))};
}

std::optional<InputType> inputTypeOf(std::string_view name)
{
    if (name == "value")
        return InputType::Value;
    if (name == "statement")
        return InputType::Statement;
    if (name == "dummy")
        return InputType::Dummy;
    if (name == "end_row")
        return InputType::EndRow;
    return std::nullopt;
}

std::optional<FieldKind> fieldKindOf(std::string_view name)
{
    static const std::pair<std::string_view, FieldKind> kinds[] = {
        {"label", FieldKind::Label},
        {"label_serializable", FieldKind::LabelSerializable},
        {"text", FieldKind::Text},
        {"number", FieldKind::Number},
        {"dropdown", FieldKind::Dropdown},
        {"checkbox", FieldKind::Checkbox},
        {"variable", FieldKind::Variable},
        {"image", FieldKind::Image},
        {"pin", FieldKind::Pin},
        {"remote_name", FieldKind::RemoteName},
        {"scene_ref", FieldKind::SceneRef},
        {"hub_name", FieldKind::HubName},
    };
    for (const auto& [n, kind] : kinds)
        if (n == name)
            return kind;
    return std::nullopt;
}

Result<FieldSpec> fieldSpecOf(const Json& value)
{
    FieldSpec spec;
    const std::string kind = text(value, "type");
    const auto known = fieldKindOf(kind);
    if (!known)
        return fail(errors::kBlockData, "unknown kind of field \"" + kind + "\"");
    spec.kind = *known;
    if (value.contains("min"))
        spec.min = value["min"].get<double>();
    if (value.contains("max"))
        spec.max = value["max"].get<double>();
    if (value.contains("precision"))
        spec.precision = value["precision"].get<double>();
    if (value.contains("variableTypes") && value["variableTypes"].is_array())
        spec.variableTypes = value["variableTypes"].get<std::vector<std::string>>();
    spec.defaultType = text(value, "defaultType");
    spec.adc = value.value("adc", false);
    spec.role = text(value, "role");
    spec.valueKind = text(value, "valueKind");
    spec.what = text(value, "what");
    spec.kinds = text(value, "kinds");
    spec.width = value.value("width", 0.0f);
    spec.height = value.value("height", 0.0f);
    return spec;
}

Align alignOf(std::string_view name)
{
    return name == "right" ? Align::Right : name == "centre" ? Align::Centre : Align::Left;
}

Result<std::vector<RowSpec>> rowsOf(const Json& rows)
{
    std::vector<RowSpec> out;
    for (const Json& row : rows)
    {
        RowSpec spec;
        const auto type = inputTypeOf(text(row, "type"));
        if (!type)
            return fail(errors::kBlockData, "unknown input type \"" + text(row, "type") + "\"");
        spec.type = *type;
        spec.name = text(row, "name");
        spec.align = alignOf(text(row, "align"));
        for (const Json& item : row.value("items", Json::array()))
        {
            if (item.is_string())
                spec.items.push_back({RowItem::Kind::Label, item.get<std::string>()});
            else if (item.contains("field"))
                spec.items.push_back({RowItem::Kind::Field, item["field"].get<std::string>()});
            else if (item.contains("image"))
            {
                const Json& image = item["image"];
                // "plus" and "minus" pictures by name, others by their replacement text.
                const std::string src = text(image, "src");
                spec.items.push_back({RowItem::Kind::Image, src.empty() ? text(image, "alt") : src, image.value("width", 0.0f), image.value("height", 0.0f)});
            }
            else
                return fail(errors::kBlockData, "unknown row item " + item.dump());
        }
        out.push_back(std::move(spec));
    }
    return out;
}

Result<FeatureRule> ruleOf(const Json& value)
{
    FeatureRule rule;
    if (value.contains("all"))
        rule.all = value["all"].get<std::vector<std::string>>();
    for (const Json& group : value.value("any", Json::array()))
    {
        if (group.is_array())
            rule.any.push_back({group.get<std::vector<std::string>>(), {}});
        else
            rule.any.push_back({group.value("features", std::vector<std::string>()), group.value("report", std::vector<std::string>())});
    }
    return rule;
}

Result<> readDefs(const Json& defs, std::map<std::string, BlockType, std::less<>>& types, std::string& version)
{
    version = text(defs, "blockly");
    for (const auto& [name, def] : defs.at("types").items())
    {
        BlockType type;
        type.name = name;
        type.output = connectionOf(def, "output");
        type.previous = connectionOf(def, "previous");
        type.next = connectionOf(def, "next");
        if (def.contains("outputShape") && def["outputShape"].is_number())
            type.outputShape = def["outputShape"].get<int>();
        if (def.contains("inputsInline") && def["inputsInline"].is_boolean())
            type.inputsInline = def["inputsInline"].get<bool>();
        type.style = text(def, "style");
        type.hat = text(def, "hat");
        for (const auto& [input, spec] : def.value("inputs", Json::object()).items())
        {
            const auto kind = inputTypeOf(text(spec, "type"));
            if (!kind)
                return fail(errors::kBlockData, fmt::format("{}: input {}: unknown type", name, input));
            type.inputs[input] = {*kind, checkOf(spec.value("check", Json()))};
        }
        for (const auto& [field, spec] : def.value("fields", Json::object()).items())
        {
            Result<FieldSpec> parsed = fieldSpecOf(spec);
            if (!parsed)
                return fail(errors::kBlockData, fmt::format("{}: field {}: {}", name, field, parsed.error().detail));
            type.fields[field] = *parsed;
        }
        for (const auto& [field, value] : def.value("values", Json::object()).items())
            type.values[field] = value;
        type.hasExtraState = def.contains("extraState");
        type.extraState = def.value("extraState", Json());
        type.mutator = text(def, "mutator");
        type.extensions = def.value("extensions", std::vector<std::string>());
        type.contextMenu = def.value("contextMenu", true);
        types.emplace(name, std::move(type));
    }
    return {};
}

Result<> readTexts(const Json& texts, std::map<std::string, BlockType, std::less<>>& types,
                   std::unordered_map<std::string, std::string>& messages)
{
    for (const auto& [key, value] : texts.value("messages", Json::object()).items())
        if (value.is_string())
            messages[key] = value.get<std::string>();
    const Json& blocks = texts.at("blocks");
    for (auto& [name, type] : types)
    {
        const auto it = blocks.find(name);
        if (it == blocks.end())
            return fail(errors::kBlockData, "no texts for " + name);
        Result<std::vector<RowSpec>> rows = rowsOf(it->value("rows", Json::array()));
        if (!rows)
            return fail(errors::kBlockData, fmt::format("{}: {}", name, rows.error().detail));
        type.rows = std::move(*rows);
        for (const RowSpec& row : type.rows)
            for (const RowItem& item : row.items)
                if (item.kind == RowItem::Kind::Field && !type.fields.contains(item.text))
                    return fail(errors::kBlockData, fmt::format("{}: field {} has no definition", name, item.text));
        for (const auto& [field, options] : it->value("options", Json::object()).items())
        {
            Options list;
            for (const Json& option : options)
                list.emplace_back(option.at(0).get<std::string>(), option.at(1).get<std::string>());
            type.options[field] = std::move(list);
        }
        for (const auto& [field, value] : it->value("values", Json::object()).items())
            type.values[field] = value;
        const Json tooltip = it->value("tooltip", Json());
        if (tooltip.is_string())
            type.tooltip.text = tooltip.get<std::string>();
        else if (tooltip.is_object())
        {
            type.tooltip.field = text(tooltip, "field");
            for (const auto& [value, tip] : tooltip.value("values", Json::object()).items())
                type.tooltip.byValue[value] = tip.get<std::string>();
        }
        type.helpUrl = text(*it, "helpUrl");
        for (const auto& [field, spec] : type.fields)
            if (spec.kind == FieldKind::Dropdown && !type.options.contains(field))
                return fail(errors::kBlockData, fmt::format("{}: dropdown {} has no options", name, field));
    }
    return {};
}

Result<Theme> readTheme(const Json& json)
{
    Theme theme;
    auto colour = [](const Json& value) { return parseColour(value.is_string() ? value.get<std::string>() : std::string()).value_or(Colour{}); };
    for (const auto& [name, style] : json.at("blockStyles").items())
        theme.blockStyles[name] = {colour(style.at("primary")), colour(style.at("secondary")), colour(style.at("tertiary")), text(style, "hat")};
    for (const auto& [name, value] : json.value("categoryStyles", Json::object()).items())
        theme.categoryStyles[name] = colour(value);
    for (const auto& [name, value] : json.value("components", Json::object()).items())
    {
        if (value.is_string())
        {
            if (auto c = parseColour(value.get<std::string>()))
                theme.components[name] = *c;
        }
        else if (value.is_number())
            theme.componentNumbers[name] = value.get<float>();
    }
    const Json font = json.value("font", Json::object());
    theme.fontSize = font.value("size", 13.0f);
    theme.fontWeight = font.value("weight", 600);
    theme.startHats = json.value("startHats", false);
    const Json grid = json.value("grid", Json::object());
    theme.gridSpacing = grid.value("spacing", 25.0f);
    theme.gridLength = grid.value("length", 3.0f);
    theme.gridColour = colour(grid.value("colour", Json("#e2dcce")));
    const Json zoom = json.value("zoom", Json::object());
    theme.zoomStart = zoom.value("start", 1.0f);
    theme.zoomMin = zoom.value("min", 0.4f);
    theme.zoomMax = zoom.value("max", 2.0f);
    return theme;
}

Result<Toolbox> readToolbox(const Json& json, const std::map<std::string, BlockType, std::less<>>& types)
{
    Toolbox toolbox;
    toolbox.advanced = json.value("advanced", std::vector<std::string>());
    for (const auto& [type, inputs] : json.value("defaultShadows", Json::object()).items())
        for (const auto& [input, shadow] : inputs.items())
            toolbox.defaultShadows[type][input] = shadow;
    for (const Json& item : json.at("categories"))
    {
        ToolboxCategory category;
        if (text(item, "kind") == "separator")
        {
            category.separator = true;
            toolbox.categories.push_back(std::move(category));
            continue;
        }
        category.id = text(item, "id");
        category.nameKey = text(item, "name");
        if (item.contains("colour"))
            category.colour = parseColour(text(item, "colour"));
        category.style = text(item, "style");
        category.custom = text(item, "custom");
        category.advancedOnly = item.value("advancedOnly", false);
        for (const Json& block : item.value("contents", Json::array()))
        {
            if (!types.contains(text(block, "type")))
                return fail(errors::kBlockData, "toolbox: unknown block type " + text(block, "type"));
            category.contents.push_back(block);
        }
        toolbox.categories.push_back(std::move(category));
    }
    return toolbox;
}

Result<Features> readFeatures(const Json& json)
{
    Features features;
    features.names = json.value("features", std::vector<std::string>());
    for (const auto& [type, rule] : json.value("blocks", Json::object()).items())
        features.blocks[type] = *ruleOf(rule);
    for (const auto& [category, rule] : json.value("categories", Json::object()).items())
        features.categories[category] = *ruleOf(rule);
    return features;
}

} // namespace

bool BlockType::hasExtension(std::string_view extension) const
{
    return std::ranges::find(extensions, extension) != extensions.end();
}

std::optional<Colour> parseColour(std::string_view text)
{
    if (text.empty() || text[0] != '#')
        return std::nullopt;
    std::string hex(text.substr(1));
    if (hex.size() == 3 || hex.size() == 4)
    {
        std::string doubled;
        for (char c : hex)
            doubled += {c, c};
        hex = doubled;
    }
    if (hex.size() == 6)
        hex += "ff";
    if (hex.size() != 8)
        return std::nullopt;
    std::uint32_t value = 0;
    const auto [end, error] = std::from_chars(hex.data(), hex.data() + hex.size(), value, 16);
    if (error != std::errc() || end != hex.data() + hex.size())
        return std::nullopt;
    return Colour{static_cast<std::uint8_t>(value >> 24), static_cast<std::uint8_t>(value >> 16), static_cast<std::uint8_t>(value >> 8),
                  static_cast<std::uint8_t>(value)};
}

const BlockStyle& Theme::style(std::string_view name) const
{
    static const BlockStyle black{{0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {}};
    const auto it = blockStyles.find(std::string(name));
    return it != blockStyles.end() ? it->second : black;
}

base::Result<std::shared_ptr<const Library>> Library::load(const std::filesystem::path& dir, std::string_view language)
{
    auto library = std::make_shared<Library>();
    std::string code(language);
    if (!std::filesystem::exists(dir / ("texts." + code + ".json")))
        code = "en";
    library->m_language = code;

    const auto read = [&](const std::string& name) -> Result<Json> {
        Result<Json> json = base::readJsonFile(dir / name);
        if (!json)
            return fail(errors::kBlockData, json.error().detail);
        return json;
    };
    try
    {
        Result<Json> defs = read("defs.json");
        if (!defs)
            return fail(defs.error());
        if (Result<> r = readDefs(*defs, library->m_types, library->m_blocklyVersion); !r)
            return badData(dir / "defs.json", r.error().detail);

        Result<Json> texts = read("texts." + code + ".json");
        if (!texts)
            return fail(texts.error());
        if (Result<> r = readTexts(*texts, library->m_types, library->m_messages); !r)
            return badData(dir / ("texts." + code + ".json"), r.error().detail);

        Result<Json> theme = read("theme.json");
        if (!theme)
            return fail(theme.error());
        Result<Theme> parsedTheme = readTheme(*theme);
        if (!parsedTheme)
            return badData(dir / "theme.json", parsedTheme.error().detail);
        library->m_theme = std::move(*parsedTheme);
        for (const auto& [name, type] : library->m_types)
            if (!library->m_theme.blockStyles.contains(type.style))
                return badData(dir / "theme.json", "no block style " + type.style + " for " + name);

        Result<Json> toolbox = read("toolbox.json");
        if (!toolbox)
            return fail(toolbox.error());
        Result<Toolbox> parsedToolbox = readToolbox(*toolbox, library->m_types);
        if (!parsedToolbox)
            return badData(dir / "toolbox.json", parsedToolbox.error().detail);
        library->m_toolbox = std::move(*parsedToolbox);

        Result<Json> features = read("features.json");
        if (!features)
            return fail(features.error());
        library->m_features = *readFeatures(*features);

        Result<Json> generators = read("generators.json");
        if (!generators)
            return fail(generators.error());
        GeneratorInfo& g = library->m_generators;
        g.order = generators->at("order").get<std::vector<std::string>>();
        g.toolboxTypes = generators->at("toolboxTypes").get<std::vector<std::string>>();
        g.colors = generators->at("colors").get<decltype(g.colors)>();
        for (const auto& [name, kinds] : generators->at("sceneFieldKinds").items())
            g.sceneFieldKinds[name] = kinds.is_null() ? std::nullopt : std::optional(kinds.get<std::vector<std::string>>());
    }
    catch (const Json::exception& e)
    {
        return fail(errors::kBlockData, fmt::format("{}: {}", base::pathToUtf8(dir), e.what()));
    }
    return std::shared_ptr<const Library>(std::move(library));
}

const BlockType* Library::type(std::string_view name) const
{
    const auto it = m_types.find(name);
    return it != m_types.end() ? &it->second : nullptr;
}

const std::string& Library::message(std::string_view key) const
{
    static const std::string empty;
    const auto it = m_messages.find(std::string(key));
    return it != m_messages.end() ? it->second : empty;
}

std::string Library::resolve(std::string_view text) const
{
    // Blockly's replaceMessageReferences: %{BKY_NAME} → Msg[NAME]; %% stays one %.
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text.substr(i, 6) == "%{BKY_")
        {
            const std::size_t end = text.find('}', i);
            if (end != std::string_view::npos)
            {
                const std::string key(text.substr(i + 6, end - i - 6));
                std::string upper = key;
                std::ranges::transform(upper, upper.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
                const std::string& message = this->message(upper);
                out += message.empty() ? std::string(text.substr(i, end - i + 1)) : resolve(message);
                i = end;
                continue;
            }
        }
        out += text[i];
    }
    return out;
}

} // namespace b2op::blocks
