#pragma once

#include "base/Json.h"
#include "project/Project.h"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Project ⇄ plain files, in the layout shared by project folders, zip files and the copy on a
// hub. Ported from src/project/serialize.ts and legacyRoles.ts.
//
//   main.py, lib/x.py, img.png …     the project files, as they are
//   b2op-project.json                manifest: id, title, settings, modes, folders, hubs, …
//   .b2op-originals/<sha256>         full images that image files were cropped from
namespace b2op::project
{

inline constexpr std::string_view kManifestName = "b2op-project.json";
inline constexpr std::string_view kOriginalsDir = ".b2op-originals";
inline constexpr std::string_view kManifestFormat = "b2op-project";
inline constexpr int kManifestVersion = 3;

/// The originals folder or something in it: data of the editor, not of the project.
bool isOriginalsPath(std::string_view path);

struct ManifestOptions
{
    /// Where image files came from. The hub's copy leaves them out.
    bool sources = true;
    /// Zip exports are copies and leave the id out.
    bool withId = true;
    /// Paths in "hubs" as they are named on the hub; the firmware reads them.
    bool hubPaths = false;
};
base::Json manifestOf(const Project& project, const ManifestOptions& options = {});
/// Two spaces, final line break: what both apps write.
std::string manifestText(const Project& project, const ManifestOptions& options = {});
/// A manifest of any version, or nothing if it is not one.
std::optional<base::Json> parseManifest(std::string_view text);

/// What a project was read from.
struct Entries
{
    /// Path → bytes. The manifest and originals may be among them.
    std::map<std::string, std::string> files;
    /// Folders, also empty ones.
    std::vector<std::string> folders;
    /// Hashes of the originals that exist, when they are not among `files`.
    std::set<std::string> originals;
};

struct Imported
{
    Project project;
    /// Neither text in UTF-8 nor an image.
    std::vector<std::string> skipped;
    /// The manifest had no id: a new one was made up, and it needs saving.
    bool newId = false;
    bool hadManifest = false;
    /// The manifest was from before hub bindings, or of another format: saving rewrites it.
    bool migrated = false;
    /// Bytes of the originals among `files`, by hash, checked.
    std::map<std::string, std::string> originals;
};

/// Builds a project from files. The title comes from the manifest, else `fallbackTitle`.
Imported projectFromEntries(const Entries& entries, const std::string& fallbackTitle);

/// The project as files, for a zip. `originals` are the bytes of the original images by hash;
/// sources whose original is missing are left out.
struct Exported
{
    std::vector<std::pair<std::string, std::string>> files;
    std::vector<std::string> emptyFolders;
};
Exported projectToEntries(const Project& project, const std::map<std::string, std::string>& originals,
                          const ManifestOptions& options = {});

/// Valid UTF-8, as TextDecoder with `fatal` accepts it.
bool isUtf8(std::string_view bytes);

} // namespace b2op::project
