#pragma once

#include "base/Result.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace b2op::base
{

/// Whole file, byte for byte.
Result<std::string> readFile(const std::filesystem::path& file);

/// Replaces the file in one step: after a crash or a full disk the old content is still
/// there. Creates missing directories. A symbolic link stays, its target is replaced.
Result<> writeFile(const std::filesystem::path& file, std::string_view content);

} // namespace b2op::base
