#include "base/Paths.h"

#include "base/BuildInfo.h"
#include "base/ErrorKeys.h"
#include "base/Files.h"
#include "base/Strings.h"

#include <pwd.h>
#include <system_error>
#include <unistd.h>

namespace b2op::base
{

namespace fs = std::filesystem;

namespace
{

/// Absolute path from a variable. The XDG specification says to ignore relative ones.
std::optional<fs::path> directoryFrom(const Environment& environment, const char* name)
{
    const std::optional<std::string> value = environment.get(name);
    if (!value || !value->starts_with('/'))
        return std::nullopt;
    return fs::path(*value);
}

std::optional<fs::path> homeDirectory(const Environment& environment)
{
    if (std::optional<fs::path> home = directoryFrom(environment, "HOME"))
        return home;
    const passwd* const user = getpwuid(getuid());
    if (!user || !user->pw_dir || user->pw_dir[0] != '/')
        return std::nullopt;
    return fs::path(user->pw_dir);
}

/// The documents folder has a translated name ("Dokumentumok"), set in user-dirs.dirs as
/// XDG_DOCUMENTS_DIR="$HOME/Dokumentumok".
fs::path documentsDirectory(const fs::path& configHome, const fs::path& home)
{
    const Result<std::string> file = readFile(configHome / "user-dirs.dirs");
    if (file)
    {
        for (std::string_view line : splitLines(*file))
        {
            line = trim(line);
            constexpr std::string_view prefix = "XDG_DOCUMENTS_DIR=\"";
            if (!line.starts_with(prefix) || !line.ends_with('"') || line.size() <= prefix.size())
                continue;
            line = line.substr(prefix.size(), line.size() - prefix.size() - 1);
            constexpr std::string_view homeVariable = "$HOME/";
            if (line.starts_with(homeVariable))
            {
                line.remove_prefix(homeVariable.size());
                return line.empty() ? home : home / line;
            }
            if (line.starts_with('/'))
                return fs::path(line);
        }
    }
    return home / "Documents";
}

std::optional<fs::path> firstDirectoryWith(std::initializer_list<fs::path> directories, const char* file)
{
    std::error_code error;
    for (const fs::path& directory : directories)
    {
        if (fs::exists(directory / file, error))
            return directory.lexically_normal();
    }
    return std::nullopt;
}

} // namespace

Result<Paths> locatePaths()
{
    std::error_code error;
    const fs::path executable = fs::read_symlink("/proc/self/exe", error);
    if (error)
        return fail(errors::kDirectories, "/proc/self/exe: " + error.message());
    return locatePaths(executable, Environment::current());
}

Result<Paths> locatePaths(const fs::path& executable, const Environment& environment)
{
    const std::optional<fs::path> home = homeDirectory(environment);
    if (!home)
        return fail(errors::kDirectories, "the user has no home directory");
    const auto base = [&](const char* variable, const char* fallback) {
        return directoryFrom(environment, variable).value_or(*home / fallback);
    };
    const fs::path configHome = base("XDG_CONFIG_HOME", ".config");

    Paths paths;
    paths.executable = executable;
    paths.config = configHome / kAppId;
    paths.data = base("XDG_DATA_HOME", ".local/share") / kAppId;
    paths.state = base("XDG_STATE_HOME", ".local/state") / kAppId;
    paths.cache = base("XDG_CACHE_HOME", ".cache") / kAppId;
    paths.documents = documentsDirectory(configHome, *home);

    // <prefix>/bin/b2op-hub-editor: the same layout in /usr, an AppImage and the build tree.
    const fs::path prefix = executable.parent_path().parent_path();
    paths.resources =
        firstDirectoryWith({prefix / "share" / kAppId, fs::path("/usr/share") / kAppId}, "generated/version.json");
    paths.tools = firstDirectoryWith({prefix / "lib" / kAppId / "tools"}, ".");
    return paths;
}

} // namespace b2op::base
