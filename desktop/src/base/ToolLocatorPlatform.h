#pragma once

#include "base/ToolLocator.h"

namespace b2op::base::detail
{

/// Programs in folders where this system's installers put them although they are not in the
/// PATH. Best first; entries may not exist.
std::vector<std::filesystem::path> wellKnownPrograms(Tool tool, const Environment& environment);

/// The Microsoft Store's "python.exe", which is there without Python being installed. An
/// installed Python from the Store sits in the same folder, so only a failed start tells.
bool isStoreAlias(const std::filesystem::path& program);

} // namespace b2op::base::detail
