#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <typeindex>
#include <vector>

// Undo for the whole program. Everything that can be undone is a Step in a Scope; a scope is
// what one view shows (a file, the project files, the files of a hub), so that undoing in an
// editor never touches a file action. The Store has all scopes and knows which view has the
// focus. Main thread only.
namespace b2op::undo
{

enum class Direction
{
    Back,
    Forward,
};

enum class Outcome
{
    Done,
    /// Not possible now; the step stays where it is and can be tried again.
    Kept,
    /// Not possible any more; the step is forgotten.
    Dropped,
};

/// One change that can be undone.
class Step
{
  public:
    using Finish = std::function<void(Outcome)>;

    virtual ~Step() = default;
    Step() = default;
    Step(const Step&) = delete;
    Step& operator=(const Step&) = delete;

    /// Takes the change back or makes it again. Calls `finish` once, now or later (for work on
    /// a hub); until then its scope does nothing else.
    virtual void apply(Direction direction, Finish finish) = 0;
    /// Translated, for menus and messages: "Delete main.py". May be empty.
    virtual std::string title() const { return {}; }
    /// Whoever must be there to apply it; see Scope::remove().
    virtual const void* owner() const { return nullptr; }
    /// Roughly the memory it holds, in bytes.
    virtual std::size_t size() const { return 0; }
};

/// The steps of one view, in the order they were made.
class Scope : public std::enable_shared_from_this<Scope>
{
  public:
    static constexpr std::size_t kMaxSteps = 1000;
    static constexpr std::size_t kMaxBytes = std::size_t{64} * 1024 * 1024;

    /// A scope outside of a store, for an editor that stands alone.
    static std::shared_ptr<Scope> create() { return std::make_shared<Scope>(); }

    /// A change was made. What was undone before cannot be made again after this.
    void push(std::shared_ptr<Step> step);
    /// The newest step, for adding to it. Null after an undo, or while one is going on.
    Step* newest() const;

    bool canUndo() const { return !m_applying && !m_held && m_position > 0; }
    bool canRedo() const { return !m_applying && !m_held && m_position < m_steps.size(); }
    /// The steps undo() and redo() would apply, or null.
    const Step* previous() const { return m_position > 0 ? m_steps[m_position - 1].get() : nullptr; }
    const Step* next() const { return m_position < m_steps.size() ? m_steps[m_position].get() : nullptr; }
    /// False when there is nothing to do. True says nothing about how it ends.
    bool undo() { return apply(Direction::Back); }
    bool redo() { return apply(Direction::Forward); }
    bool isApplying() const { return m_applying != nullptr; }

    void clear();
    /// Forgets the steps of an owner that goes away or starts again.
    void remove(const void* owner);

    /// The view is in the middle of something (a drag): no undo until it is over.
    void setHeld(bool held) { m_held = held; }
    bool isHeld() const { return m_held; }

    /// Something the steps of this scope share, made when it is first asked for.
    template <class T>
    std::shared_ptr<T> shared()
    {
        std::shared_ptr<void>& slot = m_shared[std::type_index(typeid(T))];
        if (!slot)
            slot = std::make_shared<T>();
        return std::static_pointer_cast<T>(slot);
    }

  private:
    bool apply(Direction direction);
    void finished(const Step* step, Direction direction, Outcome outcome);
    void trim();

    std::vector<std::shared_ptr<Step>> m_steps;
    /// Steps before it are done, those from it on are undone.
    std::size_t m_position = 0;
    std::shared_ptr<Step> m_applying;
    /// Made while another step was being applied.
    std::vector<std::shared_ptr<Step>> m_waiting;
    bool m_held = false;
    std::map<std::type_index, std::shared_ptr<void>> m_shared;
};

class Store
{
  public:
    /// The scope with this name; made when it is first asked for.
    std::shared_ptr<Scope> scope(const std::string& key);
    std::shared_ptr<Scope> find(std::string_view key) const;
    /// What the scope is about has another name now. A scope that had that name goes.
    void rename(const std::string& from, const std::string& to);
    /// Out of the store, with its steps, until put() brings it back. Null if there is none.
    std::shared_ptr<Scope> take(const std::string& key);
    /// Replaces a scope that has the name.
    void put(const std::string& key, std::shared_ptr<Scope> scope);
    /// Forgets the scopes whose names start with `prefix`, with their steps.
    void forget(std::string_view prefix);

    /// The view with the keyboard focus; null for one without undo.
    void focus(const std::shared_ptr<Scope>& scope) { m_focused = scope; }
    std::shared_ptr<Scope> focused() const { return m_focused.lock(); }
    /// The commands: they act on the view with the focus.
    bool canUndo() const;
    bool canRedo() const;
    bool undo();
    bool redo();

  private:
    std::map<std::string, std::shared_ptr<Scope>, std::less<>> m_scopes;
    std::weak_ptr<Scope> m_focused;
};

} // namespace b2op::undo
