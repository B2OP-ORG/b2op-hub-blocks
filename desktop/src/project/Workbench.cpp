#include "project/Workbench.h"

#include "base/BuildInfo.h"
#include "base/Json.h"
#include "base/Log.h"
#include "base/Strings.h"
#include "i18n/Translations.h"
#include "project/ErrorKeys.h"
#include "project/Manifest.h"
#include "base/Files.h"
#include "project/Paths.h"

#include <fmt/format.h>

#include <algorithm>

namespace b2op::project
{

namespace fs = std::filesystem;
using base::Json;
using i18n::tr;

namespace
{

constexpr std::size_t kMaxRecent = 12;

long long secondsNow()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

bool sameFolder(const fs::path& a, const fs::path& b)
{
#ifdef _WIN32
    return foldCase(base::pathToUtf8(a)) == foldCase(base::pathToUtf8(b));
#else
    return a == b;
#endif
}

} // namespace

bool OpenProject::isFileDirty(const std::string& path) const
{
    const ProjectFile* file = m_project.file(path);
    if (!file)
        return false;
    const auto known = m_disk.written.find(path);
    return known == m_disk.written.end() || known->second != contentHash(file->content);
}

Workbench::Workbench(Needs needs) : m_needs(std::move(needs))
{
    m_needs.defaultWorkspace = realPath(m_needs.defaultWorkspace);
    const std::optional<fs::path> lastDefault = loadState();
    // A default workspace the user removed from the list stays away; a new one is shown.
    const bool listed =
        std::ranges::any_of(m_workspaces, [&](const fs::path& w) { return sameFolder(w, m_needs.defaultWorkspace); });
    if (!lastDefault)
        m_workspaces.insert(m_workspaces.begin(), m_needs.defaultWorkspace);
    else if (!listed && !sameFolder(*lastDefault, m_needs.defaultWorkspace))
        m_workspaces.push_back(m_needs.defaultWorkspace);
}

Workbench::~Workbench()
{
    saveAllNow();
    *m_self = nullptr;
    m_thread.waitIdle();
}

OpenProject& Workbench::require(int id) const
{
    OpenProject* open = find(id);
    if (!open)
        throw std::logic_error(fmt::format("no open project {}", id));
    return *open;
}

// ── Workspaces ───────────────────────────────────────────────────────────────────────────

void Workbench::setDefaultWorkspace(const fs::path& folder)
{
    const fs::path real = realPath(folder);
    if (sameFolder(real, m_needs.defaultWorkspace))
        return;
    m_needs.defaultWorkspace = real;
    m_listings.erase(real);
    if (std::ranges::none_of(m_workspaces, [&](const fs::path& w) { return sameFolder(w, real); }))
        m_workspaces.push_back(real);
    saveState();
}

bool Workbench::isDefaultWorkspace(const fs::path& folder) const
{
    return sameFolder(folder, m_needs.defaultWorkspace);
}

void Workbench::addWorkspace(const fs::path& folder)
{
    const fs::path real = realPath(folder);
    if (std::ranges::any_of(m_workspaces, [&](const fs::path& w) { return sameFolder(w, real); }))
        return;
    m_workspaces.push_back(real);
    m_listings.erase(real);
    saveState();
}

void Workbench::removeWorkspace(const fs::path& folder)
{
    std::erase_if(m_workspaces, [&](const fs::path& w) { return sameFolder(w, folder); });
    m_listings.erase(folder);
    saveState();
}

const std::vector<WorkspaceEntry>& Workbench::listing(const fs::path& workspace)
{
    const auto found = m_listings.find(workspace);
    if (found != m_listings.end())
        return found->second;
    std::error_code error;
    if (sameFolder(workspace, m_needs.defaultWorkspace))
        fs::create_directories(workspace, error);
    base::Result<std::vector<WorkspaceEntry>> entries = listWorkspace(workspace);
    return m_listings[workspace] = entries ? std::move(*entries) : std::vector<WorkspaceEntry>{};
}

void Workbench::refreshListings()
{
    m_listings.clear();
}

std::optional<fs::path> Workbench::workspaceOf(const fs::path& folder) const
{
    for (const fs::path& workspace : m_workspaces)
    {
        if (sameFolder(folder.parent_path(), workspace))
            return workspace;
    }
    return std::nullopt;
}

void Workbench::forgetRecent(const fs::path& folder)
{
    std::erase_if(m_recent, [&](const RecentProject& r) { return sameFolder(r.folder, folder); });
    saveState();
}

void Workbench::remember(const OpenProject& open)
{
    std::erase_if(m_recent, [&](const RecentProject& r) { return sameFolder(r.folder, open.m_folder); });
    m_recent.insert(m_recent.begin(), {open.m_folder, open.m_project.title, secondsNow()});
    if (m_recent.size() > kMaxRecent)
        m_recent.resize(kMaxRecent);
    saveState();
}

// ── State between sessions ───────────────────────────────────────────────────────────────

std::optional<fs::path> Workbench::loadState()
{
    if (m_needs.stateFile.empty())
        return std::nullopt;
    const base::Result<Json> state = base::readJsonFile(m_needs.stateFile);
    if (!state || !state->is_object())
        return std::nullopt;
    const auto paths = [&](const char* name) {
        std::vector<fs::path> result;
        if (state->contains(name) && (*state)[name].is_array())
        {
            for (const Json& entry : (*state)[name])
            {
                if (entry.is_string())
                    result.push_back(base::pathFromUtf8(entry.get<std::string>()));
            }
        }
        return result;
    };
    m_workspaces = paths("workspaces");
    m_lastOpen = paths("open");
    if (state->contains("recent") && (*state)["recent"].is_array())
    {
        for (const Json& entry : (*state)["recent"])
        {
            if (!entry.is_object() || !entry.contains("folder") || !entry["folder"].is_string())
                continue;
            m_recent.push_back({base::pathFromUtf8(entry["folder"].get<std::string>()),
                                entry.value("title", std::string()), entry.value("opened", 0LL)});
        }
    }
    // Written since 2.24; before it, the default workspace was always in the list.
    const std::string lastDefault = state->value("defaultWorkspace", std::string());
    return base::pathFromUtf8(lastDefault);
}

void Workbench::saveState() const
{
    if (m_needs.stateFile.empty())
        return;
    Json state = Json::object();
    state["version"] = 1;
    Json workspaces = Json::array();
    for (const fs::path& workspace : m_workspaces)
        workspaces.push_back(base::pathToUtf8(workspace));
    state["workspaces"] = std::move(workspaces);
    state["defaultWorkspace"] = base::pathToUtf8(m_needs.defaultWorkspace);
    Json open = Json::array();
    for (const std::unique_ptr<OpenProject>& project : m_projects)
        open.push_back(base::pathToUtf8(project->m_folder));
    state["open"] = std::move(open);
    Json recent = Json::array();
    for (const RecentProject& entry : m_recent)
        recent.push_back({{"folder", base::pathToUtf8(entry.folder)}, {"title", entry.title}, {"opened", entry.opened}});
    state["recent"] = std::move(recent);
    if (const base::Result<> written = base::writeJsonFile(m_needs.stateFile, state); !written)
        base::log::warning("Projects not remembered: {}", written.error().detail);
}

// ── Opening ──────────────────────────────────────────────────────────────────────────────

void Workbench::read(const fs::path& folder, std::function<void(base::Result<std::shared_ptr<Opening>>)> done)
{
    const fs::path real = realPath(folder);
    m_thread.post([this, self = m_self, real, done = std::move(done), locks = m_needs.locks]() mutable {
        base::Result<std::shared_ptr<Opening>> result = [&]() -> base::Result<std::shared_ptr<Opening>> {
            base::Result<FolderRead> read = readProjectFolder(real);
            if (!read)
                return base::fail(read.error());
            auto opening = std::make_shared<Opening>();
            opening->folder = real;
            opening->compat = projectCompat(read->imported.project.version);
            opening->read = std::move(*read);
            if (base::Result<std::unique_ptr<ProjectLock>> lock = ProjectLock::acquire(locks, real))
                opening->lock = std::move(*lock);
            return opening;
        }();
        m_needs.queue.post([self, done = std::move(done), result = std::move(result)]() mutable {
            if (*self)
                done(std::move(result));
        });
    });
}

OpenProject& Workbench::adopt(Opening& opening, bool readOnly, bool migrate)
{
    if (OpenProject* already = findByFolder(opening.folder))
        return *already;
    auto open = std::make_unique<OpenProject>();
    open->m_id = m_nextId++;
    open->m_folder = opening.folder;
    open->m_project = std::move(opening.read.imported.project);
    open->m_disk = std::move(opening.read.state);
    open->m_originals = std::move(opening.read.imported.originals);
    open->m_lock = std::move(opening.lock);
    open->m_readOnly = readOnly || !open->m_lock || opening.compat == Compat::Newer ||
                       (opening.compat == Compat::Older && !migrate);
    const FolderRead& read = opening.read;
    for (const std::string& path : read.imported.skipped)
        open->m_notes.push_back(tr("desktop.project.skippedNotText", {{"file", path}}));
    for (const std::string& path : read.tooLarge)
        open->m_notes.push_back(tr("desktop.project.skippedTooLarge", {{"file", path}}));
    if (!read.caseConflicts.empty())
    {
        std::string list;
        for (const std::string& path : read.caseConflicts)
            list += (list.empty() ? "" : ", ") + path;
        open->m_notes.push_back(tr("desktop.project.caseConflicts", {{"files", list}}));
    }
    OpenProject& result = *open;
    m_projects.push_back(std::move(open));
    m_active = result.m_id;
    // A project without an id, or in an older format, is written soon in the current one.
    if (!result.m_readOnly && (read.imported.newId || read.imported.migrated || opening.compat == Compat::Older))
    {
        if (opening.compat == Compat::Older)
            result.m_project.version = std::string(base::appVersion());
        markChanged(result);
    }
    remember(result);
    return result;
}

void Workbench::close(int id)
{
    OpenProject* open = find(id);
    if (!open)
        return;
    if (open->isDirty() && !open->m_readOnly)
    {
        m_thread.waitIdle();
        m_needs.queue.run();
        if (find(id) && open->isDirty())
        {
            Project project = open->m_project;
            project.version = stampVersion(project.version);
            if (base::Result<> written = writeProjectFolder(open->m_folder, project, open->m_disk, open->m_originals);
                !written)
                base::log::error("Project not saved on closing: {}", written.error().detail);
        }
    }
    std::erase_if(m_asking, [&](const auto& asked) { return asked.first == id; });
    std::erase_if(m_projects, [&](const std::unique_ptr<OpenProject>& p) { return p->m_id == id; });
    if (m_active == id)
        m_active = m_projects.empty() ? 0 : m_projects.back()->m_id;
    saveState();
}

OpenProject* Workbench::find(int id) const
{
    const auto found = std::ranges::find(m_projects, id, &OpenProject::m_id);
    return found == m_projects.end() ? nullptr : found->get();
}

OpenProject* Workbench::findByFolder(const fs::path& folder) const
{
    const fs::path real = realPath(folder);
    for (const std::unique_ptr<OpenProject>& open : m_projects)
    {
        if (sameFolder(open->m_folder, real))
            return open.get();
    }
    return nullptr;
}

void Workbench::setActive(int id)
{
    if (find(id))
        m_active = id;
}

// ── Changes ──────────────────────────────────────────────────────────────────────────────

void Workbench::markChanged(OpenProject& open, bool save)
{
    ++open.m_revision;
    if (save && !open.m_readOnly && !open.m_saveDue)
        open.m_saveDue = Clock::now() + m_needs.saveDelay;
    else if (save && !open.m_readOnly)
        open.m_saveDue = std::max(*open.m_saveDue, Clock::now() + m_needs.saveDelay);
}

void Workbench::setText(int id, const std::string& path, std::string content, bool typing)
{
    OpenProject& open = require(id);
    ProjectFile* file = open.m_project.file(path);
    if (!file || open.m_readOnly || file->content == content)
        return;
    open.m_histories[path].record(file->content, content, typing);
    file->content = std::move(content);
    markChanged(open);
}

void Workbench::switchMode(int id, const std::string& path, FileMode mode, std::string content)
{
    OpenProject& open = require(id);
    ProjectFile* file = open.m_project.file(path);
    if (!file || open.m_readOnly)
        return;
    OpenProject::ModeSwitches& history = open.m_switches[path];
    history.steps.resize(history.position);
    history.steps.push_back({open.m_project.explicitMode(path), mode, file->content, content});
    history.position = history.steps.size();
    open.m_project.setMode(path, mode);
    file->content = std::move(content);
    open.m_histories[path].clear();
    markChanged(open);
}

bool Workbench::undoSwitch(int id, const std::string& path)
{
    OpenProject& open = require(id);
    ProjectFile* file = open.m_project.file(path);
    const auto history = open.m_switches.find(path);
    if (!file || open.m_readOnly || history == open.m_switches.end() || history->second.position == 0)
        return false;
    OpenProject::ModeSwitch& step = history->second.steps[--history->second.position];
    // What the file became meanwhile comes back with redo.
    step.after = file->content;
    open.m_project.setMode(path, step.modeBefore);
    file->content = step.before;
    open.m_histories[path].clear();
    markChanged(open);
    return true;
}

bool Workbench::redoSwitch(int id, const std::string& path)
{
    OpenProject& open = require(id);
    ProjectFile* file = open.m_project.file(path);
    const auto history = open.m_switches.find(path);
    if (!file || open.m_readOnly || history == open.m_switches.end() || history->second.position >= history->second.steps.size())
        return false;
    OpenProject::ModeSwitch& step = history->second.steps[history->second.position++];
    step.before = file->content;
    open.m_project.setMode(path, step.modeAfter);
    file->content = step.after;
    open.m_histories[path].clear();
    markChanged(open);
    return true;
}

void Workbench::setContent(int id, const std::string& path, std::string content)
{
    OpenProject& open = require(id);
    ProjectFile* file = open.m_project.file(path);
    if (!file || open.m_readOnly || file->content == content)
        return;
    file->content = std::move(content);
    markChanged(open);
}

std::optional<std::size_t> Workbench::undo(int id, const std::string& path)
{
    OpenProject& open = require(id);
    ProjectFile* file = open.m_project.file(path);
    if (!file || open.m_readOnly)
        return std::nullopt;
    const std::optional<std::size_t> cursor = open.m_histories[path].undo(file->content);
    if (cursor)
        markChanged(open);
    return cursor;
}

std::optional<std::size_t> Workbench::redo(int id, const std::string& path)
{
    OpenProject& open = require(id);
    ProjectFile* file = open.m_project.file(path);
    if (!file || open.m_readOnly)
        return std::nullopt;
    const std::optional<std::size_t> cursor = open.m_histories[path].redo(file->content);
    if (cursor)
        markChanged(open);
    return cursor;
}

Outcome Workbench::change(int id, const std::function<Outcome(Project&)>& what)
{
    OpenProject& open = require(id);
    if (open.m_readOnly)
        return Problem{"desktop.project.readOnly", {}};
    Project copy = open.m_project;
    if (Outcome problem = what(copy))
        return problem;
    open.m_project = std::move(copy);
    markChanged(open);
    return std::nullopt;
}

Outcome Workbench::renameFile(int id, const std::string& from, const std::string& to)
{
    Outcome result = change(id, [&](Project& p) { return project::renameFile(p, from, to); });
    if (!result)
    {
        OpenProject& open = require(id);
        const std::string target = normalizeRelPath(to).value_or(to);
        if (auto history = open.m_histories.extract(from))
        {
            history.key() = target;
            open.m_histories.insert(std::move(history));
        }
        if (auto switches = open.m_switches.extract(from))
        {
            switches.key() = target;
            open.m_switches.insert(std::move(switches));
        }
    }
    return result;
}

Outcome Workbench::renameFolder(int id, const std::string& from, const std::string& to)
{
    Outcome result = change(id, [&](Project& p) { return project::renameFolder(p, from, to); });
    if (!result)
    {
        OpenProject& open = require(id);
        const std::string target = normalizeRelPath(to).value_or(to);
        std::map<std::string, UndoHistory> histories;
        for (auto& [path, history] : open.m_histories)
            histories[isWithin(path, from) ? target + path.substr(from.size()) : path] = std::move(history);
        open.m_histories = std::move(histories);
    }
    return result;
}

void Workbench::deleteFile(int id, const std::string& path)
{
    change(id, [&](Project& p) {
        project::deleteFile(p, path);
        return Outcome{};
    });
    require(id).m_histories.erase(path);
    require(id).m_switches.erase(path);
}

void Workbench::deleteFolder(int id, const std::string& path)
{
    change(id, [&](Project& p) {
        project::deleteFolder(p, path);
        return Outcome{};
    });
    std::erase_if(require(id).m_histories, [&](const auto& entry) { return isWithin(entry.first, path); });
    std::erase_if(require(id).m_switches, [&](const auto& entry) { return isWithin(entry.first, path); });
}

// ── Whole projects ───────────────────────────────────────────────────────────────────────

base::Result<fs::path> Workbench::createProject(const fs::path& workspace, const std::string& title, FileMode kind)
{
    std::error_code error;
    fs::create_directories(workspace, error);
    const fs::path folder = freeProjectFolder(workspace, title);
    DiskState state;
    if (base::Result<> written = writeProjectFolder(folder, newProject(title, kind), state); !written)
        return base::fail(written.error());
    m_listings.erase(workspace);
    addWorkspace(workspace); // the default one may have been removed from the list
    return folder;
}

base::Result<fs::path> Workbench::importProject(const fs::path& workspace, Imported imported)
{
    Project& project = imported.project;
    if (projectCompat(project.version) == Compat::Newer)
        return base::fail(errors::kNewerVersion, project.version,
                          {{"title", project.title},
                           {"version", project.version},
                           {"current", std::string(base::appVersion())},
                           {"minor", majorMinor(project.version)}});
    project.id = newId();
    project.version = stampVersion(project.version);
    std::error_code error;
    fs::create_directories(workspace, error);
    const fs::path folder = freeProjectFolder(workspace, project.title);
    DiskState state;
    if (base::Result<> written = writeProjectFolder(folder, project, state, imported.originals); !written)
        return base::fail(written.error());
    m_listings.erase(workspace);
    addWorkspace(workspace); // the default one may have been removed from the list
    return folder;
}

void Workbench::release(OpenProject& open)
{
    m_thread.waitIdle();
    m_needs.queue.run();
    if (open.isDirty() && !open.m_readOnly)
    {
        Project project = open.m_project;
        project.version = stampVersion(project.version);
        if (base::Result<> written = writeProjectFolder(open.m_folder, project, open.m_disk, open.m_originals))
            open.m_savedRevision = open.m_revision;
    }
    open.m_lock.reset();
}

base::Result<fs::path> Workbench::renameProject(const fs::path& folder, const std::string& title)
{
    const std::string clean(base::trim(title));
    if (clean.empty())
        return base::fail(errors::kNameInvalid, "empty title", {{"path", title}});
    const std::optional<fs::path> workspace = workspaceOf(folder);
    OpenProject* open = findByFolder(folder);
    fs::path target = folder;
    if (workspace)
    {
        target = freeProjectFolder(*workspace, clean, folder);
        if (open)
            release(*open);
        if (!sameFolder(target, folder) || target.filename() != folder.filename())
        {
            if (base::Result<> renamed = project::renameFolder(folder, target); !renamed)
            {
                if (open)
                    open->m_lock = ProjectLock::acquire(m_needs.locks, folder).value_or(nullptr);
                return base::fail(renamed.error());
            }
        }
        target = realPath(target);
        m_listings.erase(*workspace);
    }
    if (open)
    {
        if (workspace)
        {
            open->m_folder = target;
            open->m_lock = ProjectLock::acquire(m_needs.locks, target).value_or(nullptr);
            if (!open->m_lock)
                open->m_readOnly = true;
        }
        change(open->m_id, [&](Project& p) {
            p.title = clean;
            return Outcome{};
        });
        remember(*open);
        return target;
    }
    // Not open: only the manifest changes.
    base::Result<FolderRead> read = readProjectFolder(target);
    if (!read)
        return base::fail(read.error());
    if (projectCompat(read->imported.project.version) == Compat::Newer)
        return base::fail(errors::kNewerVersion, read->imported.project.version,
                          {{"title", read->imported.project.title},
                           {"version", read->imported.project.version},
                           {"current", std::string(base::appVersion())},
                           {"minor", majorMinor(read->imported.project.version)}});
    Project project = std::move(read->imported.project);
    project.title = clean;
    project.version = stampVersion(project.version);
    if (base::Result<> written = writeProjectFolder(target, project, read->state); !written)
        return base::fail(written.error());
    return target;
}

base::Result<fs::path> Workbench::copyProject(const fs::path& folder, const fs::path& workspace, bool sameTitle)
{
    // The copy has what the user sees now.
    if (OpenProject* open = findByFolder(folder); open && open->isDirty() && !open->m_readOnly)
        saveAllNow();
    base::Result<FolderRead> read = readProjectFolder(folder);
    if (!read)
        return base::fail(read.error());
    Imported imported = std::move(read->imported);
    imported.originals = readOriginals(folder, imported.project);
    if (!sameTitle)
        imported.project.title += " copy";
    return importProject(workspace, std::move(imported));
}

std::optional<std::string> Workbench::original(int id, const std::string& hash) const
{
    const OpenProject* open = find(id);
    if (!open)
        return std::nullopt;
    if (const auto it = open->m_originals.find(hash); it != open->m_originals.end())
        return it->second;
    if (hash.empty() || hash.find_first_not_of("0123456789abcdef") != std::string::npos)
        return std::nullopt;
    if (base::Result<std::string> bytes = base::readFile(open->m_folder / base::pathFromUtf8(kOriginalsDir) / base::pathFromUtf8(hash)))
        return std::move(*bytes);
    return std::nullopt;
}

void Workbench::addOriginals(int id, std::map<std::string, std::string> originals)
{
    if (OpenProject* open = find(id))
        for (auto& [hash, bytes] : originals)
            open->m_originals[hash] = std::move(bytes);
}

base::Result<fs::path> Workbench::moveProject(const fs::path& folder, const fs::path& workspace)
{
    OpenProject* open = findByFolder(folder);
    std::error_code error;
    fs::create_directories(workspace, error);
    const fs::path target = freeProjectFolder(workspace, describeProject(folder).title);
    if (open)
        release(*open);
    // Rename where both are on one disk, else copy and delete.
    base::Result<> moved = project::renameFolder(folder, target);
    if (!moved)
    {
        moved = copyFolder(folder, target);
        if (moved)
            moved = project::deleteFolder(folder);
    }
    if (open)
    {
        const fs::path now = moved ? realPath(target) : folder;
        open->m_folder = now;
        open->m_lock = ProjectLock::acquire(m_needs.locks, now).value_or(nullptr);
        if (!open->m_lock)
            open->m_readOnly = true;
        remember(*open);
    }
    if (const std::optional<fs::path> from = workspaceOf(folder))
        m_listings.erase(*from);
    m_listings.erase(workspace);
    if (!moved)
        return base::fail(moved.error());
    forgetRecent(folder);
    return realPath(target);
}

base::Result<> Workbench::deleteProject(const fs::path& folder, bool permanently)
{
    if (OpenProject* open = findByFolder(folder))
        close(open->m_id);
    base::Result<> removed = permanently ? project::deleteFolder(folder) : moveToTrash(folder);
    if (const std::optional<fs::path> workspace = workspaceOf(folder))
        m_listings.erase(*workspace);
    if (removed)
        forgetRecent(folder);
    return removed;
}

// ── Saving ───────────────────────────────────────────────────────────────────────────────

void Workbench::startWrite(OpenProject& open)
{
    open.m_saveDue.reset();
    open.m_writing = true;
    Project project = open.m_project;
    project.version = stampVersion(project.version);
    open.m_project.version = project.version;
    m_thread.post([this, self = m_self, id = open.m_id, revision = open.m_revision, epoch = open.m_diskEpoch,
                   folder = open.m_folder, project = std::move(project), state = open.m_disk,
                   originals = open.m_originals]() mutable {
        std::vector<std::string> changed;
        base::Result<> result = writeProjectFolder(folder, project, state, originals, &changed);
        std::vector<std::string> written;
        for (const auto& [hash, bytes] : originals)
            written.push_back(hash);
        m_needs.queue.post([self, id, revision, epoch, state = std::move(state), result = std::move(result), changed = std::move(changed),
                            written = std::move(written)]() mutable {
            if (*self)
                (*self)->finishWrite(id, revision, epoch, std::move(state), std::move(result), changed, written);
        });
    });
}

void Workbench::finishWrite(int id, unsigned revision, unsigned epoch, DiskState state, base::Result<> result,
                            const std::vector<std::string>& changedOnDisk, const std::vector<std::string>& writtenOriginals)
{
    OpenProject* open = find(id);
    if (!open)
        return;
    open->m_writing = false;
    if (epoch != open->m_diskEpoch)
        return; // read again from disk meanwhile
    ++open->m_diskEpoch;
    open->m_disk = std::move(state);
    if (result && !changedOnDisk.empty())
    {
        // Saved, except for what another program changed meanwhile: the user decides.
        open->m_saveError.reset();
        DiskChanges changes;
        changes.changed = changedOnDisk;
        applyChanges(id, open->m_diskEpoch, changes);
    }
    else if (result)
    {
        open->m_saveError.reset();
        // Only those written: one added meanwhile goes with the next save.
        for (const std::string& hash : writtenOriginals)
            open->m_originals.erase(hash);
        open->m_savedRevision = revision;
    }
    else
    {
        base::log::warning("Project not saved: {}", result.error().detail);
        const bool first = !open->m_saveError;
        open->m_saveError = result.error();
        open->m_saveDue = Clock::now() + m_needs.retryDelay;
        if (first && onNote)
            onNote(id, tr("desktop.project.saveFailed", {{"title", open->m_project.title}}));
    }
    if (open->isDirty() && !open->m_saveDue)
        open->m_saveDue = Clock::now() + m_needs.saveDelay;
}

void Workbench::saveSoon()
{
    for (const std::unique_ptr<OpenProject>& open : m_projects)
    {
        if (open->isDirty() && !open->m_readOnly)
            open->m_saveDue = Clock::now();
    }
    tick();
}

bool Workbench::saveAllNow()
{
    m_thread.waitIdle();
    m_needs.queue.run();
    bool ok = true;
    for (const std::unique_ptr<OpenProject>& open : m_projects)
    {
        if (!open->isDirty() || open->m_readOnly)
            continue;
        Project project = open->m_project;
        project.version = stampVersion(project.version);
        ++open->m_diskEpoch;
        if (base::Result<> written = writeProjectFolder(open->m_folder, project, open->m_disk, open->m_originals))
        {
            open->m_savedRevision = open->m_revision;
            open->m_saveError.reset();
            open->m_saveDue.reset();
            open->m_originals.clear();
        }
        else
        {
            open->m_saveError = written.error();
            ok = false;
        }
    }
    saveState();
    return ok;
}

std::vector<const OpenProject*> Workbench::unsaved() const
{
    std::vector<const OpenProject*> result;
    for (const std::unique_ptr<OpenProject>& open : m_projects)
    {
        if (open->isDirty() && !open->m_readOnly)
            result.push_back(open.get());
    }
    return result;
}

std::optional<Workbench::Clock::time_point> Workbench::nextWake() const
{
    std::optional<Clock::time_point> wake;
    for (const std::unique_ptr<OpenProject>& open : m_projects)
    {
        if (open->m_saveDue && !open->m_writing)
            wake = wake ? std::min(*wake, *open->m_saveDue) : *open->m_saveDue;
    }
    if (!m_projects.empty())
        wake = wake ? std::min(*wake, m_nextPoll) : m_nextPoll;
    return wake;
}

void Workbench::tick(Clock::time_point now)
{
    for (const std::unique_ptr<OpenProject>& open : m_projects)
    {
        if (open->m_saveDue && *open->m_saveDue <= now && !open->m_writing && !open->m_readOnly)
            startWrite(*open);
    }
    if (now >= m_nextPoll)
        startPoll();
}

void Workbench::checkDisk()
{
    m_nextPoll = Clock::now();
    tick();
}

void Workbench::waitIdle()
{
    m_thread.waitIdle();
}

// ── Changes from outside ─────────────────────────────────────────────────────────────────

void Workbench::startPoll()
{
    m_nextPoll = Clock::now() + m_needs.pollInterval;
    if (m_polling)
        return;
    struct Look
    {
        int id;
        unsigned epoch;
        fs::path folder;
        DiskState state;
    };
    std::vector<Look> looks;
    for (const std::unique_ptr<OpenProject>& open : m_projects)
    {
        if (!open->m_writing)
            looks.push_back({open->m_id, open->m_diskEpoch, open->m_folder, open->m_disk});
    }
    if (looks.empty())
        return;
    m_polling = true;
    m_thread.post([this, self = m_self, looks = std::move(looks)] {
        std::vector<std::tuple<int, unsigned, DiskChanges>> found;
        for (const Look& look : looks)
        {
            base::Result<DiskChanges> changes = diskChanges(look.folder, look.state);
            if (changes && !changes->empty())
                found.emplace_back(look.id, look.epoch, std::move(*changes));
        }
        // Nothing found: nothing for the main thread, which then may sleep on.
        m_needs.queue.post([self, found = std::move(found)] {
            if (!*self)
                return;
            (*self)->m_polling = false;
            for (const auto& [id, epoch, changes] : found)
                (*self)->applyChanges(id, epoch, changes);
        });
    });
}

void Workbench::applyChanges(int id, unsigned epoch, const DiskChanges& changes)
{
    OpenProject* open = find(id);
    if (!open || open->m_writing || epoch != open->m_diskEpoch)
        return;
    const std::string manifest(kManifestName);
    const auto edited = [&](const std::string& path) {
        const ProjectFile* file = open->m_project.file(path);
        return file && open->isFileDirty(path);
    };
    const auto ask = [&](const std::string& path, bool removed) {
        if (!m_asking.insert({id, path}).second)
            return;
        if (onConflict)
            onConflict({id, path == manifest ? std::string() : path, removed});
    };

    bool manifestChanged = false;
    for (const std::vector<std::string>* list : {&changes.changed, &changes.added})
    {
        for (const std::string& path : *list)
        {
            if (m_asking.contains({id, path == manifest ? std::string() : path}))
                continue;
            if (path == manifest)
                manifestChanged = true;
            else if (edited(path) && !open->m_readOnly)
                ask(path, false);
            else
                reloadFile(*open, path);
        }
    }
    for (const std::string& path : changes.removed)
    {
        if (m_asking.contains({id, path == manifest ? std::string() : path}))
            continue;
        if (path == manifest)
        {
            // Write it again with the next save.
            open->m_disk.written.erase(path);
            open->m_disk.stamps.erase(path);
            if (!open->m_readOnly)
                markChanged(*open);
            continue;
        }
        if (edited(path) && !open->m_readOnly)
        {
            ask(path, true);
            continue;
        }
        open->m_disk.written.erase(path);
        open->m_disk.stamps.erase(path);
        if (open->m_project.file(path))
        {
            const bool wasDirty = open->isDirty();
            project::deleteFile(open->m_project, path);
            open->m_histories.erase(path);
            markChanged(*open, false);
            if (!wasDirty)
                open->m_savedRevision = open->m_revision;
        }
    }
    if (manifestChanged)
    {
        if (open->isDirty() && !open->m_readOnly)
            ask(manifest, false);
        else
            reloadAll(*open);
    }
}

void Workbench::reloadFile(OpenProject& open, const std::string& path)
{
    const bool wasDirty = open.isDirty();
    base::Result<std::string> bytes = readProjectFile(open.m_folder, path, open.m_disk);
    if (!bytes)
        return;
    ProjectFile* file = open.m_project.file(path);
    const bool binary = !binaryTypeOf(path).empty();
    if (!binary && !isUtf8(*bytes))
    {
        // Not text any more: not a project file, never deleted by us.
        open.m_disk.written.erase(path);
        if (file)
            project::deleteFile(open.m_project, path);
    }
    else if (file)
    {
        if (!binary)
            open.m_histories[path].record(file->content, *bytes, false);
        file->content = std::move(*bytes);
    }
    else
    {
        open.m_project.files.push_back({path, std::move(*bytes), binary});
        open.m_project.tidy();
    }
    markChanged(open, false);
    if (!wasDirty)
        open.m_savedRevision = open.m_revision;
}

void Workbench::reloadAll(OpenProject& open)
{
    base::Result<FolderRead> read = readProjectFolder(open.m_folder);
    if (!read)
        return;
    const Project& old = open.m_project;
    for (const ProjectFile& file : old.files)
    {
        const ProjectFile* now = read->imported.project.file(file.path);
        if (!now || now->content != file.content)
            open.m_histories.erase(file.path);
    }
    // The id stays: upload records and the program's state are keyed by it.
    const std::string id = open.m_project.id;
    open.m_project = std::move(read->imported.project);
    if (read->imported.newId)
        open.m_project.id = id;
    open.m_disk = std::move(read->state);
    ++open.m_diskEpoch;
    markChanged(open, false);
    open.m_savedRevision = open.m_revision;
    if (onNote)
        onNote(open.m_id, tr("desktop.project.reloaded", {{"title", open.m_project.title}}));
}

void Workbench::resolve(const Conflict& conflict, Resolution resolution)
{
    const std::string path = conflict.path.empty() ? std::string(kManifestName) : conflict.path;
    m_asking.erase({conflict.project, conflict.path});
    OpenProject* open = find(conflict.project);
    if (!open)
        return;
    const auto keepMine = [&] {
        // Rewritten with the next save; the disk's time is taken as seen.
        open->m_disk.written.erase(path);
        std::error_code error;
        const fs::path file = open->m_folder / base::pathFromUtf8(path);
        if (fs::exists(file, error))
        {
            const auto time = fs::last_write_time(file, error);
            open->m_disk.stamps[path] = {static_cast<std::int64_t>(time.time_since_epoch().count()),
                                         fs::file_size(file, error)};
        }
        else
        {
            open->m_disk.stamps.erase(path);
        }
        markChanged(*open);
    };
    if (conflict.path.empty())
    {
        if (resolution == Resolution::TakeDisk)
            reloadAll(*open);
        else
            keepMine();
        return;
    }
    switch (resolution)
    {
    case Resolution::KeepMine:
        keepMine();
        break;
    case Resolution::TakeDisk:
        if (conflict.removed)
        {
            open->m_disk.written.erase(path);
            open->m_disk.stamps.erase(path);
            project::deleteFile(open->m_project, path);
            open->m_histories.erase(path);
            markChanged(*open);
        }
        else
        {
            const bool wasDirty = open->isDirty();
            reloadFile(*open, path);
            if (wasDirty)
                markChanged(*open);
        }
        break;
    case Resolution::KeepBoth:
        if (!conflict.removed)
        {
            DiskState scratch;
            if (base::Result<std::string> bytes = readProjectFile(open->m_folder, path, scratch))
            {
                const std::string copy =
                    uniqueName(path, [&](const std::string& c) { return open->m_project.pathTaken(c); });
                open->m_project.files.push_back({copy, std::move(*bytes), open->m_project.file(path)->binary});
                open->m_project.tidy();
            }
        }
        keepMine();
        break;
    }
}

} // namespace b2op::project
