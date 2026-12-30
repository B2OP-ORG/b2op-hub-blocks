#pragma once

#include "project/Workspace.h"

#include <expected>
#include <filesystem>
#include <memory>
#include <string>

// System-specific part of Workspace.cpp.
namespace b2op::project::detail
{

/// Moves a file or folder into the system's trash, never deletes it. The error is technical text.
std::expected<TrashItem, std::string> trash(const std::filesystem::path& path);
/// Holds `file` locked against other processes until the object goes; null if somebody else
/// holds it. `key` is written into the file, for people who look.
std::unique_ptr<ProjectLock> lockFile(const std::filesystem::path& file, const std::string& key);

} // namespace b2op::project::detail
