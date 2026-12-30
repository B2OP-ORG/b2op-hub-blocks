#pragma once

#include "base/Result.h"
#include "project/Manifest.h"

#include <map>
#include <string>
#include <string_view>

// Zip export and import of a project, in the layout of Manifest.h. Ported from
// src/project/zip.ts.
namespace b2op::project
{

/// The project in a zip, with the originals of its images. A copy: the id is left out.
base::Result<std::string> projectToZip(const Project& project, const std::map<std::string, std::string>& originals);

/// A project from any zip. One folder around everything is removed; without a fallback title
/// its name is the title.
base::Result<Imported> zipToProject(std::string_view zip, const std::string& fallbackTitle);

} // namespace b2op::project
