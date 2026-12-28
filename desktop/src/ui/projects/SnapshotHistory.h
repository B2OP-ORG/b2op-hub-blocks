#pragma once

#include "undo/Store.h"

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>

namespace b2op::ui
{

/// Undo for the visual editors (scenes, remote controllers), as the web app's editHistory.ts:
/// each step is the whole content of the file with the selection. The steps outlive the editor:
/// one that shows the file again later can go on with them.
class SnapshotHistory
{
  public:
    struct Snapshot
    {
        std::string content;
        std::set<std::string> selection;
    };
    /// The editor: what it shows, and showing something else (false: not now).
    using Read = std::function<Snapshot()>;
    using Write = std::function<bool(Snapshot)>;

    SnapshotHistory(Read read, Write write) : m_read(std::move(read)), m_write(std::move(write)) {}
    ~SnapshotHistory();
    SnapshotHistory(const SnapshotHistory&) = delete;
    SnapshotHistory& operator=(const SnapshotHistory&) = delete;

    /// The scope of the shown file.
    void setScope(std::shared_ptr<undo::Scope> scope);
    /// No undo for now: something else than editing is going on.
    void setHeld(bool held);

    /// Records an edit; `before` is what it replaces. Edits with the same `coalesce` key within
    /// a second are one step (nudges, a colour being picked).
    void record(Snapshot before, const std::optional<std::string>& coalesce = std::nullopt);
    bool canUndo() const { return m_scope && m_scope->canUndo(); }
    bool canRedo() const { return m_scope && m_scope->canRedo(); }
    void undo();
    void redo();

  private:
    /// Shared by the steps of a scope: the editor that shows the file now.
    struct Target
    {
        const SnapshotHistory* editor = nullptr;
        std::optional<std::string> lastKey;
        std::chrono::steady_clock::time_point lastAt;
    };
    class SnapshotStep;
    void leave();

    Read m_read;
    Write m_write;
    std::shared_ptr<undo::Scope> m_scope;
    std::shared_ptr<Target> m_target;
};

} // namespace b2op::ui
