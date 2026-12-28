#include "project/Workbench.h"

#include "base/Files.h"
#include "base/Log.h"
#include "base/Strings.h"
#include "i18n/Translations.h"
#include "project/ErrorKeys.h"
#include "project/Paths.h"

#include <algorithm>
#include <utility>

// What Workbench does with whole files, folders and projects, as steps that can be undone.
namespace b2op::project
{

namespace fs = std::filesystem;
using i18n::tr;

namespace
{

constexpr const char* kFileActions = "actions:files";
constexpr const char* kProjectActions = "actions:projects";

base::Error errorOf(const Problem& problem)
{
    return base::Error{problem.key, problem.path, {{"path", problem.path}}};
}

bool onDisk(const fs::path& path)
{
    std::error_code error;
    return fs::exists(fs::symlink_status(path, error));
}

bool hasFolder(const Project& project, const std::string& path)
{
    return std::ranges::find(project.folders, path) != project.folders.end();
}

/// The folders that `after` has and `before` has not, without those inside another one.
std::vector<std::string> newFolders(const Project& before, const Project& after)
{
    std::vector<std::string> result;
    for (const std::string& folder : after.folders) // sorted: parents come first
        if (!hasFolder(before, folder) &&
            std::ranges::none_of(result, [&](const std::string& r) { return isWithin(folder, r); }))
            result.push_back(folder);
    return result;
}

void dropIfEmpty(Project& project, const std::string& folder)
{
    if (std::ranges::none_of(project.files, [&](const ProjectFile& f) { return isWithin(f.path, folder); }))
        deleteFolder(project, folder);
}

} // namespace

/// A file, or a folder with everything in it, that was taken out of a project.
struct Workbench::Removed
{
    std::string path;
    std::vector<ProjectFile> files;
    std::vector<std::string> folders;
    base::Json modes = base::Json::object();
    base::Json sources = base::Json::object();
    /// Undo steps of the files, by path.
    std::map<std::string, std::shared_ptr<undo::Scope>> histories;
    /// Nothing if it was not on disk.
    std::optional<TrashItem> item;
};

/// Where a project folder is now. The steps about one project share it, so that they find it
/// after it was renamed or moved by a step of another view.
struct Workbench::Place
{
    fs::path folder;
    bool exists = true;
};

std::shared_ptr<undo::Scope> Workbench::fileActions()
{
    return m_undo->scope(kFileActions);
}

std::shared_ptr<undo::Scope> Workbench::projectActions()
{
    return m_undo->scope(kProjectActions);
}

/// How a step ends that failed: one whose file is gone will never work again.
undo::Outcome Workbench::failedStep(int id, const base::Error& error)
{
    base::log::warning("Not undone: {}", error.detail);
    const bool gone = error.key == errors::kNotFound;
    if (onNote)
        onNote(id, gone ? tr(errors::kUndoGone, {{"path", error.detail}}) : tr(error));
    return gone || error.key == errors::kTrashGone ? undo::Outcome::Dropped : undo::Outcome::Kept;
}

// ── Files and folders ────────────────────────────────────────────────────────────────────

base::Result<std::vector<std::string>> Workbench::flush(int id)
{
    m_thread.waitIdle();
    m_needs.queue.run();
    OpenProject* open = find(id);
    if (!open || open->m_readOnly)
        return base::fail(errors::kReadOnly, "read-only");
    // Looks at the disk that are still under way know nothing about what comes now.
    ++open->m_diskEpoch;
    std::vector<std::string> changed;
    if (!open->isDirty())
        return changed;
    Project project = open->m_project;
    project.version = stampVersion(project.version);
    if (base::Result<> written = writeProjectFolder(open->m_folder, project, open->m_disk, open->m_originals, &changed); !written)
        return base::fail(written.error());
    open->m_saveError.reset();
    if (changed.empty())
    {
        open->m_originals.clear();
        open->m_savedRevision = open->m_revision;
        open->m_saveDue.reset();
    }
    else
    {
        // Another program changed them meanwhile: the user decides.
        DiskChanges changes;
        changes.changed = changed;
        applyChanges(id, open->m_diskEpoch, changes);
    }
    return changed;
}

base::Result<Workbench::Removed> Workbench::takeOut(int id, const std::string& path)
{
    // The trash gets the latest content.
    const base::Result<std::vector<std::string>> flushed = flush(id);
    if (!flushed)
        return base::fail(flushed.error());
    for (const std::string& changed : *flushed)
        if (isWithin(changed, path))
            return base::fail(errors::kChangedOnDisk, changed, {{"file", changed}});
    OpenProject& open = require(id);
    Project& project = open.m_project;
    if (!project.file(path) && !hasFolder(project, path))
        return base::fail(errors::kNotFound, path, {{"path", path}});

    Removed removed;
    removed.path = path;
    const fs::path target = open.m_folder / base::pathFromUtf8(path);
    if (onDisk(target))
    {
        base::Result<TrashItem> item = moveToTrash(target);
        if (!item)
            return base::fail(item.error());
        removed.item = std::move(*item);
    }
    for (const ProjectFile& file : project.files)
    {
        if (!isWithin(file.path, path))
            continue;
        removed.files.push_back(file);
        if (project.modes.contains(file.path))
            removed.modes[file.path] = project.modes[file.path];
        if (project.sources.contains(file.path))
            removed.sources[file.path] = project.sources[file.path];
        if (std::shared_ptr<undo::Scope> scope = m_undo->take(historyKey(id, file.path)))
            removed.histories[file.path] = std::move(scope);
    }
    for (const std::string& folder : project.folders)
        if (isWithin(folder, path))
            removed.folders.push_back(folder);
    project::deleteFolder(project, path); // a file too: it is within itself
    std::erase_if(open.m_disk.written, [&](const auto& entry) { return isWithin(entry.first, path); });
    std::erase_if(open.m_disk.stamps, [&](const auto& entry) { return isWithin(entry.first, path); });
    std::erase_if(open.m_disk.folders, [&](const std::string& folder) { return isWithin(folder, path); });
    markChanged(open);
    return removed;
}

base::Result<> Workbench::putBack(int id, Removed& removed)
{
    if (const base::Result<std::vector<std::string>> flushed = flush(id); !flushed)
        return base::fail(flushed.error());
    OpenProject& open = require(id);
    Project& project = open.m_project;
    const fs::path target = open.m_folder / base::pathFromUtf8(removed.path);
    if (project.pathTaken(removed.path) || onDisk(target))
        return base::fail(errors::kExists, removed.path, {{"path", removed.path}});
    bool restored = false;
    if (removed.item)
    {
        // Without the trash (somebody emptied it) the project's own files are still here.
        const base::Result<> back = restoreFromTrash(*removed.item, target);
        if (!back)
            base::log::info("Not from the trash: {}", back.error().detail);
        restored = back.has_value();
        removed.item.reset();
    }
    for (ProjectFile& file : removed.files)
    {
        if (restored)
        {
            const base::Result<std::string> bytes = readProjectFile(open.m_folder, file.path, open.m_disk);
            if (bytes && *bytes != file.content && (file.binary || isUtf8(*bytes)))
            {
                // Changed by another program right before it was deleted.
                file.content = *bytes;
                removed.histories.erase(file.path);
            }
        }
        if (const auto history = removed.histories.find(file.path); history != removed.histories.end())
        {
            m_undo->put(historyKey(id, file.path), history->second);
            this->history(id, file.path);
        }
        project.files.push_back(std::move(file));
    }
    for (const std::string& folder : removed.folders)
    {
        project.folders.push_back(folder);
        if (restored)
            open.m_disk.folders.insert(folder);
    }
    project.modes.update(removed.modes);
    project.sources.update(removed.sources);
    project.tidy();
    markChanged(open);
    return {};
}

/// Files and folders that were created or deleted together, and files whose content was
/// replaced with them.
class Workbench::EntriesStep final : public undo::Step
{
  public:
    struct Replaced
    {
        std::string path;
        std::string content;
        std::optional<FileMode> mode;
        /// Null: no original image.
        base::Json source;
    };

