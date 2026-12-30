#pragma once

#include "base/Result.h"
#include "project/Project.h"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

// Folders of projects, and what is done to whole project folders.
namespace b2op::project
{

/// A project folder inside a workspace.
struct WorkspaceEntry
{
    std::filesystem::path folder;
    /// From the manifest, else the folder's name.
    std::string title;
    std::string id;
    /// Editor version that saved it; empty if unknown.
    std::string version;
    /// Seconds since 1970 of the last change of its manifest or main.py.
    long long updated = 0;
};

/// The project folders of a workspace, by name.
base::Result<std::vector<WorkspaceEntry>> listWorkspace(const std::filesystem::path& workspace);
/// Title and id of a project folder without reading all of it.
WorkspaceEntry describeProject(const std::filesystem::path& folder);

/// A free folder name in `workspace` for a project called `title`: "my_robot", "my_robot_2", …
std::filesystem::path freeProjectFolder(const std::filesystem::path& workspace, const std::string& title,
                                        const std::filesystem::path& except = {});

/// Renames a folder. Fails if the target exists.
base::Result<> renameFolder(const std::filesystem::path& from, const std::filesystem::path& to);
/// Copies a whole folder, which must not exist yet.
base::Result<> copyFolder(const std::filesystem::path& from, const std::filesystem::path& to);
/// Something in the system's trash.
struct TrashItem
{
    /// Where the trash keeps it, and the note of the trash about it.
    std::filesystem::path stored;
    std::filesystem::path info;
};
/// A file or folder into the system's trash. Fails with errors::kTrash where there is none; then
/// the caller may ask to delete it.
base::Result<TrashItem> moveToTrash(const std::filesystem::path& path);
/// Takes it out of the trash again and puts it at `to`, where nothing may be. Fails with
/// errors::kTrashGone when the trash was emptied.
base::Result<> restoreFromTrash(const TrashItem& item, const std::filesystem::path& to);
/// For good.
base::Result<> deleteFolder(const std::filesystem::path& path);

/// Two running copies of the program must not change the same project. The lock goes when the
/// object goes, or with the program.
class ProjectLock
{
  public:
    virtual ~ProjectLock() = default;
    /// Fails with errors::kLocked if another program holds it. `locks` is a folder for the lock
    /// files.
    static base::Result<std::unique_ptr<ProjectLock>> acquire(const std::filesystem::path& locks,
                                                              const std::filesystem::path& project);
};

/// The real path, as far as it exists: the same project opened by two paths is one.
std::filesystem::path realPath(const std::filesystem::path& path);

} // namespace b2op::project
