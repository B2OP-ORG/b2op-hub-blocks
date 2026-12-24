#include "blocks/Rules.h"

#include "blocks/Toolbox.h"

#include "i18n/Translations.h"

#include <algorithm>
#include <array>

namespace b2op::blocks
{

namespace
{

/// Blockly's getSurroundParent(): the block whose input (not next) holds this one, upwards.
Block* surroundParent(const Block& block)
{
    const Block* b = &block;
    while (Block* parent = b->parent())
    {
        if (parent->nextBlock() != b)
            return parent;
        b = parent;
    }
    return nullptr;
}

bool insideType(const Block& block, std::string_view type)
{
    for (Block* b = surroundParent(block); b; b = surroundParent(*b))
        if (b->type() == type)
            return true;
    return false;
}

std::vector<Block*> allBlocks(Workspace& workspace)
{
    std::vector<Block*> out;
    for (Block* top : workspace.topBlocks())
        top->forEachDescendant([&](Block& b) {
            if (!b.isInsertionMarker() && !b.isShadow())
                out.push_back(&b);
        });
    return out;
}

/// Warning texts by source, joined as Blockly's warning icon joins them.
std::string join(const std::vector<std::string>& texts)
{
    std::string out;
    for (const std::string& t : texts)
        if (!t.empty())
            out += (out.empty() ? "" : "\n") + t;
    return out;
}

} // namespace

void applyMoveRules(Workspace& workspace)
{
    static constexpr std::array<std::string_view, 5> loops = {"controls_repeat", "controls_repeat_ext", "controls_forEach", "controls_for",
                                                              "controls_whileUntil"};
    for (Block* block : allBlocks(workspace))
    {
        if (block->type() == "controls_flow_statements")
        {
            bool inLoop = false;
            for (const Block* b = block; b && !inLoop; b = surroundParent(*b))
                inLoop = std::ranges::find(loops, b->type()) != loops.end();
            block->setDisabledReason(!inLoop, "CONTROL_FLOW_NOT_IN_LOOP");
            block->setWarning(inLoop ? std::string() : workspace.library().message("CONTROLS_FLOW_STATEMENTS_WARNING"));
            block->touch();
        }
        else if (block->type() == "procedures_ifreturn")
        {
            Block* function = nullptr;
            for (Block* b = block; b && !function; b = surroundParent(*b))
                if (b->type() == "procedures_defnoreturn" || b->type() == "procedures_defreturn")
                    function = b;
            const bool hasValue = block->state().value("hasReturnValue", true);
            const std::string& returns = workspace.library().message("PROCEDURES_DEFRETURN_RETURN");
            if (function && function->type() == "procedures_defnoreturn" && hasValue)
            {
                block->removeInput("VALUE");
                block->appendInput(InputType::Dummy, "VALUE").appendLabel(returns);
                block->state()["hasReturnValue"] = false;
            }
            else if (function && function->type() == "procedures_defreturn" && !hasValue)
            {
                block->removeInput("VALUE");
                block->appendInput(InputType::Value, "VALUE").appendLabel(returns);
                block->state()["hasReturnValue"] = true;
            }
            block->setDisabledReason(!function, "UNPARENTED_IFRETURN");
            block->setWarning(function ? std::string() : workspace.library().message("PROCEDURES_IFRETURN_WARNING"));
            block->touch();
        }
    }
}

namespace
{

/// The widget kinds a scene field of `spec` takes; nothing for every kind.
const std::optional<std::vector<std::string>>* allowedKinds(const Library& library, const FieldSpec& spec)
{
    const auto& kinds = library.generators().sceneFieldKinds;
    const auto it = kinds.find(spec.kinds.empty() ? std::string("any") : spec.kinds);
    return it == kinds.end() ? nullptr : &it->second;
}

bool takes(const std::optional<std::vector<std::string>>* allowed, const std::string& kind)
{
    return !allowed || !*allowed || std::ranges::find(**allowed, kind) != (*allowed)->end();
}

} // namespace

std::vector<std::string> sceneRefChoices(const Library& library, const FieldSpec& spec, const std::vector<SceneInfo>& scenes)
{
    std::vector<std::string> out;
    const auto* allowed = allowedKinds(library, spec);
    for (const SceneInfo& scene : scenes)
    {
        if (spec.what == "scene")
        {
            out.push_back(scene.module);
            continue;
        }
        for (const SceneWidgetInfo& w : scene.widgets)
            if (takes(allowed, w.kind))
                out.push_back(scene.module + "." + w.name);
    }
    return out;
}

std::string sceneRefProblem(const Library& library, const FieldSpec& spec, std::string_view value, const std::vector<SceneInfo>& scenes)
{
    if (value.empty())
        return i18n::tr(spec.what == "scene" ? "blockFields.pickScene" : "blockFields.pickWidget");
    const auto scene = [&](std::string_view module) {
        const auto it = std::ranges::find_if(scenes, [&](const SceneInfo& s) { return s.module == module; });
        return it == scenes.end() ? nullptr : &*it;
    };
    if (spec.what == "scene")
        return scene(value) ? std::string() : i18n::tr("blockFields.noScene", {{"scene", std::string(value)}});
    // "menu.label0": the module is everything before the last dot (src/scene/registry.ts splitWidgetRef).
    const std::size_t dot = value.rfind('.');
    const std::string module(value.substr(0, dot == std::string_view::npos ? 0 : dot));
    const std::string name(dot == std::string_view::npos ? value : value.substr(dot + 1));
    const SceneInfo* s = scene(module);
    if (!s)
        return i18n::tr("blockFields.noScene", {{"scene", module}});
    const auto w = std::ranges::find_if(s->widgets, [&](const SceneWidgetInfo& x) { return x.name == name; });
    if (w == s->widgets.end())
        return i18n::tr("blockFields.noWidget", {{"scene", module}, {"name", name}});
    if (!takes(allowedKinds(library, spec), w->kind))
        return i18n::tr("blockFields.wrongWidget", {{"name", name}, {"kind", i18n::tr("scene.kinds." + w->kind)}});
    return {};
}

std::string remoteValueKind(RemoteType type)
{
    return type == RemoteType::Bool ? "bool" : type == RemoteType::Str ? "text" : "number";
}

namespace
{

/// FieldRemoteName.fromJson(): "indicator" and "any" as given, anything else a control.
std::string remoteRole(const FieldSpec& spec)
{
    return spec.role == "indicator" || spec.role == "any" ? spec.role : "control";
}

} // namespace

std::vector<RemoteSymbol> remoteFieldSymbols(const FieldSpec& spec, const std::vector<RemoteSymbol>& remotes)
{
    const std::string role = remoteRole(spec);
    std::vector<RemoteSymbol> out;
    for (const RemoteSymbol& s : remotes)
        if ((role == "any" || s.role == role) && (spec.valueKind.empty() || remoteValueKind(s.type) == spec.valueKind))
            out.push_back(s);
    return out;
}

bool remoteNameDefined(const FieldSpec& spec, std::string_view value, const std::vector<RemoteSymbol>& remotes)
{
    if (value.empty())
        return false;
    const std::vector<RemoteSymbol> symbols = remoteFieldSymbols(spec, remotes);
    return std::ranges::any_of(symbols, [&](const RemoteSymbol& s) { return s.name == value; });
}

std::string remoteNameProblem(const FieldSpec& spec, std::string_view value, const std::vector<RemoteSymbol>& remotes)
{
    const std::string role = remoteRole(spec);
    const std::string what = role == "any" ? "any" : role == "indicator" ? "indicator" : spec.valueKind.empty() ? "control" : spec.valueKind;
    if (value.empty())
        return i18n::tr("blockFields.remotePick." + what);
    if (remoteNameDefined(spec, value, remotes))
        return {};
    // A control of that name with another kind of value: the wrong reporter block.
    if (!spec.valueKind.empty())
    {
        const auto other = std::ranges::find_if(remotes, [&](const RemoteSymbol& s) { return (role == "any" || s.role == role) && s.name == value; });
        if (other != remotes.end() && remoteValueKind(other->type) != spec.valueKind)
            return i18n::tr("blockFields.remoteWrongKind." + remoteValueKind(other->type), {{"name", std::string(value)}});
    }
    return i18n::tr("blockFields.remoteMissing." + what, {{"name", std::string(value)}});
}

void updateWarnings(Workspace& workspace)
{
    const FieldProviders& providers = workspace.providers();
    for (Block* block : allBlocks(workspace))
    {
        const BlockType* type = block->definition();
        if (!type)
            continue;
        std::vector<std::string> warnings;
        // Kept from applyMoveRules().
        if (block->type() == "controls_flow_statements" || block->type() == "procedures_ifreturn")
            continue;
        if (type->hasExtension("net_name_warning"))
        {
            const std::string name = block->fieldValue("NAME");
            if (name.empty())
                warnings.push_back(i18n::tr("blockFields.messageNameEmpty"));
            else if (name.size() > 32)
                warnings.push_back(i18n::tr("blockFields.messageNameLong", {{"max", 32}}));
        }
        if (type->hasExtension("net_event_reporter_warning") && !insideType(*block, "net_on_message"))
            warnings.push_back(i18n::tr("blockFields.insideMessage"));
        if (type->hasExtension("scene_event_reporter_warning") && !insideType(*block, "scene_on_event"))
            warnings.push_back(i18n::tr("blockFields.insideEvent"));
        if (type->hasExtension("scene_ref_warning") && providers.scenes)
        {
            const Field* f = block->field("SCENE") ? block->field("SCENE") : block->field("WIDGET");
            if (f && f->spec())
                if (std::string problem = sceneRefProblem(workspace.library(), *f->spec(), f->value(), providers.scenes()); !problem.empty())
                    warnings.push_back(std::move(problem));
        }
        if (type->hasExtension("remote_name_warning") && providers.remotes)
            if (const Field* f = block->field("NAME"); f && f->kind() == FieldKind::RemoteName && f->spec())
                if (std::string problem = remoteNameProblem(*f->spec(), f->value(), providers.remotes()); !problem.empty())
                    warnings.push_back(std::move(problem));
        if (type->hasExtension("pin_on_board_warning"))
        {
            if (const Field* pin = block->field("PIN"))
            {
                const bool adc = pin->spec() && pin->spec()->adc;
                bool onBoard = false;
                if (providers.pins)
                    for (const auto& [gpio, label] : providers.pins(adc))
                        onBoard = onBoard || std::to_string(gpio) == pin->value();
                else
                {
                    const int gpio = std::atoi(pin->value().c_str());
                    onBoard = gpio >= (adc ? 1 : 0) && gpio <= (adc ? 20 : 48);
                }
                if (!onBoard)
                    warnings.push_back(i18n::tr(adc ? "blockFields.notAnalogPin" : "blockFields.notBoardPin", {{"pin", pin->value()}}));
            }
        }
        // The web app's board warning (BlocklyView.tsx): blocks the file's board can't run.
        if (providers.board && !block->isShadow())
            if (std::string warning = boardWarning(workspace.library(), block->type(), &*providers.board); !warning.empty())
                warnings.push_back(std::move(warning));
        block->setWarning(join(warnings));
    }
}

} // namespace b2op::blocks
