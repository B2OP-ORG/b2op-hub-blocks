#include "ToolLocatorPlatform.h"

#include "base/Strings.h"

namespace b2op::base::detail
{

std::vector<std::filesystem::path> wellKnownPrograms(Tool tool, const Environment& environment)
{
    std::vector<std::filesystem::path> directories;
    // pipx and uv install here. A program started from the desktop often lacks it in PATH.
    if (const std::optional<std::string> home = environment.get("HOME"); home && home->starts_with('/'))
        directories.push_back(std::filesystem::path(*home) / ".local/bin");
    directories.insert(directories.end(), {"/usr/local/bin", "/usr/bin"});

    std::vector<std::filesystem::path> programs;
    for (const std::filesystem::path& directory : directories)
    {
        programs.push_back(directory / toolName(tool));
        if (tool == Tool::Esptool)
            programs.push_back(directory / "esptool.py");
    }
    return programs;
}

bool isStoreAlias(const std::filesystem::path&)
{
    return false;
}

} // namespace b2op::base::detail
