#include "blocks/Events.h"

#include "Behaviours.h"
#include "blocks/Serialize.h"

#include <algorithm>

namespace b2op::blocks
{

// ── History ──────────────────────────────────────────────────────────────────────────────────

class History::GroupStep final : public undo::Step
{
  public:
    GroupStep(History& history, std::vector<Event> group) : events(std::move(group)), m_history(history) {}
    void apply(undo::Direction direction, Finish finish) override
    {
        finish(m_history.apply(events, direction == undo::Direction::Forward) ? undo::Outcome::Done : undo::Outcome::Kept);
    }
    const void* owner() const override { return &m_history; }

    std::vector<Event> events;

  private:
    History& m_history;
};

History::~History()
{
    m_scope->remove(this);
    if (m_depth > 0)
        m_scope->setHeld(false);
}

void History::begin()
{
    if (m_depth++ == 0)
        m_scope->setHeld(true);
}

bool History::amend()
{
    if (m_depth > 0 || !m_lastWasEdit)
        return false;
    auto* last = dynamic_cast<GroupStep*>(m_scope->newest());
    if (!last || last->owner() != this)
        return false;
    m_current = std::move(last->events);
    m_depth = 1;
    m_scope->setHeld(true);
    m_amending = true;
    return true;
}

void History::end()
{
    if (m_depth == 0)
        return;
    if (--m_depth > 0)
        return;
    m_scope->setHeld(false);
    if (m_amending)
    {
        // Back where it was; the program changed with the group already.
        m_amending = false;
        if (auto* last = dynamic_cast<GroupStep*>(m_scope->newest()))
            last->events = std::move(m_current);
        m_current.clear();
        return;
    }
    if (m_current.empty())
        return;
    m_lastWasEdit = true;
    m_scope->push(std::make_shared<GroupStep>(*this, std::move(m_current)));
    m_current.clear();
    ++m_revision;
}

void History::record(Event event)
{
    if (m_depth == 0)
        return;
    m_current.push_back(std::move(event));
}

bool History::apply(const std::vector<Event>& group, bool forward)
{
    if (!m_workspace || m_depth > 0)
        return false;
    {
        Workspace::Quiet quiet(*m_workspace);
        if (forward)
            for (const Event& event : group)
                applyEvent(*m_workspace, event, true);
        else
            for (auto it = group.rbegin(); it != group.rend(); ++it)
                applyEvent(*m_workspace, *it, false);
    }
    ++m_revision;
    m_lastWasEdit = false;
    return true;
}

void History::clear()
{
    m_scope->remove(this);
    m_current.clear();
    if (m_depth > 0)
        m_scope->setHeld(false);
    m_depth = 0;
    m_amending = false;
    m_lastWasEdit = false;
    ++m_revision;
}

// ── Places ───────────────────────────────────────────────────────────────────────────────────

Place placeOf(const Block& block)
{
    Place place;
    const Connection* up = block.parentConnection();
    if (!up)
    {
        place.position = block.position();
        return place;
    }
    const Block& parent = up->owner();
    place.parentId = parent.id();
    if (up->type() != ConnectionType::Next)
        for (const auto& input : parent.inputs())
            if (input->connection() == up)
                place.input = input->name();
    return place;
}

void putAt(Workspace& workspace, Block& block, const Place& place)
{
    if (block.parent())
        workspace.disconnect(block);
    if (place.isTop())
    {
        block.setPosition(place.position);
        return;
    }
    Block* parent = workspace.blockById(place.parentId);
    if (!parent)
        return;
    Connection* connection = nullptr;
    if (place.input.empty())
        connection = parent->next();
    else if (Input* input = parent->input(place.input))
        connection = input->connection();
    if (connection)
        workspace.connect(*connection, block);
}

// ── Events ───────────────────────────────────────────────────────────────────────────────────

namespace
{

std::optional<BlockComment> commentOf(const Json& state)
{
    if (!state.is_object())
        return std::nullopt;
    BlockComment comment;
    comment.text = state.value("text", "");
    comment.pinned = state.value("pinned", false);
    comment.width = state.value("width", 160.0);
    comment.height = state.value("height", 80.0);
    if (state.contains("x") && state.contains("y"))
        comment.position = Point{state["x"].get<double>(), state["y"].get<double>()};
    return comment;
}

WorkspaceComment workspaceCommentOf(const Json& state)
{
    WorkspaceComment c;
    c.id = state.value("id", "");
    c.text = state.value("text", "");
    c.position = {state.value("x", 0.0), state.value("y", 0.0)};
    c.width = state.value("width", 120.0);
    c.height = state.value("height", 100.0);
    c.collapsed = state.value("collapsed", false);
    c.editable = state.value("editable", true);
    c.movable = state.value("movable", true);
    c.deletable = state.value("deletable", true);
    return c;
}

void createBlock(Workspace& workspace, const Json& state)
{
    loadBlockState(workspace, state, nullptr, false);
}

void deleteBlock(Workspace& workspace, const std::string& id)
{
    if (Block* block = workspace.blockById(id))
    {
        if (block->parent())
            workspace.disconnect(*block);
        workspace.deleteBlock(*block);
    }
}

} // namespace

void applyEvent(Workspace& workspace, const Event& event, bool forward)
{
    using T = Event::Type;
    const Json& value = forward ? event.after : event.before;
    Block* block = workspace.blockById(event.id);
    switch (event.type)
    {
    case T::Create:
        if (forward)
            createBlock(workspace, event.after);
        else
            deleteBlock(workspace, event.id);
        break;
    case T::Delete:
        if (forward)
            deleteBlock(workspace, event.id);
        else
            createBlock(workspace, event.before);
        break;
    case T::Move:
        if (block)
            putAt(workspace, *block, forward ? event.to : event.from);
        break;
    case T::Field:
        if (block)
            block->setFieldValue(event.name, value);
        break;
    case T::Mutation:
        if (block)
            behaviour::loadExtraState(*block, value.is_null() ? Json::object() : value);
        break;
    case T::Collapsed:
        if (block)
            block->setCollapsed(value == true);
        break;
    case T::Inline:
        if (block)
            block->setInputsInline(value == true);
        break;
    case T::Disabled:
        if (block)
            block->setDisabledReason(value == true, event.name);
        break;
    case T::Comment:
        if (block)
            block->setComment(commentOf(value));
        break;
    case T::VariableCreate:
    case T::VariableDelete:
    {
        const bool add = (event.type == T::VariableCreate) == forward;
        const Json& state = event.type == T::VariableCreate ? event.after : event.before;
        if (add)
        {
            if (!workspace.variables().byId(event.id))
            {
                // Undoing a deletion puts it back where it was.
                Variable variable{state.value("name", ""), event.id, state.value("type", "")};
                if (const Json at = state.value("at", Json()); at.is_array() && at.size() == 2)
                    workspace.variables().add(std::move(variable), {at[0].get<std::size_t>(), at[1].get<std::size_t>()});
                else
                    workspace.variables().add(std::move(variable));
            }
        }
        else
            workspace.variables().remove(event.id);
        break;
    }
    case T::VariableRename:
        workspace.renameVariable(event.id, value.get<std::string>());
        break;
    case T::WorkspaceCommentCreate:
    case T::WorkspaceCommentDelete:
    {
        const bool add = (event.type == T::WorkspaceCommentCreate) == forward;
        auto& comments = workspace.comments();
        if (add)
        {
            const Json& state = event.type == T::WorkspaceCommentCreate ? event.after : event.before;
            const std::size_t at = std::min<std::size_t>(state.value("index", comments.size()), comments.size());
            comments.insert(comments.begin() + static_cast<std::ptrdiff_t>(at), workspaceCommentOf(state));
        }
        else
            std::erase_if(comments, [&](const WorkspaceComment& c) { return c.id == event.id; });
        break;
    }
    case T::Shadow:
        if (block)
            if (Input* input = block->input(event.name); input && input->connection())
                workspace.setShadowState(*input->connection(), value);
        break;
    case T::WorkspaceCommentChange:
        for (WorkspaceComment& c : workspace.comments())
            if (c.id == event.id)
                c = workspaceCommentOf(value);
        break;
    }
}

} // namespace b2op::blocks
