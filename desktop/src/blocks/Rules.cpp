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
