#pragma once

#include "blocks/Model.h"
#include "undo/Store.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Changes of a workspace as small reversible events, grouped per user action, as Blockly's
// events and event groups. Undo runs a group backwards, redo forwards.
namespace b2op::blocks
{

/// Where a block is: plugged into an input of a parent (or below it, `input` empty), or a
/// stack's first block at `position`.
struct Place
{
    std::string parentId;
    std::string input;
    Point position;

    bool isTop() const { return parentId.empty(); }
    friend bool operator==(const Place& a, const Place& b)
    {
        return a.parentId == b.parentId && a.input == b.input && a.position.x == b.position.x && a.position.y == b.position.y;
    }
};

struct Event
{
    enum class Type
    {
        /// A block with everything below it came; `after` is its JSON.
        Create,
        /// A stack's first block went with everything below it; `before` is its JSON.
        Delete,
        Move,
        /// A field (`name`) changed; values as saved.
        Field,
        /// The extra state changed (null for none).
        Mutation,
        Collapsed,
        Inline,
        /// `name` is the reason.
        Disabled,
        /// The block's comment, as its icon state or null.
        Comment,
        VariableCreate,
        VariableDelete,
        VariableRename,
        WorkspaceCommentCreate,
        WorkspaceCommentDelete,
        WorkspaceCommentChange,
        /// The shadow of input `name` (its saved state, null for none).
        Shadow,
    };
    Type type = Type::Move;
    /// Block, variable or comment.
    std::string id;
    std::string name;
    Json before;
    Json after;
    Place from;
    Place to;
};

/// Records what is done to a workspace: each group of events is a step in an undo scope, which
/// may hold steps of other kinds too. The steps go when this does.
class History
{
  public:
    /// In a scope of its own.
    History() : History(undo::Scope::create()) {}
    explicit History(std::shared_ptr<undo::Scope> scope) : m_scope(std::move(scope)) {}
    ~History();
    History(const History&) = delete;
    History& operator=(const History&) = delete;

    /// What the steps act on; null while there is none.
    void setWorkspace(Workspace* workspace) { m_workspace = workspace; }
    undo::Scope& scope() const { return *m_scope; }

    /// Starts a group; groups can nest, the outermost one counts.
    void begin();
    /// Ends it. A group without events is forgotten; one with events ends the redo steps.
    void end();
    bool inGroup() const { return m_depth > 0; }
    /// Opens the last group again to add events to it, as Blockly's listeners add theirs to
    /// the group they react to; end() closes it. False when the last step was an undo or redo.
    bool amend();
    void record(Event event);

    bool canUndo() const { return m_scope->canUndo(); }
    bool canRedo() const { return m_scope->canRedo(); }
    /// The last step of the scope; nothing is recorded meanwhile. Not within a group.
    bool undo() { return m_scope->undo(); }
    bool redo() { return m_scope->redo(); }
    /// Forgets the groups; other steps of the scope stay.
    void clear();

    /// Counts finished groups, undo and redo: changes when the program changed.
    std::uint64_t revision() const { return m_revision; }
    /// Events of the group being recorded, for tests.
    const std::vector<Event>& current() const { return m_current; }

    /// Puts a group together (RAII).
    class Group
    {
      public:
        explicit Group(History& history) : m_history(history) { m_history.begin(); }
        ~Group() { m_history.end(); }
        Group(const Group&) = delete;
        Group& operator=(const Group&) = delete;

      private:
        History& m_history;
    };

  private:
    class GroupStep;
    /// Runs a group backwards or forwards. False when that is not possible now.
    bool apply(const std::vector<Event>& group, bool forward);

    std::shared_ptr<undo::Scope> m_scope;
    Workspace* m_workspace = nullptr;
    std::vector<Event> m_current;
    int m_depth = 0;
    std::uint64_t m_revision = 0;
    bool m_lastWasEdit = false;
    bool m_amending = false;
};

/// Runs one event forwards or backwards. Recording is off meanwhile.
void applyEvent(Workspace& workspace, const Event& event, bool forward);
/// Where a block is now.
Place placeOf(const Block& block);
/// Puts a block (with everything below it) at a place.
void putAt(Workspace& workspace, Block& block, const Place& place);

} // namespace b2op::blocks