    /// They were created.
    EntriesStep(Workbench& bench, const OpenProject& open, std::vector<std::string> paths, std::vector<Replaced> replaced)
        : m_bench(bench), m_open(&open), m_project(open.id()), m_creates(true), m_paths(std::move(paths)),
          m_replaced(std::move(replaced))
    {
    }
    /// It was deleted.
    EntriesStep(Workbench& bench, const OpenProject& open, Removed removed)
        : m_bench(bench), m_open(&open), m_project(open.id()), m_creates(false)
    {
        m_removed.push_back(std::move(removed));
    }

    void apply(undo::Direction direction, Finish finish) override
    {
        const bool there = (direction == undo::Direction::Forward) == m_creates;
        const base::Result<> done = there ? putBack() : takeOut();
        if (!done)
        {
            finish(m_bench.failedStep(m_project, done.error()));
            return;
        }
        swapReplaced();
        finish(undo::Outcome::Done);
    }
    const void* owner() const override { return m_open; }
    std::size_t size() const override
    {
        std::size_t bytes = 0;
        for (const Removed& removed : m_removed)
            for (const ProjectFile& file : removed.files)
                bytes += file.content.size();
        for (const Replaced& replaced : m_replaced)
            bytes += replaced.content.size();
        return bytes;
    }

