#pragma once

#include "base/Result.h"
#include "project/Manifest.h"
#include "project/Project.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Projects as folders on disk, in the layout of Manifest.h. Ported from
// src/project/backends/folder.ts. Writes only what changed since the last read or write,
// deletes only files that were read or written as project files, never touches hidden folders
// or caches, and remembers modification times to notice changes made by other programs.
namespace b2op::project
{

inline constexpr std::size_t kMaxFiles = 2000;
inline constexpr std::uintmax_t kMaxFileBytes = 16 * 1024 * 1024;

/// Cheap fingerprint of bytes, for "has it changed".
std::string contentHash(std::string_view bytes);

/// Folders that are never project folders: caches, version control, editors.
bool skipFolderName(std::string_view name);

/// When and how large a file was.
struct Stamp
{
    std::int64_t time = 0;
    std::uintmax_t size = 0;
    friend bool operator==(const Stamp&, const Stamp&) = default;
};

/// What this program last read from a project folder or wrote to it.
struct DiskState
{
    /// Path → contentHash() of what is on disk, as far as is known.
    std::map<std::string, std::string> written;
    /// Path → stamp seen, for the project's files and the manifest.
    std::map<std::string, Stamp> stamps;
    /// The project's folders on disk.
    std::set<std::string> folders;
};

struct FolderRead
{
    Imported imported;
    DiskState state;
    /// Larger than kMaxFileBytes: left on disk, not part of the project.
    std::vector<std::string> tooLarge;
    /// Names that differ only in case; a problem on Windows and macOS.
    std::vector<std::string> caseConflicts;
};

/// Reads a project folder. The title falls back to the folder's name.
base::Result<FolderRead> readProjectFolder(const std::filesystem::path& folder);

/// Writes a project into its folder: the changed files, and the manifest if that changed. Files
/// that the project no longer has go, but only those in `state`. `state` is updated with what
/// was done, also when it fails halfway, so the next call goes on from there.
/// `originals` are bytes of original images to add (from a zip, or a copied project).
/// With `changedOnDisk`, files that another program changed since `state` are not overwritten
/// or deleted, but listed there.
base::Result<> writeProjectFolder(const std::filesystem::path& folder, const Project& project, DiskState& state,
                                  const std::map<std::string, std::string>& originals = {},
                                  std::vector<std::string>* changedOnDisk = nullptr);

/// What changed on disk since `state`: paths of project files and the manifest that were added,
/// changed or removed.
struct DiskChanges
{
    std::vector<std::string> changed;
    std::vector<std::string> added;
    std::vector<std::string> removed;
    bool empty() const { return changed.empty() && added.empty() && removed.empty(); }
};
base::Result<DiskChanges> diskChanges(const std::filesystem::path& folder, const DiskState& state);

/// Reads the bytes of a file of the project folder and records them in `state`, as when the
/// project was read.
base::Result<std::string> readProjectFile(const std::filesystem::path& folder, const std::string& path,
                                          DiskState& state);

/// Bytes of the original images that a project's image files name, by hash.
std::map<std::string, std::string> readOriginals(const std::filesystem::path& folder, const Project& project);

/// A folder that holds a project: a manifest or a Python file at its top.
bool looksLikeProject(const std::filesystem::path& folder);

} // namespace b2op::project
