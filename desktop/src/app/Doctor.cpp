#include "app/Doctor.h"

#include "Libraries.h"
#include "base/BuildInfo.h"
#include "base/ErrorKeys.h"
#include "base/Strings.h"

#include <fmt/format.h>

#include <iterator>

namespace b2op::app
{

namespace
{

std::string_view originText(base::ToolOrigin origin)
{
    switch (origin)
    {
    case base::ToolOrigin::Settings:
        return "from the settings";
    case base::ToolOrigin::Bundled:
        return "bundled";
    case base::ToolOrigin::Path:
        return "from PATH";
    case base::ToolOrigin::WellKnown:
        break;
    }
    return "from a well-known folder";
}

std::string reasonText(const base::Error& error)
{
    if (error.key == base::errors::kToolStorePlaceholder)
        return "Microsoft Store placeholder, Python is not installed";
    if (error.key == base::errors::kToolTooOld)
        return "too old: " + error.detail;
    if (error.key == base::errors::kToolTooNew)
        return "too new: " + error.detail;
    return error.detail;
}

std::string optionalPath(const std::optional<std::filesystem::path>& path, std::string_view missing)
{
    return path ? base::pathToUtf8(*path) : std::string(missing);
}

} // namespace

std::string doctorReport(const base::Paths& paths, const base::ToolLocator& tools)
{
    std::string text;
    auto out = std::back_inserter(text);
    const auto row = [&](std::string_view name, std::string_view value) {
        fmt::format_to(out, "  {:<12} {}\n", name, value);
    };

    fmt::format_to(out, "{} {}\n", base::kAppName, base::appVersion());
    row("build", fmt::format("{}, {}", base::buildType(), base::buildPlatform()));
    row("libraries", libraryVersions());

    fmt::format_to(out, "\nDirectories\n");
    row("program", base::pathToUtf8(paths.executable));
    row("resources", optionalPath(paths.resources, "MISSING, the installation is incomplete"));
    row("tools", optionalPath(paths.tools, "not in this package"));
    row("config", base::pathToUtf8(paths.config));
    row("data", base::pathToUtf8(paths.data));
    row("state", base::pathToUtf8(paths.state));
    row("cache", base::pathToUtf8(paths.cache));
    row("documents", base::pathToUtf8(paths.documents));

    fmt::format_to(out, "\nExternal programs\n");
    for (const base::Tool tool : base::allTools())
    {
        const base::ToolLookup lookup = tools.locate(tool);
        if (lookup.tool)
        {
            row(base::toolName(tool),
                fmt::format("{}  {}  ({})", lookup.tool->version.toString(), base::pathToUtf8(lookup.tool->program),
                            originText(lookup.tool->origin)));
        }
        else
        {
            row(base::toolName(tool), lookup.rejected.empty() ? "not found" : "not usable");
        }
        for (const base::RejectedTool& rejected : lookup.rejected)
        {
            row("", fmt::format("skipped {}  ({}): {}", base::pathToUtf8(rejected.program), originText(rejected.origin),
                                reasonText(rejected.reason)));
        }
    }
    return text;
}

} // namespace b2op::app
