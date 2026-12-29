#include "HubFileSteps.h"

#include "base/Log.h"
#include "device/ErrorKeys.h"

#include <algorithm>
#include <utility>

namespace b2op::ui
{

using base::Result;
using device::DirEntry;
using device::HubClient;
using undo::Direction;

namespace
{

bool isSameName(std::string_view a, std::string_view b, bool onCard)
{
    if (!onCard)
        return a == b;
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    return std::ranges::equal(a, b, {}, lower, lower);
}

bool isOnCard(std::string_view path)
{
    return path.starts_with("/sd/");
}

std::unexpected<base::Error> taken(const std::string& path)
{
    return base::fail(device::errors::kNameTaken, path + ": exists");
}

/// Brings something back that had to go for a change that then failed. Nothing can be done if
/// this fails too; the file stays in the trash, where the user finds it.
void bringBack(HubClient& client, const std::string& item, const std::string& path)
{
    if (const Result<std::string> back = client.restoreFromTrash(item, path); !back)
        base::log::warning("{} stays in the hub's trash: {}", path, back.error().detail);
}

} // namespace

Result<std::optional<DirEntry>> findOnHub(HubClient& client, const std::string& path)
{
    const std::size_t slash = path.rfind('/');
    const std::string folder = slash == 0 || slash == std::string::npos ? "/" : path.substr(0, slash);
    const Result<std::vector<DirEntry>> entries = client.listFolder(folder);
    if (!entries)
    {
        if (entries.error().key == device::errors::kHub)
            return std::nullopt; // no such folder
        return base::fail(entries.error());
    }
    const std::string_view name = std::string_view(path).substr(slash + 1);
    const auto found = std::ranges::find_if(
        *entries, [&](const DirEntry& entry) { return isSameName(entry.name, name, isOnCard(path)); });
    return found == entries->end() ? std::nullopt : std::optional(*found);
}

// ── Moving ───────────────────────────────────────────────────────────────────────────────

Result<> HubMoveStep::work(HubClient& client, Direction direction, const std::stop_token&, const HubClient::Progress&)
{
    const std::string& from = direction == Direction::Forward ? m_from : m_to;
    const std::string& to = direction == Direction::Forward ? m_to : m_from;
    // The hub's flash would replace a file without a word. Only upper and lower case may change.
    if (!isSameName(from, to, isOnCard(from) && isOnCard(to)))
    {
        const Result<std::optional<DirEntry>> there = findOnHub(client, to);
        if (!there)
            return base::fail(there.error());
        if (*there)
            return taken(to);
    }
    return client.move(from, to);
}

// ── Creating and deleting ────────────────────────────────────────────────────────────────

std::shared_ptr<HubEntryStep> HubEntryStep::created(Perform perform, std::string path, Make make, bool replaces)
{
    auto step = std::make_shared<HubEntryStep>(std::move(perform), Kind::Created, std::move(path));
    step->m_make = std::move(make);
    step->m_replaces = replaces;
    return step;
}

std::shared_ptr<HubEntryStep> HubEntryStep::deleted(Perform perform, std::string path)
{
    return std::make_shared<HubEntryStep>(std::move(perform), Kind::Deleted, std::move(path));
}

std::shared_ptr<HubEntryStep> HubEntryStep::restored(Perform perform, std::string path, std::string item)
{
    auto step = std::make_shared<HubEntryStep>(std::move(perform), Kind::Created, std::move(path));
    step->m_item = std::move(item);
    return step;
}

Result<> HubEntryStep::work(HubClient& client, Direction direction, const std::stop_token& stop,
                            const HubClient::Progress& progress)
{
    if (!appears(direction))
        return takeAway(client, stop, progress);
    return m_make ? makeFirst(client, stop, progress) : putThere(client, stop, progress);
}

Result<> HubEntryStep::makeFirst(HubClient& client, const std::stop_token& stop, const HubClient::Progress& progress)
{
    const Result<std::optional<DirEntry>> there = findOnHub(client, m_path);
    if (!there)
        return base::fail(there.error());
    if (*there)
    {
        if (!m_replaces || (*there)->isFolder)
            return taken(m_path);
        if (client.supports(device::Kind::Trash))
        {
            Result<std::string> former = client.moveToTrash(m_path, stop);
            if (!former)
                return base::fail(std::move(former.error()));
            m_former = std::move(*former);
            m_hadFormer = true;
        }
    }
    Result<> made = m_make(client, stop, progress);
    if (!made && m_hadFormer)
        bringBack(client, m_former, m_path);
    if (made)
        m_make = nullptr;
    return made;
}

Result<> HubEntryStep::putThere(HubClient& client, const std::stop_token& stop, const HubClient::Progress& progress)
{
    if (m_hadFormer)
    {
        Result<std::string> former = client.moveToTrash(m_path, stop);
        if (!former)
            return base::fail(std::move(former.error()));
        m_former = std::move(*former);
    }
    const Result<std::string> back = client.restoreFromTrash(m_item, m_path, stop, progress);
    if (back)
        return {};
    if (m_hadFormer)
        bringBack(client, m_former, m_path);
    return base::fail(back.error());
}

Result<> HubEntryStep::takeAway(HubClient& client, const std::stop_token& stop, const HubClient::Progress& progress)
{
    Result<std::string> item = client.moveToTrash(m_path, stop, progress);
    if (!item)
        return base::fail(std::move(item.error()));
    m_item = std::move(*item);
    if (!m_hadFormer)
        return {};
    const Result<std::string> back = client.restoreFromTrash(m_former, m_path, stop, progress);
    if (back)
        return {};
    bringBack(client, m_item, m_path);
    return base::fail(back.error());
}

} // namespace b2op::ui
