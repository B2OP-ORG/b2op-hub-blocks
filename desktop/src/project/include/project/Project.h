#pragma once

#include "base/Json.h"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A project in memory: its files exactly as on disk, plus what its manifest says. Ported from
// src/project/format.ts, ops.ts, hubBindings.ts and the file operations of
// src/state/store/filesSlice.ts and foldersSlice.ts.
namespace b2op::project
{

enum class FileMode
{
    Blocks,
    Python,
};

/// Which hub runs which file: the hub with this chip id runs `entry`.
struct HubBinding
{
    /// Twelve hexadecimal digits, as in HELLO.
    std::string chipId;
    std::string entry;
    /// The hub's name when it was last seen; empty if unknown.
    std::string name;
    friend bool operator==(const HubBinding&, const HubBinding&) = default;
};

/// A file of a role from before hub bindings, still waiting for a hub.
struct UnassignedEntry
{
    std::string name;
    std::string entry;
    friend bool operator==(const UnassignedEntry&, const UnassignedEntry&) = default;
};

struct ProjectFile
{
    /// Relative to the project, "/" between folders.
    std::string path;
    /// The bytes as on disk. UTF-8 for text files.
    std::string content;
    /// An image: kept and uploaded, never edited as text.
    bool binary = false;
};

/// Everything inside a project folder that belongs to the project.
struct Project
{
    std::string id;
    std::string title;
    /// Editor version that saved it last; empty for projects from before versions.
    std::string version;
    /// The manifest's "settings": liveMode, board, fileBoards and anything unknown, in order.
    base::Json settings = base::Json{{"liveMode", false}};
    /// Path → "blocks" or "python", only where it was chosen. Order is kept.
    base::Json modes = base::Json::object();
    /// Sorted as the web app sorts them.
    std::vector<ProjectFile> files;
    /// Folders, also those without files. Sorted.
    std::vector<std::string> folders;
    std::vector<HubBinding> hubs;
    std::vector<UnassignedEntry> unassigned;
    /// Path of an image file → the original it was cropped from (bytes in .b2op-originals/).
    base::Json sources = base::Json::object();
    /// Fields of the manifest that this version does not know. They are written back.
    base::Json extra = base::Json::object();

    const ProjectFile* file(std::string_view path) const;
    ProjectFile* file(std::string_view path);
    /// A file or folder of that name exists, ignoring case.
    bool pathTaken(std::string_view path, std::string_view except = {}) const;

    std::optional<FileMode> explicitMode(std::string_view path) const;
    /// The chosen mode, or blocks if the file has a valid blocks header.
    FileMode mode(const ProjectFile& file) const;
    void setMode(std::string_view path, std::optional<FileMode> mode);

    bool liveMode() const;
    /// The board the project is written for; empty: automatic.
    std::string board() const;
    void setBoard(const std::string& board);
    std::map<std::string, std::string> fileBoards() const;
    void setFileBoard(const std::string& path, const std::string& board);

    const HubBinding* binding(std::string_view chipId) const;
    /// Binds a hub to a file, or unbinds it with nothing. A new binding goes last; the name
    /// stays if none is given.
    void bind(const std::string& chipId, const std::optional<std::string>& entry, const std::string& name = {});

    /// Sorts files and folders, adds the folders above each file, as the web app does after a
    /// change.
    void tidy();
    /// Only sorts, as the web app does when it reads a project.
    void sort();
};

/// A new random id, in the form of the web app's.
std::string newId();
/// A new project with one main.py, written by this version of the program.
Project newProject(const std::string& title, FileMode kind);

// ── Content of files ─────────────────────────────────────────────────────────────────────

inline constexpr std::string_view kBlocksHeaderPrefix = "# __blocks__: ";
inline constexpr std::string_view kSceneHeaderPrefix = "# __scene__: ";

/// A file that starts with a header line holding JSON for an editor. Both are views into the
/// text that was split.
struct SplitContent
{
    /// The header line without its line break; empty without a (valid) header.
    std::string_view header;
    /// What follows the header, or everything.
    std::string_view body;
};
/// A blocks header counts only if its JSON is valid.
SplitContent splitBlocksHeader(std::string_view content);
/// A scene header counts as soon as the line starts with its prefix.
SplitContent splitSceneHeader(std::string_view content);
/// The workspace of a new blocks file and what goes into a new one.
std::string newBlocksContent();

bool isSceneFile(const ProjectFile& file);
bool isRemoteFile(std::string_view name);
/// MIME type of an image file name, or empty for a text file.
std::string_view binaryTypeOf(std::string_view name);

// ── Kinds of files, for icons and names ──────────────────────────────────────────────────

enum class FileKind
{
    Python,
    Blocks,
    Scene,
    Remote,
    Image,
    File,
    Folder,
    Mpy,
    Json,
    Text,
    Spreadsheet,
    Config,
    Audio,
    Video,
    Archive,
    Binary,
    Font,
    Script,
    Source,
    Certificate,
};
/// From the name only, as for files on a hub.
FileKind fileKindByName(std::string_view name);
/// The content tells blocks and scenes from Python.
FileKind fileKindOf(const Project& project, const ProjectFile& file);
/// Translation key of its short name, "files.kinds.python".
std::string kindLabelKey(FileKind kind);

// ── Changes ──────────────────────────────────────────────────────────────────────────────

/// Translation key of what is wrong, with a {{path}} where it applies.
struct Problem
{
    std::string key;
    std::string path;
};
using Outcome = std::optional<Problem>;

/// Creates a file with a free name in `folder`. Returns its path.
std::string createFile(Project& project, std::string_view folder, std::string_view name, std::string content,
                       std::optional<FileMode> mode);
Outcome createFolder(Project& project, std::string_view path);
/// Renames or moves a file. Hub bindings, per-file boards and controller layouts follow it.
Outcome renameFile(Project& project, std::string_view from, std::string_view to);
Outcome renameFolder(Project& project, std::string_view from, std::string_view to);
void deleteFile(Project& project, std::string_view path);
/// With everything in it.
void deleteFolder(Project& project, std::string_view path);
/// Copy next to it, with a free name. Returns its path.
std::string duplicateFile(Project& project, std::string_view path);

struct NewFile
{
    std::string path;
    std::string content;
    bool binary = false;
};
/// Adds files, e.g. imported ones. With `overwrite` existing ones are replaced, otherwise the
/// new ones get free names. Returns the paths used.
std::vector<std::string> mergeFiles(Project& project, const std::vector<NewFile>& files, bool overwrite);

/// Moves every reference to a path that `move` changes: bindings, per-file boards, modes,
/// image sources and the files listed in controller layouts.
void retarget(Project& project, const std::function<std::string(const std::string&)>& move);

} // namespace b2op::project