  private:
    // Both do all or nothing.
    base::Result<> takeOut()
    {
        std::vector<Removed> removed;
        for (const std::string& path : m_paths)
        {
            base::Result<Removed> one = m_bench.takeOut(m_project, path);
            if (!one)
            {
                // Another program deleted it: the others still can go.
                if (one.error().key == errors::kNotFound && m_paths.size() > 1)
                    continue;
                for (Removed& back : removed)
                    if (const base::Result<> done = m_bench.putBack(m_project, back); !done)
                        base::log::warning("Not put back: {}", done.error().detail);
                return base::fail(one.error());
            }
            removed.push_back(std::move(*one));
        }
        m_removed = std::move(removed);
        m_paths.clear();
        return {};
    }
    base::Result<> putBack()
    {
        // Refused before anything changes.
        if (const OpenProject* open = m_bench.find(m_project))
            for (const Removed& removed : m_removed)
                if (open->project().pathTaken(removed.path) || onDisk(open->folder() / base::pathFromUtf8(removed.path)))
                    return base::fail(errors::kExists, removed.path, {{"path", removed.path}});
        while (!m_removed.empty())
        {
            if (const base::Result<> done = m_bench.putBack(m_project, m_removed.back()); !done)
                return done;
            m_paths.push_back(m_removed.back().path);
            m_removed.pop_back();
        }
        return {};
    }
    void swapReplaced()
    {
        OpenProject* open = m_bench.find(m_project);
        if (!open || m_replaced.empty())
            return;
        Project& project = open->m_project;
        for (Replaced& other : m_replaced)
        {
            ProjectFile* file = project.file(other.path);
            if (!file)
                continue;
            std::swap(file->content, other.content);
            const std::optional<FileMode> mode = std::exchange(other.mode, project.explicitMode(other.path));
            project.setMode(other.path, mode);
            const base::Json source = std::exchange(other.source, project.sources.value(other.path, base::Json()));
            if (source.is_null())
                project.sources.erase(other.path);
            else
                project.sources[other.path] = source;
        }
        m_bench.markChanged(*open);
    }

    Workbench& m_bench;
    const OpenProject* m_open;
    int m_project;
    bool m_creates;
    /// Those in the project now, and those taken out of it: one of the two is empty.
    std::vector<std::string> m_paths;
    std::vector<Removed> m_removed;
    /// The other version of each.
    std::vector<Replaced> m_replaced;
};

Outcome Workbench::add(int id, const std::function<Outcome(Project&)>& what)
{
    const Project before = require(id).m_project;
    if (Outcome problem = change(id, what))
        return problem;
    const OpenProject& open = require(id);
    const Project& after = open.project();
    std::vector<std::string> paths = newFolders(before, after);
    std::vector<EntriesStep::Replaced> replaced;
    for (const ProjectFile& file : after.files)
    {
        if (const ProjectFile* old = before.file(file.path))
        {
            if (old->content != file.content)
                replaced.push_back({file.path, old->content, before.explicitMode(file.path),
                                    before.sources.value(file.path, base::Json())});
        }
        else if (std::ranges::none_of(paths, [&](const std::string& p) { return isWithin(file.path, p); }))
            paths.push_back(file.path);
    }
    if (!paths.empty() || !replaced.empty())
        fileActions()->push(std::make_shared<EntriesStep>(*this, open, std::move(paths), std::move(replaced)));
    return std::nullopt;
}

base::Result<> Workbench::trashEntry(int id, const std::string& path)
{
    base::Result<Removed> removed = takeOut(id, path);
    if (!removed)
        return base::fail(removed.error());
    fileActions()->push(std::make_shared<EntriesStep>(*this, require(id), std::move(*removed)));
    return {};
}

/// A file or folder has another path.
class Workbench::RenameStep final : public undo::Step
{
  public:
    RenameStep(Workbench& bench, const OpenProject& open, std::string from, std::string to, bool folder,
               std::vector<std::string> madeFolders)
        : m_bench(bench), m_open(&open), m_project(open.id()), m_from(std::move(from)), m_to(std::move(to)),
          m_folder(folder), m_madeFolders(std::move(madeFolders))
    {
    }

