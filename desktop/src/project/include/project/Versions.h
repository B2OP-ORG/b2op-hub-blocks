#pragma once

#include <string>
#include <string_view>

// Which editor version may change a project. Ported from the section "Project versions" of
// src/version/versions.ts: versions with the same major.minor are compatible.
namespace b2op::project
{

/// "2.8" of "2.8.3-beta.1".
std::string majorMinor(std::string_view version);

enum class Compat
{
    Same,
    /// Saved by a newer editor: never written by this one.
    Newer,
    /// Saved by an older editor: migrated after asking.
    Older,
};
/// No version: saved before projects had one, which counts as the same.
Compat projectCompat(std::string_view projectVersion, std::string_view editor);
Compat projectCompat(std::string_view projectVersion);

/// What a compatible project records when this editor saves it: the higher of both versions.
std::string stampVersion(std::string_view projectVersion, std::string_view editor);
std::string stampVersion(std::string_view projectVersion);

} // namespace b2op::project
