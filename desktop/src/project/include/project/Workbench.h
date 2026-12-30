#pragma once

#include "base/Background.h"
#include "base/MainQueue.h"
#include "base/Result.h"
#include "project/Folder.h"
#include "project/Project.h"
#include "undo/Store.h"
#include "project/Versions.h"
#include "project/Workspace.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace b2op::project
{

/// A project that is open: its folder, what is in it, and what is not saved yet. Several can be
/// open at once. Belongs to the main thread.
class OpenProject
{
  public:
    /// Stable while it is open, also when its folder is renamed.
    int id() const { return m_id; }
    const std::filesystem::path& folder() const { return m_folder; }
    const Project& project() const { return m_project; }
    /// Another program holds it, or it is from a newer version: nothing is saved.
    bool isReadOnly() const { return m_readOnly; }
    /// Only in memory, see Workbench::openTemporary(). It has no folder.
    bool isTemporary() const { return m_folder.empty(); }
    /// Counts every change, also from disk: whoever shows it can tell that it changed.
    unsigned revision() const { return m_revision; }
    /// Changes that are not on disk yet.
    bool isDirty() const { return m_revision != m_savedRevision; }
    bool isSaving() const { return m_writing; }
    /// Of the last attempt to save; stays until saving works again.
    const std::optional<base::Error>& saveError() const { return m_saveError; }
    /// Changed here since it was last read from disk or written.
    bool isFileDirty(const std::string& path) const;
    /// Files that were left out when it was read, and why: for the user.
    const std::vector<std::string>& notes() const { return m_notes; }

  private:
    friend class Workbench;

    int m_id = 0;
    std::filesystem::path m_folder;
    Project m_project;
    DiskState m_disk;
    bool m_readOnly = false;
    std::unique_ptr<ProjectLock> m_lock;
    unsigned m_revision = 1;
    unsigned m_savedRevision = 1;
    bool m_writing = false;
    /// Counts writes, so that the result of an older look at the disk is ignored.
    unsigned m_diskEpoch = 0;
    std::optional<std::chrono::steady_clock::time_point> m_saveDue;
    std::optional<base::Error> m_saveError;
    std::vector<std::string> m_notes;
    /// Original images to write with the next save, by hash.
    std::map<std::string, std::string> m_originals;
};

/// A project folder that was opened lately.
struct RecentProject
{
    std::filesystem::path folder;
    std::string title;
    /// Seconds since 1970.
    long long opened = 0;
};

/// Everything about projects that the program does: workspaces, open projects, saving, and
/// noticing changes made by other programs. Belongs to the main thread; files are read and
/// written on a thread of its own.
class Workbench
{
  public:
    using Clock = std::chrono::steady_clock;

    struct Needs
    {
        base::MainQueue& queue;
        /// The program's undo steps. Null: a store of its own.
        undo::Store* undo = nullptr;
        /// Workspaces, open and recent projects. Empty: not saved.
        std::filesystem::path stateFile;
        /// Folder of the lock files.
        std::filesystem::path locks;
        /// New projects go here. Created when it is first needed.
        std::filesystem::path defaultWorkspace;
        std::chrono::milliseconds saveDelay = std::chrono::milliseconds(800);
        std::chrono::milliseconds retryDelay = std::chrono::seconds(5);
        std::chrono::milliseconds pollInterval = std::chrono::seconds(3);
    };
    explicit Workbench(Needs needs);
    /// Saves what is not saved yet.
    ~Workbench();
    Workbench(const Workbench&) = delete;
    Workbench& operator=(const Workbench&) = delete;

    // ── Workspaces ───────────────────────────────────────────────────────────────────────

    /// In the order they were added. The default one need not be among them: it can be removed
    /// from the list like the others, and comes back when a project is put into it.
    const std::vector<std::filesystem::path>& workspaces() const { return m_workspaces; }
    const std::filesystem::path& defaultWorkspace() const { return m_needs.defaultWorkspace; }
    /// Another folder for new projects. It is added to the list; the old one stays in it.
    void setDefaultWorkspace(const std::filesystem::path& folder);
    bool isDefaultWorkspace(const std::filesystem::path& folder) const;
    void addWorkspace(const std::filesystem::path& folder);
    void removeWorkspace(const std::filesystem::path& folder);
    /// The projects in a workspace, as last looked at.
    const std::vector<WorkspaceEntry>& listing(const std::filesystem::path& workspace);
    /// Looks at the workspaces again.
    void refreshListings();
    /// The workspace that holds a project folder, or nothing.
    std::optional<std::filesystem::path> workspaceOf(const std::filesystem::path& folder) const;

    const std::vector<RecentProject>& recent() const { return m_recent; }
    void forgetRecent(const std::filesystem::path& folder);
    /// Folders that were open when the program ended last.
    std::vector<std::filesystem::path> lastOpen() const { return m_lastOpen; }

    // ── Opening and closing ──────────────────────────────────────────────────────────────

    /// A project folder that has been read and waits to be opened, perhaps after a question.
    struct Opening
    {
        std::filesystem::path folder;
        FolderRead read;
        Compat compat = Compat::Same;
        /// Null if another program holds the project.
        std::unique_ptr<ProjectLock> lock;
    };
    /// Reads a folder on the background thread. `done` comes on the main thread.
    void read(const std::filesystem::path& folder,
              std::function<void(base::Result<std::shared_ptr<Opening>>)> done);
    /// Opens what was read. `migrate`: an older project becomes this version's at the next save.
    OpenProject& adopt(Opening& opening, bool readOnly, bool migrate = false);
    /// Makes a project that exists only in memory, to run it on a hub. It is read-only and not
    /// among projects(); find() knows it until the program ends. One with the same Project::id
    /// takes the place of the one before and keeps its number. Returns the number.
    int openTemporary(Project project);
    /// Saves first. Its lock goes.
    void close(int id);
    /// Also finds temporary ones.
    OpenProject* find(int id) const;
    OpenProject* findByFolder(const std::filesystem::path& folder) const;
    const std::vector<std::unique_ptr<OpenProject>>& projects() const { return m_projects; }
    /// The project that commands without a choice of their own act on.
    OpenProject* active() const { return find(m_active); }
    void setActive(int id);

    // ── Changes ──────────────────────────────────────────────────────────────────────────

    /// The bytes of an original image (by its hash) of project `id`: stored with it or about to be.
    std::optional<std::string> original(int id, const std::string& hash) const;
    /// Original images (by hash) to store with the project's next save.
    void addOriginals(int id, std::map<std::string, std::string> originals);

    undo::Store& undoStore() { return *m_undo; }
    /// The undo steps of a file, of all its editors. It follows the file when that is renamed.
    std::shared_ptr<undo::Scope> history(int id, const std::string& path);
    /// New content of a file. Recording it for undo is the editor's part.
    void setContent(int id, const std::string& path, std::string content);
    /// Switches a file between Python and blocks with new content, as one undo step.
    void switchMode(int id, const std::string& path, FileMode mode, std::string content);
    /// Counts the switches of a file, also those undone and made again.
    unsigned modeSwitches(int id, const std::string& path);
    /// Any other change. The function returns a problem to refuse it; then nothing changes.
    Outcome change(int id, const std::function<Outcome(Project&)>& what);

    /// Undo steps of what is done to whole files and folders: add(), rename*(), trashEntry().
    /// Those of a project go when it is closed.
    std::shared_ptr<undo::Scope> fileActions();
    /// As change(), for one that creates files and folders or replaces files.
    Outcome add(int id, const std::function<Outcome(Project&)>& what);
    Outcome renameFile(int id, const std::string& from, const std::string& to);
    Outcome renameFolder(int id, const std::string& from, const std::string& to);
    /// The new content of a file, for either direction.
    using ContentChange = std::function<std::string(const std::string& content, undo::Direction direction)>;
    /// Changes a file that names the one just renamed. It is undone with the renaming.
    void changeWithRename(int id, const std::string& path, ContentChange change);
    /// Moves a file, or a folder with everything in it, to the system's trash. Fails with
    /// errors::kTrash where there is none; then the caller may ask to delete it for good.
    base::Result<> trashEntry(int id, const std::string& path);
    /// For good, without an undo step.
    void deleteFile(int id, const std::string& path);
    void deleteFolder(int id, const std::string& path);

    // ── Whole projects ───────────────────────────────────────────────────────────────────

    /// Undo steps of what is done to whole projects.
    std::shared_ptr<undo::Scope> projectActions();
    /// A new project folder in a workspace. Returns its folder.
    base::Result<std::filesystem::path> createProject(const std::filesystem::path& workspace, const std::string& title,
                                                      FileMode kind);
    /// A project from a zip or a hub, as a new project folder with a new id.
    base::Result<std::filesystem::path> importProject(const std::filesystem::path& workspace, Imported imported);
    /// The title, and for a project in a workspace also its folder. Returns the folder. The undo
    /// step goes to `steps`, by default to projectActions().
    base::Result<std::filesystem::path> renameProject(const std::filesystem::path& folder, const std::string& title,
                                                      const std::shared_ptr<undo::Scope>& steps = nullptr);
    /// A copy with a new id, next to it or in another workspace.
    base::Result<std::filesystem::path> copyProject(const std::filesystem::path& folder,
                                                    const std::filesystem::path& workspace, bool sameTitle);
    /// Into another workspace; it keeps its id.
    base::Result<std::filesystem::path> moveProject(const std::filesystem::path& folder,
                                                    const std::filesystem::path& workspace);
    /// To the trash, or for good (then without an undo step). An open project is closed first.
    base::Result<> deleteProject(const std::filesystem::path& folder, bool permanently);

    // ── Saving ───────────────────────────────────────────────────────────────────────────

    /// Saves without waiting for the usual delay: before running, when the window loses focus.
    void saveSoon();
    /// Writes every changed project now, on this thread. False if one of them failed.
    bool saveAllNow();
    /// Projects whose last save failed.
    std::vector<const OpenProject*> unsaved() const;
    /// When tick() wants to be called next.
    std::optional<Clock::time_point> nextWake() const;
    /// Saves what is due and looks at the disk now and then.
    void tick(Clock::time_point now = Clock::now());
    /// Looks for changes made by other programs now, e.g. when the window got the focus.
    void checkDisk();

    // ── Changes from outside ─────────────────────────────────────────────────────────────

    struct Conflict
    {
        int project = 0;
        /// Empty for the manifest.
        std::string path;
        /// The file is gone on disk, while it was changed here.
        bool removed = false;
    };
    enum class Resolution
    {
        KeepMine,
        TakeDisk,
        /// Mine stays, the disk's version is added as a copy.
        KeepBoth,
    };
    /// A file was changed both here and on disk. Answer with resolve().
    std::function<void(const Conflict& conflict)> onConflict;
    void resolve(const Conflict& conflict, Resolution resolution);
    /// Files have other paths now, also by undoing. The function gives the new path of any path.
    std::function<void(int project, const std::function<std::string(const std::string&)>& move)> onFilesMoved;
    /// A project folder was renamed or moved, deleted, or has a new title; also by undoing.
    std::function<void(const std::filesystem::path& from, const std::filesystem::path& to)> onFolderMoved;
    std::function<void(const std::filesystem::path& folder)> onFolderDeleted;
    std::function<void(const std::string& projectId)> onTitleChanged;

    /// Something the user should know, as a translated text.
    std::function<void(int project, const std::string& text)> onNote;

    /// Waits for the background thread, for tests.
    void waitIdle();

  private:
    class SwitchStep;
    // FileActions.cpp
    class EntriesStep;
    class RenameStep;
    class ProjectStep;
    class RelocateStep;
    struct Removed;
    struct Place;
    undo::Outcome failedStep(int id, const base::Error& error);
    /// Writes what is not on disk yet, and waits for it. Returns the files that another program
    /// changed, which are not written.
    base::Result<std::vector<std::string>> flush(int id);
    base::Result<Removed> takeOut(int id, const std::string& path);
    base::Result<> putBack(int id, Removed& removed);
    Outcome renameNow(int id, const std::string& from, const std::string& to, bool folder);
    Outcome renameAndRecord(int id, const std::string& from, const std::string& to, bool folder);
    static bool sameFolder(const std::filesystem::path& a, const std::filesystem::path& b);
    std::shared_ptr<Place> placeOf(const std::filesystem::path& folder);
    std::string titleOf(const std::filesystem::path& folder) const;
    std::optional<RecentProject> recentOf(const std::filesystem::path& folder) const;
    void listAgain(const std::filesystem::path& folder, const std::optional<RecentProject>& recent);
    void recordCreated(const std::filesystem::path& folder);
    void folderMoved(const std::filesystem::path& from, const std::filesystem::path& to);
    base::Result<std::filesystem::path> renameProjectTo(const std::filesystem::path& folder, const std::string& title,
                                                        const std::filesystem::path& to);
    base::Result<std::filesystem::path> moveProjectTo(const std::filesystem::path& folder, const std::filesystem::path& to);
    base::Result<TrashItem> trashProject(const std::filesystem::path& folder);
    void projectGone(const std::filesystem::path& folder, bool gone);

    static std::string historyKey(int id, const std::string& path);
    /// The undo steps of a file that is gone go too.
    void forgetHistory(int id, const std::string& path);
    void moveHistory(int id, const std::string& from, const std::string& to);
    void markChanged(OpenProject& open, bool save = true);
    void startWrite(OpenProject& open);
    void finishWrite(int id, unsigned revision, unsigned epoch, DiskState state, base::Result<> result,
                     const std::vector<std::string>& changedOnDisk,
                     const std::vector<std::string>& writtenOriginals = {});
    void startPoll();
    void applyChanges(int id, unsigned epoch, const DiskChanges& changes);
    void reloadFile(OpenProject& open, const std::string& path);
    void reloadAll(OpenProject& open);
    void remember(const OpenProject& open);
    /// The default workspace stored with the state, or nothing without a state.
    std::optional<std::filesystem::path> loadState();
    void saveState() const;
    OpenProject& require(int id) const;
    /// Ends saving and the lock of a project folder before it is moved or renamed.
    void release(OpenProject& open);

    Needs m_needs;
    undo::Store m_ownUndo;
    undo::Store* m_undo;
    std::vector<std::filesystem::path> m_workspaces;
    std::map<std::filesystem::path, std::vector<WorkspaceEntry>> m_listings;
    std::vector<RecentProject> m_recent;
    std::vector<std::filesystem::path> m_lastOpen;
    std::vector<std::unique_ptr<OpenProject>> m_projects;
    std::vector<std::unique_ptr<OpenProject>> m_temporary;
    std::vector<std::weak_ptr<Place>> m_places;
    int m_active = 0;
    int m_nextId = 1;
    Clock::time_point m_nextPoll{};
    bool m_polling = false;
    /// Files waiting for the user's answer: not asked again meanwhile.
    std::set<std::pair<int, std::string>> m_asking;
    /// Functions on the main queue check it: they may come too late.
    std::shared_ptr<Workbench*> m_self = std::make_shared<Workbench*>(this);
    base::BackgroundThread m_thread;
};

} // namespace b2op::project