    void apply(undo::Direction direction, Finish finish) override
    {
        const bool back = direction == undo::Direction::Back;
        const std::string& from = back ? m_to : m_from;
        const std::string& to = back ? m_from : m_to;
        const OpenProject* open = m_bench.find(m_project);
        if (!open || (m_folder ? !hasFolder(open->project(), from) : !open->project().file(from)))
        {
            finish(m_bench.failedStep(m_project, base::Error{errors::kNotFound, from, {{"path", from}}}));
            return;
        }
        if (const Outcome problem = m_bench.renameNow(m_project, from, to, m_folder))
        {
            finish(m_bench.failedStep(m_project, errorOf(*problem)));
            return;
        }
        if (back && !m_madeFolders.empty())
            m_bench.change(m_project, [&](Project& p) {
                for (const std::string& folder : m_madeFolders)
                    dropIfEmpty(p, folder);
                return Outcome{};
            });
        for (const auto& [path, change] : m_others)
            if (const ProjectFile* file = open->project().file(path))
                m_bench.setContent(m_project, path, change(file->content, direction));
        finish(undo::Outcome::Done);
    }
    const void* owner() const override { return m_open; }

    void addOther(std::string path, ContentChange change) { m_others.emplace_back(std::move(path), std::move(change)); }

  private:
    Workbench& m_bench;
    const OpenProject* m_open;
    int m_project;
    std::string m_from;
    std::string m_to;
    bool m_folder;
    /// Folders that were made for the new path.
    std::vector<std::string> m_madeFolders;
    /// Files that name the renamed one.
    std::vector<std::pair<std::string, ContentChange>> m_others;
};

Outcome Workbench::renameNow(int id, const std::string& from, const std::string& to, bool folder)
{
    const std::string target = normalizeRelPath(to).value_or(to);
    std::vector<std::string> moved;
    for (const ProjectFile& file : require(id).m_project.files)
        if (folder ? isWithin(file.path, from) : file.path == from)
            moved.push_back(file.path);
    const Outcome problem = change(id, [&](Project& p) {
        return folder ? project::renameFolder(p, from, to) : project::renameFile(p, from, to);
    });
    if (problem || target == from)
        return problem;
    for (const std::string& path : moved)
        moveHistory(id, path, target + path.substr(from.size()));
    if (onFilesMoved)
        onFilesMoved(id, [&](const std::string& path) {
            if (folder ? isWithin(path, from) : path == from)
                return target + path.substr(from.size());
            return path;
        });
    return std::nullopt;
}

Outcome Workbench::renameAndRecord(int id, const std::string& from, const std::string& to, bool folder)
{
    const Project before = require(id).m_project;
    if (Outcome problem = renameNow(id, from, to, folder))
        return problem;
    const std::string target = normalizeRelPath(to).value_or(to);
    if (target == from)
        return std::nullopt;
    const OpenProject& open = require(id);
    std::vector<std::string> made = newFolders(before, open.project());
    // Not the renamed folder itself, which goes back.
    std::erase_if(made, [&](const std::string& path) { return folder && isWithin(path, target); });
    fileActions()->push(std::make_shared<RenameStep>(*this, open, from, target, folder, std::move(made)));
    return std::nullopt;
}

Outcome Workbench::renameFile(int id, const std::string& from, const std::string& to)
{
    return renameAndRecord(id, from, to, false);
}

Outcome Workbench::renameFolder(int id, const std::string& from, const std::string& to)
{
    return renameAndRecord(id, from, to, true);
}

void Workbench::changeWithRename(int id, const std::string& path, ContentChange change)
{
    const ProjectFile* file = require(id).m_project.file(path);
    if (!file)
        return;
    setContent(id, path, change(file->content, undo::Direction::Forward));
    if (auto* step = dynamic_cast<RenameStep*>(fileActions()->newest()); step && step->owner() == &require(id))
        step->addOther(path, std::move(change));
}

// ── Whole projects ───────────────────────────────────────────────────────────────────────

std::shared_ptr<Workbench::Place> Workbench::placeOf(const fs::path& folder)
{
    const fs::path real = realPath(folder);
    std::erase_if(m_places, [](const std::weak_ptr<Place>& place) { return place.expired(); });
    for (const std::weak_ptr<Place>& known : m_places)
        if (const std::shared_ptr<Place> place = known.lock(); place && place->exists && sameFolder(place->folder, real))
            return place;
    auto place = std::make_shared<Place>(Place{real});
    m_places.push_back(place);
    return place;
}

/// A project folder that was created or deleted.
class Workbench::ProjectStep final : public undo::Step
{
  public:
    /// It was created.
    ProjectStep(Workbench& bench, std::shared_ptr<Place> place) : m_bench(bench), m_place(std::move(place)), m_creates(true) {}
    /// It was deleted.
    ProjectStep(Workbench& bench, std::shared_ptr<Place> place, TrashItem item, std::optional<RecentProject> recent)
        : m_bench(bench), m_place(std::move(place)), m_creates(false), m_item(std::move(item)), m_recent(std::move(recent))
    {
    }

