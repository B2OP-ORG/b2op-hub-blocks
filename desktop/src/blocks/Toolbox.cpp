#include "blocks/Toolbox.h"

#include "blocks/AutoShadow.h"
#include "blocks/Serialize.h"

#include "i18n/Translations.h"

#include <algorithm>
#include <set>

namespace b2op::blocks
{

namespace
{

/// Blockly's flyout gaps.
constexpr double kProcedureGap = 16;
constexpr double kLastProcedureGap = 24;

std::set<std::string> featuresOf(const ToolboxBoard& board)
{
    std::set<std::string> has(board.features.begin(), board.features.end());
    if (board.hasPins)
        has.insert("pins");
    return has;
}

std::vector<std::string> missingBy(const FeatureRule& rule, const ToolboxBoard& board)
{
    const std::set<std::string> has = featuresOf(board);
    std::vector<std::string> missing;
    const auto add = [&](const std::string& feature) {
        if (std::ranges::find(missing, feature) == missing.end())
            missing.push_back(feature);
    };
    for (const std::string& feature : rule.all)
        if (!has.contains(feature))
            add(feature);
    for (const FeatureGroup& group : rule.any)
    {
        if (std::ranges::any_of(group.features, [&](const std::string& f) { return has.contains(f); }))
            continue;
        for (const std::string& feature : group.report.empty() ? group.features : group.report)
            add(feature);
    }
    return missing;
}

bool categoryAllowed(const Library& library, const ToolboxCategory& category, const ToolboxBoard* board)
{
    if (!board)
        return true;
    const auto rule = library.features().categories.find(category.id);
    return rule == library.features().categories.end() || missingBy(rule->second, *board).empty();
}

bool blockShown(const Library& library, std::string_view type, const FlyoutOptions& options)
{
    const auto& advanced = library.toolbox().advanced;
    if (!options.showAdvanced && std::ranges::find(advanced, type) != advanced.end())
        return false;
    return missingFeatures(library, type, options.board).empty();
}

FlyoutItem blockItem(Json state, double gap = -1)
{
    FlyoutItem item;
    item.kind = FlyoutItem::Kind::Block;
    item.block = std::move(state);
    item.gap = gap;
    return item;
}

FlyoutItem label(std::string text)
{
    FlyoutItem item;
    item.kind = FlyoutItem::Kind::Label;
    item.text = std::move(text);
    return item;
}

FlyoutItem button(std::string text, std::string_view action)
{
    FlyoutItem item;
    item.kind = FlyoutItem::Kind::Button;
    item.text = std::move(text);
    item.action = std::string(action);
    return item;
}

bool lessByName(std::string_view a, std::string_view b)
{
    return foldCase(a) < foldCase(b);
}

Json variableJson(const Variable& variable)
{
    return Json{{"id", variable.id}, {"name", variable.name}, {"type", variable.type}};
}

/// Blockly's Variables.flyoutCategory(false), with the web app's default shadows.
std::vector<FlyoutItem> variablesFlyout(const Workspace& workspace)
{
    const Library& library = workspace.library();
    std::vector<FlyoutItem> out{button(library.message("NEW_VARIABLE"), kCreateVariable)};
    std::vector<const Variable*> plain;
    for (const Variable* v : workspace.variables().all())
        if (v->type.empty())
            plain.push_back(v);
    if (plain.empty())
        return out;
    const Variable& last = *plain.back();
    Json set{{"type", "variables_set"}, {"fields", Json{{"VAR", variableJson(last)}}}};
    if (const Json shadow = defaultShadow(library, "variables_set", "VALUE", std::nullopt); !shadow.is_null())
        set["inputs"] = Json{{"VALUE", Json{{"shadow", shadow}}}};
    out.push_back(blockItem(std::move(set), 8));
    out.push_back(blockItem(Json{{"type", "math_change"},
                                {"fields", Json{{"VAR", variableJson(last)}}},
                                {"inputs", Json{{"DELTA", Json{{"shadow", Json{{"type", "math_number"}, {"fields", Json{{"NUM", 1}}}}}}}}}},
                            20));
    std::ranges::stable_sort(plain, [](const Variable* a, const Variable* b) { return lessByName(a->name, b->name); });
    for (const Variable* v : plain)
        out.push_back(blockItem(Json{{"type", "variables_get"}, {"fields", Json{{"VAR", variableJson(*v)}}}}, 8));
    return out;
}

/// Blockly's Procedures.flyoutCategory(false): new definitions, then a call of each function.
std::vector<FlyoutItem> proceduresFlyout(const Workspace& workspace)
{
    const Library& library = workspace.library();
    std::vector<FlyoutItem> out;
    out.push_back(blockItem(Json{{"type", "procedures_defnoreturn"}, {"fields", Json{{"NAME", library.message("PROCEDURES_DEFNORETURN_PROCEDURE")}}}},
                            kProcedureGap));
    out.push_back(blockItem(Json{{"type", "procedures_defreturn"}, {"fields", Json{{"NAME", library.message("PROCEDURES_DEFRETURN_PROCEDURE")}}}},
                            kProcedureGap));
    out.push_back(blockItem(Json{{"type", "procedures_ifreturn"}}, kLastProcedureGap));
    struct Procedure
    {
        std::string name;
        std::vector<std::string> params;
    };
    std::vector<Procedure> plain, returning;
    for (Block* top : workspace.topBlocks())
    {
        const bool noReturn = top->type() == "procedures_defnoreturn";
        if (!noReturn && top->type() != "procedures_defreturn")
            continue;
        Procedure procedure{top->fieldValue("NAME"), {}};
        for (const Json& arg : top->state().value("args", Json::array()))
        {
            const Variable* v = workspace.variables().byId(arg.value("varId", ""));
            procedure.params.push_back(v ? v->name : std::string());
        }
        (noReturn ? plain : returning).push_back(std::move(procedure));
    }
    const auto calls = [&](std::vector<Procedure>& list, const char* type) {
        std::ranges::stable_sort(list, [](const Procedure& a, const Procedure& b) { return lessByName(a.name, b.name); });
        for (const Procedure& p : list)
            out.push_back(blockItem(Json{{"type", type}, {"extraState", Json{{"name", p.name}, {"params", p.params}}}}, kProcedureGap));
    };
    calls(plain, "procedures_callnoreturn");
    calls(returning, "procedures_callreturn");
    return out;
}

/// src/blocks/toolbox.ts neopixelFlyout(): the blocks set to a strip.
std::vector<FlyoutItem> neopixelFlyout(const ToolboxCategory& category, const Workspace& workspace, const FlyoutOptions& options)
{
    const Library& library = workspace.library();
    std::vector<FlyoutItem> out{button(i18n::tr("toolbox.createStrip"), kCreateStrip)};
    std::vector<const Variable*> strips;
    for (const Variable* v : workspace.variables().all())
        if (v->type == kStripType)
            strips.push_back(v);
    const Variable* strip = nullptr;
    for (const Variable* v : strips)
        if (v->name == options.preferredStrip)
            strip = v;
    if (!strip && !strips.empty())
        strip = *std::ranges::min_element(strips, [](const Variable* a, const Variable* b) { return lessByName(a->name, b->name); });
    for (const Json& state : category.contents)
    {
        if (!blockShown(library, state.value("type", ""), options))
            continue;
        Json block = translateKeys(state);
        if (strip)
            block["fields"]["STRIP"] = variableJson(*strip);
        out.push_back(blockItem(std::move(block)));
    }
    return out;
}

/// src/blocks/toolbox.ts remoteFlyout(): a reporter per control, by kind of value, then a block
/// that sets each indicator and each control.
std::vector<FlyoutItem> remoteFlyout(const Workspace& workspace)
{
    std::vector<FlyoutItem> out{button(i18n::tr("toolbox.createRemoteName"), kCreateRemoteName)};
    const std::vector<RemoteSymbol> all = workspace.providers().remotes ? workspace.providers().remotes() : std::vector<RemoteSymbol>{};
    std::vector<RemoteSymbol> controls;
    std::vector<RemoteSymbol> indicators;
    for (const RemoteSymbol& s : all)
        (s.role == "control" ? controls : indicators).push_back(s);
    if (controls.empty() && indicators.empty())
    {
        out.push_back(label(i18n::tr("toolbox.addControlsHint")));
        return out;
    }
    const struct
    {
        const char* kind;
        const char* title;
    } groups[] = {{"number", "toolbox.numberControls"}, {"bool", "toolbox.boolControls"}, {"text", "toolbox.textControls"}};
    for (const auto& group : groups)
    {
        bool labelled = false;
        for (const RemoteSymbol& s : controls)
        {
            if (remoteValueKind(s.type) != group.kind)
                continue;
            if (!labelled)
                out.push_back(label(i18n::tr(group.title)));
            labelled = true;
            out.push_back(blockItem(Json{{"type", std::string("remote_get_") + group.kind}, {"fields", {{"NAME", s.name}}}}));
        }
    }
    const auto setBlock = [](const RemoteSymbol& s) {
        Json shadow = s.type == RemoteType::Bool  ? Json{{"type", "logic_boolean"}, {"fields", {{"BOOL", "TRUE"}}}}
                      : s.type == RemoteType::Str ? Json{{"type", "text"}, {"fields", {{"TEXT", ""}}}}
                                                  : Json{{"type", "math_number"}, {"fields", {{"NUM", 0}}}};
        return blockItem(Json{{"type", "remote_set_indicator"}, {"fields", {{"NAME", s.name}}}, {"inputs", {{"VALUE", {{"shadow", std::move(shadow)}}}}}});
    };
    if (!indicators.empty())
        out.push_back(label(i18n::tr("remote.indicators")));
    for (const RemoteSymbol& s : indicators)
        out.push_back(setBlock(s));
    // Controls share the ids with indicators: the program may set them too.
    if (!controls.empty())
        out.push_back(label(i18n::tr("toolbox.setControls")));
    for (const RemoteSymbol& s : controls)
        out.push_back(setBlock(s));
    return out;
}

/// src/blocks/toolbox.ts sceneFlyout(): the blocks set to the first scene and to the first widget
/// each block takes. The blocks with their shadows come from the web app (toolbox.json).
std::vector<FlyoutItem> sceneFlyout(const ToolboxCategory& category, const Workspace& workspace)
{
    const Library& library = workspace.library();
    std::vector<FlyoutItem> out{button(i18n::tr("toolbox.createScene"), kCreateScene)};
    const std::vector<SceneInfo> scenes = workspace.providers().scenes ? workspace.providers().scenes() : std::vector<SceneInfo>{};
    if (scenes.empty())
    {
        out.push_back(label(i18n::tr("toolbox.makeSceneHint")));
        return out;
    }
    const bool anyWidget = std::ranges::any_of(scenes, [](const SceneInfo& s) { return !s.widgets.empty(); });
    /// The first widget a field takes, or nothing (the block is left out).
    const auto pick = [&](const BlockType* type) -> std::optional<std::string> {
        if (!type)
            return std::nullopt;
        const auto field = type->fields.find("WIDGET");
        if (field == type->fields.end())
            return std::nullopt;
        const std::vector<std::string> choices = sceneRefChoices(library, field->second, scenes);
        return choices.empty() ? std::nullopt : std::optional(choices.front());
    };
    out.push_back(label(i18n::tr("toolbox.categories.scenes")));
    bool widgetsLabel = false;
    bool events = false;
    for (const Json& state : category.contents)
    {
        const std::string typeName = state.value("type", "");
        const BlockType* type = library.type(typeName);
        Json block = translateKeys(state);
        if (block.contains("fields") && block["fields"].contains("SCENE"))
        {
            block["fields"]["SCENE"] = scenes.front().module;
            out.push_back(blockItem(std::move(block)));
            continue;
        }
        const bool widget = block.contains("fields") && block["fields"].contains("WIDGET");
        if (!widget && !typeName.starts_with("scene_event_"))
        {
            out.push_back(blockItem(std::move(block)));
            continue;
        }
        if (!widgetsLabel)
        {
            widgetsLabel = true;
            if (!anyWidget)
            {
                out.push_back(label(i18n::tr("toolbox.addWidgetsHint")));
                return out;
            }
            out.push_back(label(i18n::tr("toolbox.widgets")));
        }
        if (typeName == "scene_on_event")
        {
            if (!pick(type))
                return out;
            events = true;
            out.push_back(label(i18n::tr("toolbox.events")));
        }
        if (typeName.starts_with("scene_event_"))
        {
            if (events)
                out.push_back(blockItem(std::move(block)));
            continue;
        }
        if (const auto ref = pick(type))
        {
            block["fields"]["WIDGET"] = *ref;
            out.push_back(blockItem(std::move(block)));
        }
    }
    return out;
}

/// Decodes one UTF-8 character; advances `i`.
char32_t decode(std::string_view text, std::size_t& i)
{
    const auto c = static_cast<unsigned char>(text[i]);
    int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    char32_t code = extra == 3 ? c & 0x07 : extra == 2 ? c & 0x0F : extra == 1 ? c & 0x1F : c;
    ++i;
    for (; extra > 0 && i < text.size(); --extra, ++i)
        code = (code << 6) | (static_cast<unsigned char>(text[i]) & 0x3F);
    return code;
}

void encode(char32_t code, std::string& out)
{
    if (code < 0x80)
        out += static_cast<char>(code);
    else if (code < 0x800)
    {
        out += static_cast<char>(0xC0 | (code >> 6));
        out += static_cast<char>(0x80 | (code & 0x3F));
    }
    else if (code < 0x10000)
    {
        out += static_cast<char>(0xE0 | (code >> 12));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    }
    else
    {
        out += static_cast<char>(0xF0 | (code >> 18));
        out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    }
}

/// What a block is found by: its own labels and the options of its dropdowns (not the values
/// in it, such as variable names or numbers).
std::string searchText(const Block& block)
{
    std::string text;
    const BlockType* type = block.definition();
    for (const auto& input : block.inputs())
        for (const auto& field : input->fields())
        {
            switch (field->kind())
            {
            case FieldKind::Label:
            case FieldKind::LabelSerializable:
                text += " " + block.fieldText(*field);
                break;
            case FieldKind::Dropdown:
                if (type)
                    if (const auto options = type->options.find(field->name()); options != type->options.end())
                        for (const auto& [label, value] : options->second)
                            text += " " + (label.empty() ? value : label);
                break;
            default:
                break;
            }
        }
    return foldCase(text);
}

} // namespace

std::string foldCase(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();)
    {
        char32_t c = decode(text, i);
        if (c >= U'A' && c <= U'Z')
            c += 0x20;
        else if (c >= 0xC0 && c <= 0xDE && c != 0xD7)
            c += 0x20;
        else if (c >= 0x100 && c <= 0x17F && c != 0x130 && c != 0x138 && c != 0x149 && c != 0x17F)
        {
            // Latin Extended-A: capitals and small letters take turns (Ő ő, Ű ű, …).
            const bool evenCapitals = (c < 0x138) || (c > 0x148 && c < 0x178);
            if (evenCapitals ? c % 2 == 0 : c % 2 == 1)
                ++c;
        }
        encode(c, out);
    }
    return out;
}

