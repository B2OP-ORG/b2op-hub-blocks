#include "project/Versions.h"

#include "base/BuildInfo.h"
#include "base/Version.h"

#include <charconv>

namespace b2op::project
{

namespace
{

/// parseInt(): the digits at the start, or 0.
int leadingNumber(std::string_view text)
{
    int value = 0;
    std::from_chars(text.data(), text.data() + text.size(), value);
    return value;
}

base::Version loose(std::string_view text)
{
    if (const std::optional<base::Version> version = base::Version::parse(text))
        return *version;
    base::Version version;
    const std::size_t dash = text.find('-');
    std::string_view core = text.substr(0, dash);
    if (dash != std::string_view::npos)
        version.preRelease = std::string(text.substr(dash + 1));
    int* const parts[] = {&version.major, &version.minor, &version.patch};
    for (int* part : parts)
    {
        const std::size_t dot = core.find('.');
        *part = leadingNumber(core.substr(0, dot));
        if (dot == std::string_view::npos)
            break;
        core.remove_prefix(dot + 1);
    }
    return version;
}

} // namespace

std::string majorMinor(std::string_view version)
{
    const base::Version v = loose(version);
    return std::to_string(v.major) + "." + std::to_string(v.minor);
}

Compat projectCompat(std::string_view projectVersion, std::string_view editor)
{
    if (projectVersion.empty())
        return Compat::Same;
    const base::Version a = loose(projectVersion);
    const base::Version b = loose(editor);
    if (a.major != b.major)
        return a.major > b.major ? Compat::Newer : Compat::Older;
    if (a.minor != b.minor)
        return a.minor > b.minor ? Compat::Newer : Compat::Older;
    return Compat::Same;
}

Compat projectCompat(std::string_view projectVersion)
{
    return projectCompat(projectVersion, base::appVersion());
}

std::string stampVersion(std::string_view projectVersion, std::string_view editor)
{
    if (!projectVersion.empty() && projectCompat(projectVersion, editor) == Compat::Same &&
        loose(projectVersion) > loose(editor))
        return std::string(projectVersion);
    return std::string(editor);
}

std::string stampVersion(std::string_view projectVersion)
{
    return stampVersion(projectVersion, base::appVersion());
}

} // namespace b2op::project
