#include "project/Undo.h"

#include <algorithm>

namespace b2op::project
{

std::optional<TextEdit> diffText(std::string_view before, std::string_view after)
{
    if (before == after)
        return std::nullopt;
    std::size_t prefix = 0;
    const std::size_t shorter = std::min(before.size(), after.size());
    while (prefix < shorter && before[prefix] == after[prefix])
        ++prefix;
    std::size_t suffix = 0;
    while (suffix < shorter - prefix && before[before.size() - 1 - suffix] == after[after.size() - 1 - suffix])
        ++suffix;
    // Never split a UTF-8 character.
    while (prefix > 0 && prefix < before.size() && (static_cast<unsigned char>(before[prefix]) & 0xc0) == 0x80)
        --prefix;
    while (suffix > 0 && (static_cast<unsigned char>(before[before.size() - suffix]) & 0xc0) == 0x80)
        --suffix;
    return TextEdit{prefix, std::string(before.substr(prefix, before.size() - prefix - suffix)),
                    std::string(after.substr(prefix, after.size() - prefix - suffix))};
}

void UndoHistory::record(std::string_view before, std::string_view after, bool merge, Clock::time_point now)
{
    std::optional<TextEdit> edit = diffText(before, after);
    if (!edit)
        return;
    m_steps.resize(m_position);
    if (merge && !m_sealed && !m_steps.empty() && now - m_steps.back().time < kMergeTime)
    {
        m_steps.back().edits.push_back(std::move(*edit));
        m_steps.back().time = now;
    }
    else
    {
        m_steps.push_back({{std::move(*edit)}, now});
        if (m_steps.size() > kMaxSteps)
            m_steps.erase(m_steps.begin());
    }
    m_position = m_steps.size();
    m_sealed = !merge;
}

std::optional<std::size_t> UndoHistory::undo(std::string& text)
{
    if (!canUndo())
        return std::nullopt;
    const Step& step = m_steps[--m_position];
    std::size_t cursor = 0;
    for (auto edit = step.edits.rbegin(); edit != step.edits.rend(); ++edit)
    {
        if (edit->at + edit->inserted.size() > text.size())
            break; // the text changed in another way: give up
        text.replace(edit->at, edit->inserted.size(), edit->removed);
        cursor = edit->at + edit->removed.size();
    }
    m_sealed = true;
    return cursor;
}

std::optional<std::size_t> UndoHistory::redo(std::string& text)
{
    if (!canRedo())
        return std::nullopt;
    const Step& step = m_steps[m_position++];
    std::size_t cursor = 0;
    for (const TextEdit& edit : step.edits)
    {
        if (edit.at + edit.removed.size() > text.size())
            break;
        text.replace(edit.at, edit.removed.size(), edit.inserted);
        cursor = edit.at + edit.inserted.size();
    }
    m_sealed = true;
    return cursor;
}

void UndoHistory::clear()
{
    m_steps.clear();
    m_position = 0;
    m_sealed = true;
}

} // namespace b2op::project