std::vector<std::string> missingFeatures(const Library& library, std::string_view type, const ToolboxBoard* board)
{
    if (!board)
        return {};
    const auto rule = library.features().blocks.find(std::string(type));
    if (rule == library.features().blocks.end())
        return {};
    return missingBy(rule->second, *board);
}

std::string boardWarning(const Library& library, std::string_view type, const ToolboxBoard* board)
{
    const std::vector<std::string> missing = missingFeatures(library, type, board);
    if (missing.empty())
        return {};
    std::vector<std::string> names;
    for (const std::string& feature : missing)
    {
        const std::string key = "toolbox.features." + feature;
        const std::string& name = i18n::tr(key);
        names.push_back(name == key ? feature : name);
    }
    // Intl.ListFormat's disjunction: "a", "a or b", "a, b or c".
    std::string features = names.back();
    if (names.size() >= 2)
    {
        std::string head = names[0];
        for (std::size_t i = 1; i + 1 < names.size(); ++i)
            head += i18n::tr("desktop.blocks.listSeparator") + names[i];
        features = i18n::tr(names.size() == 2 ? "desktop.blocks.orTwo" : "desktop.blocks.orMore", {{"first", head}, {"last", names.back()}});
    }
    return i18n::tr("toolbox.boardWarning", {{"board", board->label}, {"features", features}});
}

