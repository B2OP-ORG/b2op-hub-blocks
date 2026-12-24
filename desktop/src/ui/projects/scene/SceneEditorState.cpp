#include "SceneEditorState.h"

#include "base/Files.h"
#include "base/Json.h"
#include "base/Log.h"
#include "base/Strings.h"

#include <algorithm>

namespace b2op::ui
{

using base::Json;

namespace
{

constexpr std::size_t kHistoryLimit = 200;
constexpr auto kCoalesce = std::chrono::seconds(1);

const std::set<std::string> kNone;

Json columnJson(const SceneEditorState::Column& c)
{
    return {{"groups", c.groups}, {"shares", c.shares}, {"width", c.width}};
}

/// A column from the file, with only known parts, each once.
SceneEditorState::Column readColumn(const Json& j, const std::vector<std::string>& parts, std::set<std::string>& seen)
{
    SceneEditorState::Column c;
    if (!j.is_object())
        return c;
    c.width = std::clamp(j.value("width", 240.0f), 120.0f, 800.0f);
    const Json groups = j.value("groups", Json::array());
    const Json shares = j.value("shares", Json::array());
    for (std::size_t i = 0; groups.is_array() && i < groups.size(); ++i)
    {
        std::vector<std::string> group;
        if (groups[i].is_array())
            for (const Json& part : groups[i])
                if (part.is_string() && std::ranges::find(parts, part.get<std::string>()) != parts.end() &&
                    seen.insert(part.get<std::string>()).second)
                    group.push_back(part.get<std::string>());
        if (group.empty())
            continue;
        c.groups.push_back(std::move(group));
        c.shares.push_back(shares.is_array() && i < shares.size() && shares[i].is_number() ? std::clamp(shares[i].get<float>(), 0.05f, 1.0f) : 1.0f);
    }
    return c;
}

} // namespace

SceneEditorState::SceneEditorState(std::filesystem::path file) : SceneEditorState(std::move(file), sceneParts(), defaultLayout()) {}

SceneEditorState::SceneEditorState(std::filesystem::path file, std::vector<std::string> parts, Layout defaults)
    : m_file(std::move(file)), m_parts(std::move(parts)), m_defaults(std::move(defaults)), m_layout(m_defaults)
{
    load();
}

const std::vector<std::string>& SceneEditorState::sceneParts()
{
    static const std::vector<std::string> ids = {"outline", "palette", "properties"};
    return ids;
}

SceneEditorState::Layout SceneEditorState::defaultLayout()
{
    Layout l;
    l.left.groups = {{"outline"}, {"palette"}};
    l.left.shares = {0.45f, 0.55f};
    l.left.width = 230;
    l.right.groups = {{"properties"}};
    l.right.shares = {1};
    l.right.width = 270;
    return l;
}

void SceneEditorState::setLayout(Layout layout)
{
    if (layout == m_layout)
        return;
    m_layout = std::move(layout);
    ++m_layoutVersion;
    save();
}

void SceneEditorState::setOpen(const std::string& part, bool open)
{
    Layout l = m_layout;
    if (open)
        l.closed.erase(part);
    else
        l.closed.insert(part);
    setLayout(std::move(l));
}

const std::set<std::string>& SceneEditorState::hidden(const std::string& file) const
{
    const auto it = m_hidden.find(file);
    return it == m_hidden.end() ? kNone : it->second;
}

const std::set<std::string>& SceneEditorState::locked(const std::string& file) const
{
    const auto it = m_locked.find(file);
    return it == m_locked.end() ? kNone : it->second;
}

void SceneEditorState::setHidden(const std::string& file, const std::string& uid, bool hidden)
{
    std::set<std::string>& set = m_hidden[file];
    if (hidden ? set.insert(uid).second : set.erase(uid) > 0)
        save();
}

void SceneEditorState::setLocked(const std::string& file, const std::string& uid, bool locked)
{
    std::set<std::string>& set = m_locked[file];
    if (locked ? set.insert(uid).second : set.erase(uid) > 0)
        save();
}

std::string SceneEditorState::key(const std::filesystem::path& folder, const std::string& path)
{
    return base::pathToUtf8(folder) + "|" + path;
}

void SceneEditorState::load()
{
    if (m_file.empty())
        return;
    const base::Result<Json> j = base::readJsonFile(m_file);
    if (!j || !j->is_object())
        return;
    if (const Json layout = j->value("layout", Json()); layout.is_object())
    {
        std::set<std::string> seen;
        Layout l;
        l.left = readColumn(layout.value("left", Json()), m_parts, seen);
        l.right = readColumn(layout.value("right", Json()), m_parts, seen);
        for (const Json& c : layout.value("closed", Json::array()))
            if (c.is_string())
                l.closed.insert(c.get<std::string>());
        // A part the file doesn't place goes where it is by default.
        for (const std::string& part : m_parts)
            if (!seen.contains(part))
            {
                const bool right = std::ranges::any_of(m_defaults.right.groups, [&](const auto& g) { return std::ranges::find(g, part) != g.end(); });
                Column& column = right ? l.right : l.left;
                column.groups.push_back({part});
                column.shares.push_back(0.5f);
            }
        m_layout = std::move(l);
    }
    const auto marks = [&](const char* name, std::map<std::string, std::set<std::string>>& into) {
        const Json files = j->value(name, Json::object());
        if (!files.is_object())
            return;
        for (const auto& [file, uids] : files.items())
            if (uids.is_array())
                for (const Json& uid : uids)
                    if (uid.is_string())
                        into[file].insert(uid.get<std::string>());
    };
    marks("hidden", m_hidden);
    marks("locked", m_locked);
}

void SceneEditorState::save() const
{
    if (m_file.empty())
        return;
    Json j = Json::object();
    j["layout"] = {{"left", columnJson(m_layout.left)}, {"right", columnJson(m_layout.right)}, {"closed", m_layout.closed}};
    const auto marks = [](const std::map<std::string, std::set<std::string>>& from) {
        Json out = Json::object();
        for (const auto& [file, uids] : from)
            if (!uids.empty())
                out[file] = uids;
        return out;
    };
    j["hidden"] = marks(m_hidden);
    j["locked"] = marks(m_locked);
    if (const base::Result<> written = base::writeJsonFile(m_file, j); !written)
        base::log::warning("scene editor state not saved: {}", written.error().detail);
}

// ── History ──────────────────────────────────────────────────────────────────────────────────

void SceneEditorState::History::record(Snapshot before, const std::optional<std::string>& coalesce)
{
    const auto now = std::chrono::steady_clock::now();
    const bool merge = coalesce && coalesce == m_lastKey && now - m_lastAt < kCoalesce && !m_past.empty() && m_future.empty();
    m_lastKey = coalesce;
    m_lastAt = now;
    if (merge)
        return;
    m_past.push_back(std::move(before));
    if (m_past.size() > kHistoryLimit)
        m_past.erase(m_past.begin());
    m_future.clear();
}

std::optional<SceneEditorState::Snapshot> SceneEditorState::History::undo(Snapshot current)
{
    if (m_past.empty())
        return std::nullopt;
    Snapshot prev = std::move(m_past.back());
    m_past.pop_back();
    m_future.push_back(std::move(current));
    m_lastKey.reset();
    return prev;
}

std::optional<SceneEditorState::Snapshot> SceneEditorState::History::redo(Snapshot current)
{
    if (m_future.empty())
        return std::nullopt;
    Snapshot next = std::move(m_future.back());
    m_future.pop_back();
    m_past.push_back(std::move(current));
    m_lastKey.reset();
    return next;
}

} // namespace b2op::ui