    void apply(undo::Direction direction, Finish finish) override
    {
        const bool there = (direction == undo::Direction::Forward) == m_creates;
        const base::Result<> done = there ? putBack() : takeOut();
        finish(done ? undo::Outcome::Done : m_bench.failedStep(0, done.error()));
    }

  private:
    base::Result<> takeOut()
    {
        if (!m_place->exists || !onDisk(m_place->folder))
            return base::fail(errors::kNotFound, base::pathToUtf8(m_place->folder),
                              {{"path", base::pathToUtf8(m_place->folder)}});
        m_recent = m_bench.recentOf(m_place->folder);
        base::Result<TrashItem> item = m_bench.trashProject(m_place->folder);
        if (!item)
            return base::fail(item.error());
        m_item = std::move(*item);
        m_place->exists = false;
        return {};
    }
    base::Result<> putBack()
    {
        if (const base::Result<> done = restoreFromTrash(m_item, m_place->folder); !done)
            return done;
        m_place->exists = true;
        m_bench.m_listings.clear();
        m_bench.listAgain(m_place->folder, m_recent);
        return {};
    }

    Workbench& m_bench;
    std::shared_ptr<Place> m_place;
    bool m_creates;
    TrashItem m_item;
    std::optional<RecentProject> m_recent;
};

/// A project folder is somewhere else, or has another title.
class Workbench::RelocateStep final : public undo::Step
{
  public:
    /// With a title it was renamed, else moved.
    RelocateStep(Workbench& bench, std::shared_ptr<Place> place, fs::path before, std::optional<std::string> titleBefore,
                 std::optional<RecentProject> recent)
        : m_bench(bench), m_place(std::move(place)), m_here(m_place->folder), m_other(std::move(before)), m_otherTitle(std::move(titleBefore)),
          m_recent(std::move(recent))
    {
    }
    void apply(undo::Direction, Finish finish) override
    {
        const fs::path now = m_place->folder;
        if (!m_place->exists || !onDisk(now))
        {
            finish(m_bench.failedStep(0, base::Error{errors::kNotFound, base::pathToUtf8(now), {{"path", base::pathToUtf8(now)}}}));
            return;
        }
        const std::string title = m_bench.titleOf(now);
        // Moved or renamed in another view since: only this step's part of the path changes.
        fs::path target = m_other;
        if (now != m_here)
            target = m_otherTitle ? now.parent_path() / m_other.filename() : m_other.parent_path() / now.filename();
        const base::Result<fs::path> done =
            m_otherTitle ? m_bench.renameProjectTo(now, *m_otherTitle, target) : m_bench.moveProjectTo(now, target);
        if (!done)
        {
            finish(m_bench.failedStep(0, done.error()));
            return;
        }
        m_other = now;
        m_here = *done;
        if (m_otherTitle)
            m_otherTitle = title;
        m_bench.listAgain(*done, m_recent);
        finish(undo::Outcome::Done);
    }