Colour categoryColour(const Library& library, const ToolboxCategory& category)
{
    if (category.colour)
        return *category.colour;
    const auto& styles = library.theme().categoryStyles;
    if (const auto it = styles.find(category.style); it != styles.end())
        return it->second;
    return Colour{0x88, 0x88, 0x88, 0xFF};
}

std::vector<const ToolboxCategory*> visibleCategories(const Library& library, bool showAdvanced, const ToolboxBoard* board)
{
    const FlyoutOptions options{showAdvanced, board, {}};
    std::vector<const ToolboxCategory*> out;
    for (const ToolboxCategory& category : library.toolbox().categories)
    {
        if (category.separator)
        {
            out.push_back(&category);
            continue;
        }
        if (category.advancedOnly && !showAdvanced)
            continue;
        if (!categoryAllowed(library, category, board))
            continue;
        // Fixed contents: a category whose blocks are all hidden goes too.
        if (category.custom.empty() &&
            std::ranges::none_of(category.contents, [&](const Json& b) { return blockShown(library, b.value("type", ""), options); }))
            continue;
        out.push_back(&category);
    }
    return out;
}

std::vector<FlyoutItem> flyoutContents(const ToolboxCategory& category, const Workspace& workspace, const FlyoutOptions& options)
{
    const Library& library = workspace.library();
    if (category.custom == "VARIABLE")
        return variablesFlyout(workspace);
    if (category.custom == "PROCEDURE")
        return proceduresFlyout(workspace);
    if (category.custom == "NEOPIXEL")
        return neopixelFlyout(category, workspace, options);
    if (category.custom == "SCENES")
        return sceneFlyout(category, workspace);
    if (category.custom == "REMOTE_CONTROLLER")
        return remoteFlyout(workspace);
    std::vector<FlyoutItem> out;
    for (const Json& state : category.contents)
        if (blockShown(library, state.value("type", ""), options))
            out.push_back(blockItem(translateKeys(state)));
    return out;
}

