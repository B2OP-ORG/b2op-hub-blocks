#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Paths inside a project ("lib/util.py", always "/") and on a hub ("/sd/x"). Ported from
// src/project/paths.ts, src/utils/sanitize.ts and the path helpers of src/run/deviceSync.ts.
namespace b2op::project
{

/// "/" separators, no slashes at the ends, no empty or "." parts, spaces around parts removed.
/// Nothing if the path leaves the project ("..") or is empty.
std::optional<std::string> normalizeRelPath(std::string_view path);
/// Folder of a path, "" at the top.
std::string relDirname(std::string_view path);
std::string relBaseName(std::string_view path);
std::string relJoin(std::string_view folder, std::string_view name);
/// Every folder above a path, outermost first: "a/b/c.py" gives "a", "a/b".
std::vector<std::string> ancestorDirs(std::string_view path);
/// The path is `folder` or inside it.
bool isWithin(std::string_view path, std::string_view folder);

/// A name not taken yet: "_1", "_2" … before the extension.
std::string uniqueName(std::string_view name, const std::function<bool(const std::string&)>& taken);

/// ASCII lower case, for comparing names the way file systems that ignore case do.
std::string foldCase(std::string_view text);
/// Order of JavaScript's default sort(): by UTF-16 code units. Same as bytes for nearly all text.
bool jsLess(std::string_view a, std::string_view b);

/// What is wrong with one part of a path on some system, as a translation key, or nothing. Every
/// platform checks the rules of all of them, so that projects stay portable: no characters
/// that Windows forbids, no names such as "CON", no dot or space at the end.
std::optional<std::string> checkNamePart(std::string_view part);
/// Same for each part of a project path.
std::optional<std::string> checkRelPath(std::string_view path);

/// Lower-case slug for folder names: "My Robot!" gives "my_robot". Never empty.
std::string sanitizeFilename(std::string_view name);

// ── On the hub ───────────────────────────────────────────────────────────────────────────

std::string devJoin(std::string_view folder, std::string_view name);
std::string devParent(std::string_view path);
std::string devBaseName(std::string_view path);
/// One part of a path made safe for the FAT file system of the SD card; keeps case and
/// extension.
std::string sanitizeSegment(std::string_view part);
/// A project path as it is named on the hub.
std::string deviceRelPath(std::string_view path);

} // namespace b2op::project
