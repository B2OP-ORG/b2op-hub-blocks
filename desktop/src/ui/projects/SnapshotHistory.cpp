#include "SnapshotHistory.h"

#include <utility>

namespace b2op::ui
{

namespace
{

constexpr auto kCoalesce = std::chrono::seconds(1);

} // namespace

class SnapshotHistory::SnapshotStep final : public undo::Step
{
  public:
    SnapshotStep(std::shared_ptr<Target> target, Snapshot other) : m_target(std::move(target)), m_other(std::move(other)) {}
    void apply(undo::Direction, Finish finish) override
    {
        const SnapshotHistory* editor = m_target->editor;
        if (!editor)
        {
            finish(undo::Outcome::Kept);
            return;
        }
        // Back and forward are the same: what is shown changes places with the other one.
        Snapshot current = editor->m_read();
        if (!editor->m_write(m_other))
        {
            finish(undo::Outcome::Kept);
            return;
        }
        m_other = std::move(current);
        m_target->lastKey.reset();
        finish(undo::Outcome::Done);
    }
    std::size_t size() const override { return m_other.content.size(); }

  private:
    std::shared_ptr<Target> m_target;
    Snapshot m_other;
};

SnapshotHistory::~SnapshotHistory()
{
    leave();
}

void SnapshotHistory::leave()
{
    if (m_scope)
        m_scope->setHeld(false);
    if (m_target && m_target->editor == this)
        m_target->editor = nullptr;
}

void SnapshotHistory::setScope(std::shared_ptr<undo::Scope> scope)
{
    if (scope == m_scope)
        return;
    leave();
    m_scope = std::move(scope);
    m_target = m_scope ? m_scope->shared<Target>() : nullptr;
    if (m_target)
        m_target->editor = this;
}

void SnapshotHistory::setHeld(bool held)
{
    if (m_scope)
        m_scope->setHeld(held);
}

void SnapshotHistory::record(Snapshot before, const std::optional<std::string>& coalesce)
{
    if (!m_scope)
        return;
    const auto now = std::chrono::steady_clock::now();
    const bool merge = coalesce && coalesce == m_target->lastKey && now - m_target->lastAt < kCoalesce &&
                       dynamic_cast<const SnapshotStep*>(m_scope->newest());
    m_target->lastKey = coalesce;
    m_target->lastAt = now;
    if (!merge)
        m_scope->push(std::make_shared<SnapshotStep>(m_target, std::move(before)));
}

void SnapshotHistory::undo()
{
    if (m_scope)
        m_scope->undo();
}

void SnapshotHistory::redo()
{
    if (m_scope)
        m_scope->redo();
}

} // namespace b2op::ui
