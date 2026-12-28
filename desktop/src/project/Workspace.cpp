#include "project/Workspace.h"

#include "base/Files.h"
#include "base/Sha256.h"
#include "base/Strings.h"
#include "project/ErrorKeys.h"
#include "project/Folder.h"
#include "project/Manifest.h"
#include "project/Paths.h"
#include "WorkspacePlatform.h"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <system_error>

namespace b2op::project
{

namespace fs = std::filesystem;

namespace
{

std::unexpected<base::Error> folderError(const char* key, const fs::path& folder, const std::string& detail)
{
    const std::string name = base::pathToUtf8(folder);
    return base::fail(key, fmt::format("{}: {}", name, detail), {{"folder", name}});
}

long long secondsOf(const fs::path& file)
{
    std::error_code error;
    const auto time = fs::last_write_time(file, error);
    if (error)
        return 0;
    const auto system = std::chrono::file_clock::to_sys(time);
    return std::chrono::duration_cast<std::chrono::seconds>(system.time_since_epoch()).count();
}

} // namespace

WorkspaceEntry describeProject(const fs::path& folder)
{
    WorkspaceEntry entry{.folder = folder, .title = base::pathToUtf8(folder.filename())};
    const fs::path manifestFile = folder / base::pathFromUtf8(kManifestName);
    if (const base::Result<std::string> bytes = base::readFile(manifestFile))
    {
        if (const std::optional<base::Json> manifest = parseManifest(*bytes))
        {
            const auto text = [&](const char* name) {
                const auto found = manifest->find(name);
                return found != manifest->end() && found->is_string() ? found->get<std::string>() : std::string();
            };
            if (const std::string title = text("title"); !base::trim(title).empty())
                entry.title = title;
            entry.id = text("id");
            entry.version = text("editorVersion");
        }
        entry.updated = secondsOf(manifestFile);
    }
    if (entry.updated == 0)
        entry.updated = secondsOf(folder / "main.py");
    return entry;
}

base::Result<std::vector<WorkspaceEntry>> listWorkspace(const fs::path& workspace)
{
    std::error_code error;
    fs::directory_iterator it(workspace, fs::directory_options::skip_permission_denied, error);
    if (error)
        return folderError(errors::kReadFolder, workspace, error.message());
    std::vector<WorkspaceEntry> result;
    for (; it != fs::directory_iterator(); it.increment(error))
    {
        if (error)
            return folderError(errors::kReadFolder, workspace, error.message());
        std::error_code typeError;
        if (!it->is_directory(typeError) || skipFolderName(base::pathToUtf8(it->path().filename())))
            continue;
        if (looksLikeProject(it->path()))
            result.push_back(describeProject(it->path()));
    }
    std::ranges::sort(result, [](const WorkspaceEntry& a, const WorkspaceEntry& b) {
        return jsLess(base::pathToUtf8(a.folder.filename()), base::pathToUtf8(b.folder.filename()));
    });
    return result;
}

fs::path freeProjectFolder(const fs::path& workspace, const std::string& title, const fs::path& except)
{
    const std::string base = sanitizeFilename(title);
    std::set<std::string> taken;
    std::error_code error;
    for (const fs::directory_entry& entry : fs::directory_iterator(workspace, error))
    {
        if (!except.empty() && entry.path() == except)
            continue;
        taken.insert(foldCase(base::pathToUtf8(entry.path().filename())));
    }
    std::string name = base;
    for (int number = 2; taken.contains(foldCase(name)); ++number)
        name = fmt::format("{}_{}", base, number);
    return workspace / base::pathFromUtf8(name);
}

base::Result<> renameFolder(const fs::path& from, const fs::path& to)
{
    std::error_code error;
    // Only the case changes: the same folder where names ignore case.
    const bool sameFolder = fs::equivalent(from, to, error);
    if (!sameFolder && fs::exists(to, error))
        return folderError(errors::kFolderExists, to, "exists");
    fs::rename(from, to, error);
    if (error)
        return folderError(errors::kWriteFolder, from, error.message());
    return {};
}

base::Result<> copyFolder(const fs::path& from, const fs::path& to)
{
    std::error_code error;
    if (fs::exists(to, error))
        return folderError(errors::kFolderExists, to, "exists");
    fs::copy(from, to, fs::copy_options::recursive, error);
    if (error)
    {
        std::error_code ignored;
        fs::remove_all(to, ignored);
        return folderError(errors::kWriteFolder, to, error.message());
    }
    return {};
}

base::Result<TrashItem> moveToTrash(const fs::path& path)
{
    std::expected<TrashItem, std::string> trashed = detail::trash(path);
    if (!trashed)
        return folderError(errors::kTrash, path, trashed.error());
    return std::move(*trashed);
}

base::Result<> restoreFromTrash(const TrashItem& item, const fs::path& to)
{
    std::error_code error;
    if (!fs::exists(fs::symlink_status(item.stored, error)))
        return folderError(errors::kTrashGone, to, "not in the trash: " + base::pathToUtf8(item.stored));
    if (fs::exists(fs::symlink_status(to, error)))
        return folderError(errors::kFolderExists, to, "exists");
    fs::create_directories(to.parent_path(), error);
    fs::rename(item.stored, to, error);
    if (error)
    {
        // Another disk by now, as the project was moved.
        fs::copy(item.stored, to, fs::copy_options::recursive | fs::copy_options::copy_symlinks, error);
        std::error_code ignored;
        if (error)
        {
            fs::remove_all(to, ignored);
            return folderError(errors::kWriteFolder, to, error.message());
        }
        fs::remove_all(item.stored, ignored);
    }
    fs::remove(item.info, error);
    return {};
}

base::Result<> deleteFolder(const fs::path& path)
{
    std::error_code error;
    fs::remove_all(path, error);
    if (error)
        return folderError(errors::kWriteFolder, path, error.message());
    return {};
}

fs::path realPath(const fs::path& path)
{
    std::error_code error;
    fs::path real = fs::weakly_canonical(fs::absolute(path, error), error);
    return error ? path.lexically_normal() : real;
}

base::Result<std::unique_ptr<ProjectLock>> ProjectLock::acquire(const fs::path& locks, const fs::path& project)
{
    std::error_code error;
    fs::create_directories(locks, error);
    std::string key = base::pathToUtf8(realPath(project));
#ifdef _WIN32
    key = foldCase(key); // Windows ignores case
#endif
    const fs::path file = locks / base::pathFromUtf8(base::sha256Hex(key).substr(0, 24) + ".lock");
    std::unique_ptr<ProjectLock> lock = detail::lockFile(file, key);
    if (!lock)
        return folderError(errors::kLocked, project, "locked by another program");
    return lock;
}

} // namespace b2op::project
