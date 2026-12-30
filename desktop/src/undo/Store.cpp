#include "undo/Store.h"

#include <algorithm>
#include <utility>

namespace b2op::undo
{

// ── Scope ────────────────────────────────────────────────────────────────────────────────

void Scope::push(std::shared_ptr<Step> step)
{
    if (m_applying)
    {
        m_waiting.push_back(std::move(step));
        return;
    }
    m_steps.resize(m_position);
    m_steps.push_back(std::move(step));
    m_position = m_steps.size();
    trim();
}

void Scope::trim()
{
    std::size_t bytes = 0;
    std::size_t keep = 0;
    // The newest step always stays.
    for (auto step = m_steps.rbegin(); step != m_steps.rend(); ++step)
    {
        bytes += (*step)->size();
        if (keep > 0 && (bytes > kMaxBytes || keep >= kMaxSteps))
            break;
        ++keep;
    }
    const std::size_t drop = m_steps.size() - keep;
    m_steps.erase(m_steps.begin(), m_steps.begin() + static_cast<std::ptrdiff_t>(drop));
    m_position -= std::min(m_position, drop);
}

Step* Scope::newest() const
{
    return !m_applying && m_position > 0 && m_position == m_steps.size() ? m_steps.back().get() : nullptr;
}

bool Scope::apply(Direction direction)
{
    if (direction == Direction::Back ? !canUndo() : !canRedo())
        return false;
    m_applying = m_steps[direction == Direction::Back ? m_position - 1 : m_position];
    // Keeps the step alive when it is forgotten meanwhile.
    const std::shared_ptr<Step> step = m_applying;
    step->apply(direction, [weak = weak_from_this(), step = step.get(), direction](Outcome outcome) {
        if (const std::shared_ptr<Scope> self = weak.lock())
            self->finished(step, direction, outcome);
    });
    return true;
}

void Scope::finished(const Step* step, Direction direction, Outcome outcome)
{
    if (m_applying.get() != step)
        return; // called twice
    const std::shared_ptr<Step> alive = std::move(m_applying);
    m_applying.reset();
    // It may have been forgotten in the meantime.
    const auto found = std::ranges::find(m_steps, alive);
    if (found != m_steps.end())
    {
        const auto index = static_cast<std::size_t>(found - m_steps.begin());
        if (outcome == Outcome::Done)
            m_position = direction == Direction::Back ? index : index + 1;
        else if (outcome == Outcome::Dropped)
        {
            m_steps.erase(found);
            if (index < m_position)
                --m_position;
        }
    }
    for (std::shared_ptr<Step>& waiting : std::exchange(m_waiting, {}))
        push(std::move(waiting));
}

void Scope::clear()
{
    m_steps.clear();
    m_waiting.clear();
    m_position = 0;
}

void Scope::remove(const void* owner)
{
    const auto owned = [owner](const std::shared_ptr<Step>& step) { return step->owner() == owner; };
    const auto position = m_steps.begin() + static_cast<std::ptrdiff_t>(m_position);
    m_position -= static_cast<std::size_t>(std::count_if(m_steps.begin(), position, owned));
    std::erase_if(m_steps, owned);
    std::erase_if(m_waiting, owned);
}

// ── Store ────────────────────────────────────────────────────────────────────────────────

std::shared_ptr<Scope> Store::scope(const std::string& key)
{
    std::shared_ptr<Scope>& scope = m_scopes[key];
    if (!scope)
        scope = Scope::create();
    return scope;
}

std::shared_ptr<Scope> Store::find(std::string_view key) const
{
    const auto found = m_scopes.find(key);
    return found == m_scopes.end() ? nullptr : found->second;
}

void Store::rename(const std::string& from, const std::string& to)
{
    if (from == to)
        return;
    auto scope = m_scopes.extract(from);
    if (!scope)
        return;
    m_scopes.erase(to);
    scope.key() = to;
    m_scopes.insert(std::move(scope));
}

std::shared_ptr<Scope> Store::take(const std::string& key)
{
    const auto entry = m_scopes.extract(key);
    return entry ? entry.mapped() : nullptr;
}

void Store::put(const std::string& key, std::shared_ptr<Scope> scope)
{
    m_scopes[key] = std::move(scope);
}

void Store::forget(std::string_view prefix)
{
    std::erase_if(m_scopes, [prefix](const auto& entry) {
        if (!entry.first.starts_with(prefix))
            return false;
        entry.second->clear(); // an editor may still hold it
        return true;
    });
}

bool Store::canUndo() const
{
    const std::shared_ptr<Scope> scope = focused();
    return scope && scope->canUndo();
}

bool Store::canRedo() const
{
    const std::shared_ptr<Scope> scope = focused();
    return scope && scope->canRedo();
}

bool Store::undo()
{
    return canUndo() && focused()->undo();
}

bool Store::redo()
{
    return canRedo() && focused()->redo();
}

} // namespace b2op::undo
