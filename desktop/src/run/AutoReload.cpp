#include "run/AutoReload.h"

#include "project/Paths.h"

namespace b2op::run
{

namespace
{

std::optional<ReloadKind> kindOf(const project::Project& project, const project::ProjectFile& file)
{
    if (file.binary || !project::foldCase(file.path).ends_with(".py"))
        return std::nullopt;
    if (project::isSceneFile(file))
        return ReloadKind::Scenes;
    return project.mode(file) == project::FileMode::Blocks ? ReloadKind::Blocks : ReloadKind::Python;
}

} // namespace

AutoReload::Keys AutoReload::snapshot(const project::Project& project)
{
    Keys keys;
    for (const project::ProjectFile& file : project.files)
    {
        const std::optional<ReloadKind> kind = kindOf(project, file);
        if (!kind)
            continue;
        // Moving a block around changes only the header: no reload.
        const std::string key = *kind == ReloadKind::Blocks ? std::string(project::splitBlocksHeader(file.content).body)
                                                            : file.content;
        keys.emplace(file.path, Key{*kind, key});
    }
    return keys;
}

std::set<ReloadKind> AutoReload::kindsChanged(const Keys& keys) const
{
    std::set<ReloadKind> result;
    for (const auto& [path, key] : keys)
    {
        const auto old = m_baseline.find(path);
        if (old == m_baseline.end() || old->second.key != key.key)
            result.insert(key.kind);
    }
    for (const auto& [path, key] : m_baseline)
    {
        if (!keys.contains(path))
            result.insert(key.kind);
    }
    return result;
}

void AutoReload::clear()
{
    m_dirty.clear();
    m_timers.clear();
    m_left = false;
}

void AutoReload::started(const project::Project& project)
{
    m_baseline = snapshot(project);
    m_keys = m_baseline;
    m_watching = true;
    clear();
}

void AutoReload::stopped()
{
    m_watching = false;
    clear();
}

void AutoReload::changed(const project::Project& project, Clock::time_point now)
{
    Keys next = snapshot(project);
    const Keys old = std::exchange(m_keys, next);
    if (!m_watching)
        return;
    // Kinds edited just now…
    std::set<ReloadKind> touched;
    for (const auto& [path, key] : next)
    {
        const auto before = old.find(path);
        if (before == old.end() || before->second.key != key.key)
            touched.insert(key.kind);
    }
    for (const auto& [path, key] : old)
    {
        if (!next.contains(path))
            touched.insert(key.kind);
    }
    // …count only when they now differ from what runs: an edit that was undone is no change.
    const std::set<ReloadKind> differ = kindsChanged(next);
    for (const ReloadKind kind : touched)
    {
        const ReloadRule& rule = m_rules[static_cast<std::size_t>(kind)];
        if (!differ.contains(kind) || rule.mode == ReloadRule::Mode::Off)
        {
            m_dirty.erase(kind);
            m_timers.erase(kind);
            continue;
        }
        m_dirty.insert(kind);
        if (rule.mode == ReloadRule::Mode::Delay)
            m_timers[kind] = now + rule.delay;
    }
}

void AutoReload::focusLeft()
{
    for (const ReloadKind kind : m_dirty)
    {
        if (m_rules[static_cast<std::size_t>(kind)].mode == ReloadRule::Mode::Focus)
            m_left = true;
    }
}

bool AutoReload::due(bool busy, Clock::time_point now)
{
    if (!m_watching)
        return false;
    bool reload = false;
    for (auto it = m_timers.begin(); it != m_timers.end();)
    {
        if (it->second > now)
        {
            ++it;
            continue;
        }
        if (!m_dirty.contains(it->first) ||
            m_rules[static_cast<std::size_t>(it->first)].mode != ReloadRule::Mode::Delay)
        {
            it = m_timers.erase(it);
            continue;
        }
        if (busy)
            it->second = now + kRetry;
        else
            reload = true;
        ++it;
    }
    if (m_left)
    {
        if (busy)
            m_left = false; // the web app gives up too: the next focus change tries again
        else
            reload = true;
    }
    if (reload)
        clear();
    return reload;
}

std::optional<AutoReload::Clock::time_point> AutoReload::nextWake() const
{
    std::optional<Clock::time_point> wake;
    for (const auto& [kind, time] : m_timers)
        wake = wake ? std::min(*wake, time) : time;
    return wake;
}

std::vector<std::string> AutoReload::changedNames(const project::Project& project) const
{
    const Keys keys = snapshot(project);
    std::vector<std::string> names;
    for (const auto& [path, key] : keys)
    {
        const auto old = m_baseline.find(path);
        if (old == m_baseline.end() || old->second.key != key.key)
            names.push_back(path);
    }
    for (const auto& [path, key] : m_baseline)
    {
        if (!keys.contains(path))
            names.push_back(path + " (removed)");
    }
    return names;
}

} // namespace b2op::run