std::vector<FlyoutItem> searchBlocks(std::string_view query, const Workspace& workspace, const FlyoutOptions& options,
                                     const std::shared_ptr<const Library>& english)
{
    std::vector<std::string> words;
    {
        const std::string folded = foldCase(query);
        std::size_t start = 0;
        while (start < folded.size())
        {
            const std::size_t end = folded.find(' ', start);
            const std::string word = folded.substr(start, end == std::string::npos ? std::string::npos : end - start);
            if (!word.empty())
                words.push_back(word);
            if (end == std::string::npos)
                break;
            start = end + 1;
        }
    }
    if (words.empty())
        return {};
    const Library& library = workspace.library();
    // Scratch workspaces for the texts, with the program's variables.
    const auto scratch = [&](const std::shared_ptr<const Library>& lib) {
        auto ws = std::make_unique<Workspace>(lib);
        for (const Variable* v : workspace.variables().all())
            ws->variables().add(*v);
        return ws;
    };
    std::unique_ptr<Workspace> mine = scratch(workspace.libraryPointer());
    std::unique_ptr<Workspace> other;
    if (english && english.get() != &library)
        other = scratch(english);
    const auto textOf = [](Workspace& ws, const Json& state) {
        Block& block = loadBlockState(ws, state, nullptr, false);
        std::string text = searchText(block);
        ws.deleteBlock(block);
        return text;
    };

    std::vector<FlyoutItem> out;
    for (const ToolboxCategory* category : visibleCategories(library, options.showAdvanced, options.board))
    {
        if (category->separator)
            continue;
        const std::string categoryName = foldCase(i18n::tr(category->nameKey));
        bool labelled = false;
        for (FlyoutItem& item : flyoutContents(*category, workspace, options))
        {
            if (item.kind != FlyoutItem::Kind::Block)
                continue;
            std::string text = textOf(*mine, item.block) + " " + categoryName;
            if (other)
                text += " " + textOf(*other, item.block);
            if (!std::ranges::all_of(words, [&](const std::string& w) { return text.find(w) != std::string::npos; }))
                continue;
            if (!labelled)
            {
                out.push_back(label(i18n::tr(category->nameKey)));
                labelled = true;
            }
            item.gap = -1;
            out.push_back(std::move(item));
        }
    }
    return out;
}

} // namespace b2op::blocks