  private:
    Workbench& m_bench;
    std::shared_ptr<Place> m_place;
    /// Where this step left the folder, and where it was before.
    fs::path m_here;
    fs::path m_other;
    std::optional<std::string> m_otherTitle;
    std::optional<RecentProject> m_recent;
};

std::string Workbench::titleOf(const fs::path& folder) const
{
    const OpenProject* open = findByFolder(folder);
    return open ? open->project().title : describeProject(folder).title;
}

std::optional<RecentProject> Workbench::recentOf(const fs::path& folder) const
{
    const auto found = std::ranges::find_if(m_recent, [&](const RecentProject& r) { return sameFolder(r.folder, folder); });
    return found == m_recent.end() ? std::nullopt : std::optional(*found);
}

/// A project outside of the workspaces is only found in the list of recent ones.
void Workbench::listAgain(const fs::path& folder, const std::optional<RecentProject>& recent)
{
    if (!recent || workspaceOf(folder) || recentOf(folder))
        return;
    m_recent.insert(m_recent.begin(), {folder, recent->title, recent->opened});
    saveState();
}

void Workbench::recordCreated(const fs::path& folder)
{
    projectActions()->push(std::make_shared<ProjectStep>(*this, placeOf(folder)));
}

void Workbench::folderMoved(const fs::path& from, const fs::path& to)
{
    for (const std::weak_ptr<Place>& known : m_places)
        if (const std::shared_ptr<Place> place = known.lock(); place && place->exists && sameFolder(place->folder, from))
            place->folder = to;
    if (from != to && onFolderMoved)
        onFolderMoved(from, to);
}

base::Result<fs::path> Workbench::renameProject(const fs::path& folder, const std::string& title,
                                                const std::shared_ptr<undo::Scope>& steps)
{
    const std::string clean(base::trim(title));
    if (clean.empty())
        return base::fail(errors::kNameInvalid, "empty title", {{"path", title}});
    const fs::path before = realPath(folder);
    const std::string titleBefore = titleOf(folder);
    const std::optional<RecentProject> recent = recentOf(before);
    const std::optional<fs::path> workspace = workspaceOf(folder);
    const std::shared_ptr<Place> place = placeOf(before);
    base::Result<fs::path> renamed =
        renameProjectTo(folder, clean, workspace ? freeProjectFolder(*workspace, clean, folder) : folder);
    if (renamed && (*renamed != before || titleBefore != clean))
        (steps ? steps : projectActions())->push(std::make_shared<RelocateStep>(*this, place, before, titleBefore, recent));
    return renamed;
}

base::Result<fs::path> Workbench::moveProject(const fs::path& folder, const fs::path& workspace)
{
    const fs::path before = realPath(folder);
    const std::shared_ptr<Place> place = placeOf(before);
    const std::optional<RecentProject> recent = recentOf(before);
    base::Result<fs::path> moved = moveProjectTo(folder, freeProjectFolder(workspace, describeProject(folder).title));
    if (moved)
        projectActions()->push(std::make_shared<RelocateStep>(*this, place, before, std::nullopt, recent));
    return moved;
}

base::Result<TrashItem> Workbench::trashProject(const fs::path& folder)
{
    if (const OpenProject* open = findByFolder(folder))
        close(open->id());
    base::Result<TrashItem> item = moveToTrash(folder);
    projectGone(folder, item.has_value());
    return item;
}

void Workbench::projectGone(const fs::path& folder, bool gone)
{
    if (const std::optional<fs::path> workspace = workspaceOf(folder))
        m_listings.erase(*workspace);
    if (!gone)
        return;
    forgetRecent(folder);
    if (onFolderDeleted)
        onFolderDeleted(folder);
}

base::Result<> Workbench::deleteProject(const fs::path& folder, bool permanently)
{
    const std::shared_ptr<Place> place = placeOf(folder);
    if (permanently)
    {
        if (const OpenProject* open = findByFolder(folder))
            close(open->id());
        const base::Result<> deleted = project::deleteFolder(folder);
        projectGone(folder, deleted.has_value());
        place->exists = !deleted;
        return deleted;
    }
    std::optional<RecentProject> recent = recentOf(folder);
    base::Result<TrashItem> item = trashProject(folder);
    if (!item)
        return base::fail(item.error());
    place->exists = false;
    projectActions()->push(std::make_shared<ProjectStep>(*this, place, std::move(*item), std::move(recent)));
    return {};
}

} // namespace b2op::project
