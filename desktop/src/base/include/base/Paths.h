#pragma once

#include "base/Environment.h"
#include "base/Result.h"

#include <filesystem>
#include <optional>

namespace b2op::base
{

/// Where the app keeps its files. The directories may not exist yet.
struct Paths
{
    std::filesystem::path executable;
    /// Settings the user would want on another computer too.
    std::filesystem::path config;
    /// Files the app needs and manages itself.
    std::filesystem::path data;
    /// Logs, window layout, recent files.
    std::filesystem::path state;
    /// Can be deleted at any time.
    std::filesystem::path cache;
    /// The user's documents folder, where new projects are suggested.
    std::filesystem::path documents;
    /// Read-only app data, or nothing when the installation is incomplete.
    std::optional<std::filesystem::path> resources;
    /// External programs inside the package, only in the full variant.
    std::optional<std::filesystem::path> tools;
};

/// Paths for this program and user.
Result<Paths> locatePaths();
/// Same, for another executable and environment. On Windows only `executable` has an effect:
/// the user's folders come from the system, not from variables.
Result<Paths> locatePaths(const std::filesystem::path& executable, const Environment& environment);

} // namespace b2op::base
