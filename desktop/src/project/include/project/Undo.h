#pragma once

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace b2op::project
{

/// One change of a text: at byte `at`, `removed` was replaced by `inserted`.
struct TextEdit
{
    std::size_t at = 0;
    std::string removed;
    std::string inserted;
};

/// The smallest edit that turns `before` into `after`; nothing if they are equal.
std::optional<TextEdit> diffText(std::string_view before, std::string_view after);

/// Undo and redo of one document. Edits that come quickly one after the other, such as typing,
/// are undone together.
class UndoHistory
{
  public:
    using Clock = std::chrono::steady_clock;

    /// `before` became `after`. `merge` allows joining the step before, if that was recent.
    void record(std::string_view before, std::string_view after, bool merge = true, Clock::time_point now = Clock::now());
    /// Takes back the last step on `text`. Returns where the cursor goes, or nothing.
    std::optional<std::size_t> undo(std::string& text);
    std::optional<std::size_t> redo(std::string& text);
    bool canUndo() const { return m_position > 0; }
    bool canRedo() const { return m_position < m_steps.size(); }
    /// The next edit starts a step of its own.
    void seal() { m_sealed = true; }
    void clear();

    static constexpr std::size_t kMaxSteps = 1000;
    static constexpr std::chrono::milliseconds kMergeTime{1000};

  private:
    struct Step
    {
        std::vector<TextEdit> edits;
        Clock::time_point time;
    };
    std::vector<Step> m_steps;
    std::size_t m_position = 0;
    bool m_sealed = true;
};

} // namespace b2op::project
