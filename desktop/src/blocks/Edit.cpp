#include "blocks/Edit.h"

#include "Behaviours.h"
#include "blocks/Checks.h"
#include "blocks/Serialize.h"

#include <algorithm>

namespace b2op::blocks
{

namespace
{

Json commentJson(const std::optional<BlockComment>& comment)
{
    if (!comment)
        return nullptr;
    Json state = Json{{"text", comment->text}, {"pinned", comment->pinned}, {"height", comment->height}, {"width", comment->width}};
    if (comment->position)
    {
        state["x"] = comment->position->x;
        state["y"] = comment->position->y;
    }
    return state;
}

bool isProcedureDefinition(const Block& block)
{
    return block.type() == "procedures_defnoreturn" || block.type() == "procedures_defreturn";
}

} // namespace

bool isShapeButton(const Block& block, const Input& input, const Field& field)
{
    return behaviour::isButton(block, input, field);
}

Json extraStateOf(const Block& block)
{
    return behaviour::hasExtraState(block) ? behaviour::saveExtraState(block) : Json();
}

void applyExtraState(Block& block, const Json& state)
{
    if (behaviour::hasExtraState(block))
        behaviour::loadExtraState(block, state);
}

Connection* onlyValueConnection(const Block& block)
{
    Connection* found = nullptr;
    for (const auto& input : block.inputs())
    {
        Connection* connection = input->connection();
        if (connection && connection->type() == ConnectionType::Value)
        {
            if (found)
                return nullptr;
            found = connection;
        }
    }
    return found;
}

Connection* lastConnectionInStack(Block& block)
{
    Block* last = &block;
    while (Block* next = last->nextBlock())
        last = next;
    return last->next();
}

Edits::Edits(Workspace& workspace, History& history) : m_workspace(workspace), m_history(history)
{
    m_workspace.setHistory(&m_history);
    m_history.setWorkspace(&m_workspace);
}

Edits::~Edits()
{
    if (m_workspace.history() == &m_history)
    {
        m_workspace.setHistory(nullptr);
        m_history.setWorkspace(nullptr);
    }
}

Block& Edits::create(const Json& state, Point at)
{
    History::Group group(m_history);
    Json placed = state;
    placed["x"] = at.x;
    placed["y"] = at.y;
    // The blocks come as one event; variables they make are events of their own.
    std::vector<std::string> known;
    for (const Variable* v : m_workspace.variables().all())
        known.push_back(v->id);
    Block* block = nullptr;
    {
        Workspace::Quiet quiet(m_workspace);
        block = &loadBlockState(m_workspace, placed, nullptr, false);
    }
    for (const Variable* v : m_workspace.variables().all())
        if (std::ranges::find(known, v->id) == known.end())
            m_workspace.record({Event::Type::VariableCreate, v->id, {}, nullptr, Json{{"name", v->name}, {"type", v->type}}});
    block->setPosition(at);
    m_workspace.record({Event::Type::Create, block->id(), {}, nullptr, saveBlockState(*block, true, true)});
    return *block;
}

void Edits::moveTo(Block& top, Point at)
{
    if (top.parent())
        return;
    const Place from = placeOf(top);
    if (from.position.x == at.x && from.position.y == at.y)
        return;
    History::Group group(m_history);
    top.setPosition(at);
    Event move{Event::Type::Move, top.id()};
    move.from = from;
    move.to = placeOf(top);
    m_workspace.record(std::move(move));
}

bool Edits::connect(Block& child, Connection& connection)
{
    Connection* own = connection.type() == ConnectionType::Value ? child.output() : child.previous();
    if (!own || !canConnect(connection, *own))
        return false;
    History::Group group(m_history);
    if (child.parent())
        m_workspace.disconnect(child);
    // What was in the way gets a new place: below the new blocks if it fits there (Blockly's
    // orphan handling), else a stack of its own.
    Block* orphan = connection.target() && !connection.target()->isShadow() ? connection.target() : nullptr;
    if (orphan)
        m_workspace.disconnect(*orphan);
    m_workspace.connect(connection, child);
    if (orphan)
    {
        Connection* home = nullptr;
        if (connection.type() == ConnectionType::Value)
        {
            // Down a row of blocks with exactly one input that takes it (getConnectionForOrphanedOutput).
            Block* at = &child;
            while (at)
            {
                Connection* single = nullptr;
                int count = 0;
                for (const auto& input : at->inputs())
                    if (input->connection() && orphan->output() && canConnect(*input->connection(), *orphan->output()))
                    {
                        single = input->connection();
                        ++count;
                    }
                if (count != 1)
                    break;
                Block* inside = single->target();
                if (!inside || inside->isShadow())
                {
                    home = single;
                    break;
                }
                at = inside;
            }
        }
        else if (orphan->previous())
        {
            Connection* last = lastConnectionInStack(child);
            if (last && canConnect(*last, *orphan->previous()))
                home = last;
        }
        if (home)
            m_workspace.connect(*home, *orphan);
    }
    return true;
}

void Edits::unplug(Block& block, bool heal)
{
    History::Group group(m_history);
    if (block.output())
    {
        Connection* parent = block.output()->target() ? block.parentConnection() : nullptr;
        if (parent)
            m_workspace.disconnect(block);
        if (!parent || !heal)
            return;
        Connection* own = onlyValueConnection(block);
        Block* child = own ? own->target() : nullptr;
        if (!child || child->isShadow())
            return;
        m_workspace.disconnect(*child);
        if (child->output() && canConnect(*parent, *child->output()))
            m_workspace.connect(*parent, *child);
        return;
    }
    if (!block.previous())
        return;
    Connection* above = block.previous()->target() ? block.parentConnection() : nullptr;
    if (above)
        m_workspace.disconnect(block);
    if (!heal)
        return;
    Block* next = block.nextBlock();
    while (next && (next->isShadow() || !next->isMovable()))
        next = next->nextBlock();
    if (!next)
        return;
    m_workspace.disconnect(*next);
    if (above && next->previous() && canConnect(*above, *next->previous()))
        m_workspace.connect(*above, *next);
}

void Edits::remove(Block& block, bool heal)
{
    if (block.isShadow())
        return;
    History::Group group(m_history);
    unplug(block, heal);
    m_workspace.record({Event::Type::Delete, block.id(), {}, saveBlockState(block, true, true), nullptr});
    m_workspace.deleteBlock(block);
}

bool Edits::setField(Block& block, std::string_view name, const Json& value)
{
    const Field* field = block.field(name);
    if (!field || !field->isSerializable())
        return false;
    History::Group group(m_history);
    const auto saved = [&]() -> Json {
        const Field* f = block.field(name);
        if (!f)
            return nullptr;
        if (f->kind() == FieldKind::Number)
            return f->number();
        return f->value();
    };
    const Json before = saved();
    if (!block.setFieldValue(name, value))
        return false;
    const Json after = saved();
    if (before != after)
        m_workspace.record({Event::Type::Field, block.id(), std::string(name), before, after});
    return true;
}

bool Edits::click(Block& block, const Input& input, const Field& field)
{
    History::Group group(m_history);
    const Json before = behaviour::saveExtraState(block);
    if (!behaviour::click(block, input, field))
        return false;
    const Json after = behaviour::saveExtraState(block);
    if (before == after)
        return false;
    m_workspace.record({Event::Type::Mutation, block.id(), {}, before, after});
    return true;
}

void Edits::setCollapsed(Block& block, bool collapsed)
{
    if (block.isCollapsed() == collapsed)
        return;
    History::Group group(m_history);
    block.setCollapsed(collapsed);
    m_workspace.record({Event::Type::Collapsed, block.id(), {}, !collapsed, collapsed});
}

void Edits::setInline(Block& block, bool inline_)
{
    if (block.inputsInline() == inline_)
        return;
    History::Group group(m_history);
    const bool before = block.inputsInline();
    block.setInputsInline(inline_);
    m_workspace.record({Event::Type::Inline, block.id(), {}, before, inline_});
}

void Edits::setDisabled(Block& block, bool disabled, const std::string& reason)
{
    const auto& reasons = block.disabledReasons();
    const bool had = std::ranges::find(reasons, reason) != reasons.end();
    if (had == disabled)
        return;
    History::Group group(m_history);
    block.setDisabledReason(disabled, reason);
    m_workspace.record({Event::Type::Disabled, block.id(), reason, had, disabled});
}

void Edits::setComment(Block& block, std::optional<BlockComment> comment)
{
    const Json before = commentJson(block.comment());
    const Json after = commentJson(comment);
    if (before == after)
        return;
    History::Group group(m_history);
    block.setComment(std::move(comment));
    m_workspace.record({Event::Type::Comment, block.id(), {}, before, after});
}

std::vector<Block*> Edits::usesOf(std::string_view variableId) const
{
    std::vector<Block*> out;
    for (Block* top : m_workspace.topBlocks())
        top->forEachDescendant([&](Block& b) {
            if (b.isInsertionMarker())
                return;
            // Blockly's getVarModels(): variable fields, and a definition's parameters.
            bool uses = false;
            for (const auto& input : b.inputs())
                for (const auto& field : input->fields())
                    uses = uses || (field->kind() == FieldKind::Variable && field->value() == variableId);
            if (isProcedureDefinition(b))
                for (const Json& arg : b.state()["args"])
                    uses = uses || arg.value("varId", "") == variableId;
            if (uses)
                out.push_back(&b);
        });
    return out;
}

std::optional<std::string> Edits::parameterOf(std::string_view variableId) const
{
    for (Block* b : usesOf(variableId))
        if (isProcedureDefinition(*b))
            return b->fieldValue("NAME");
    return std::nullopt;
}

const Variable& Edits::createVariable(const std::string& name, const std::string& type)
{
    History::Group group(m_history);
    const Variable& variable = m_workspace.variables().add({name, m_workspace.newId(), type});
    m_workspace.record({Event::Type::VariableCreate, variable.id, {}, nullptr, Json{{"name", name}, {"type", type}}});
    m_workspace.changed(nullptr);
    return variable;
}

bool Edits::renameVariable(std::string_view id, const std::string& name)
{
    const Variable* variable = m_workspace.variables().byId(id);
    if (!variable || name.empty())
        return false;
    const Variable* other = m_workspace.variables().byName(name, variable->type);
    if (other && other->id != variable->id)
        return false;
    History::Group group(m_history);
    m_workspace.renameVariable(id, name);
    return true;
}

bool Edits::deleteVariable(std::string_view id)
{
    const Variable* variable = m_workspace.variables().byId(id);
    if (!variable || parameterOf(id))
        return false;
    History::Group group(m_history);
    Json state = Json{{"name", variable->name}, {"type", variable->type}};
    if (const auto place = m_workspace.variables().placeOf(id))
        state["at"] = Json::array({place->first, place->second});
    const std::string key(id);
    // By id: a use can go with an earlier one.
    std::vector<std::string> uses;
    for (Block* block : usesOf(key))
        uses.push_back(block->id());
    for (const std::string& use : uses)
        if (Block* block = m_workspace.blockById(use); block && !block->isShadow())
            remove(*block, true);
    m_workspace.record({Event::Type::VariableDelete, key, {}, state, nullptr});
    m_workspace.variables().remove(key);
    m_workspace.changed(nullptr);
    return true;
}

namespace
{

Json commentState(const WorkspaceComment& c)
{
    return Json{{"id", c.id},          {"text", c.text},     {"x", c.position.x},      {"y", c.position.y},
                {"width", c.width},    {"height", c.height}, {"collapsed", c.collapsed}, {"editable", c.editable},
                {"movable", c.movable}, {"deletable", c.deletable}};
}

} // namespace

void Edits::changeWorkspaceComment(const WorkspaceComment& comment)
{
    for (WorkspaceComment& c : m_workspace.comments())
    {
        if (c.id != comment.id)
            continue;
        const Json before = commentState(c);
        const Json after = commentState(comment);
        if (before == after)
            return;
        History::Group group(m_history);
        c = comment;
        m_workspace.record({Event::Type::WorkspaceCommentChange, c.id, {}, before, after});
        return;
    }
}

void Edits::removeWorkspaceComment(std::string_view id)
{
    auto& comments = m_workspace.comments();
    const auto it = std::ranges::find_if(comments, [&](const WorkspaceComment& c) { return c.id == id; });
    if (it == comments.end())
        return;
    History::Group group(m_history);
    Json state = commentState(*it);
    state["index"] = static_cast<std::size_t>(it - comments.begin());
    m_workspace.record({Event::Type::WorkspaceCommentDelete, it->id, {}, std::move(state), nullptr});
    comments.erase(it);
}

void Edits::addWorkspaceComment(WorkspaceComment comment)
{
    if (comment.id.empty())
        comment.id = m_workspace.newId();
    History::Group group(m_history);
    m_workspace.record({Event::Type::WorkspaceCommentCreate, comment.id, {}, nullptr, commentState(comment)});
    m_workspace.comments().push_back(std::move(comment));
}

} // namespace b2op::blocks
