#include "base/ToolLocator.h"

#include "ToolLocatorPlatform.h"
#include "base/ErrorKeys.h"
#include "base/Process.h"
#include "base/Strings.h"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <set>
#include <string>
#include <utility>

namespace b2op::base
{

namespace
{

struct ToolSpec
{
    std::string_view name;
    /// Names of the executable, best first.
    std::vector<std::string_view> programs;
    /// Argument that makes it print its version.
    std::string versionArgument;
    Version minimum;
    /// First version that does not work, if known.
    std::optional<Version> limit;
};

const ToolSpec& spec(Tool tool)
{
    static const ToolSpec python{
        "python3",
#ifdef _WIN32
        {"python3", "python"},
#else
        {"python3", "python", "python3.15", "python3.14", "python3.13", "python3.12", "python3.11", "python3.10"},
#endif
        "--version",
        {3, 10, 0, {}},
        Version{4, 0, 0, {}},
    };
    static const ToolSpec esptool{
        "esptool",
#ifdef _WIN32
        {"esptool"},
#else
        {"esptool", "esptool.py"},
#endif
        "version",   {4, 7, 0, {}}, Version{6, 0, 0, {}},
    };
    // The configuration the editor passes is that of ty 1.x (desktop/tools/lsp-acceptance).
    static const ToolSpec ty{"ty", {"ty"}, "--version", {1, 0, 0, {}}, Version{2, 0, 0, {}}};

    switch (tool)
    {
    case Tool::Python:
        return python;
    case Tool::Esptool:
        return esptool;
    case Tool::Ty:
        break;
    }
    return ty;
}

std::string neededVersions(const ToolSpec& tool)
{
    const std::string from = fmt::format("{}.{}", tool.minimum.major, tool.minimum.minor);
    return tool.limit ? fmt::format("{} – {}.x", from, tool.limit->major - 1) : from + "+";
}

/// Starts the program, reads its version and checks it.
Result<Version> probe(Tool tool, const std::filesystem::path& program, const Environment& environment,
                      const std::stop_token& stop)
{
    const ToolSpec& wanted = spec(tool);
    const std::string name(wanted.name);
    ProcessOptions options;
    options.program = program;
    options.arguments = {wanted.versionArgument};
    options.environment = environment;
    // A Python program on a slow disk takes its time when it starts for the first time.
    const Result<ProcessOutput> output = runProcess(std::move(options), std::chrono::seconds(20), {}, stop);
    if (!output)
        return fail(errors::kToolBroken, output.error().detail, {{"tool", name}});

    const std::string text = output->output + "\n" + output->error; // Python 2 used stderr
    const std::optional<Version> version = Version::find(text);
    if (output->exitCode != 0 || !version)
    {
        if (detail::isStoreAlias(program))
            return fail(errors::kToolStorePlaceholder, pathToUtf8(program), {{"tool", name}});
        const std::string_view said = trim(text);
        return fail(errors::kToolBroken, fmt::format("exit code {}, output: {}", output->exitCode, said.substr(0, 500)),
                    {{"tool", name}});
    }

    const auto wrongVersion = [&](const char* key) {
        const std::string needed = neededVersions(wanted);
        return fail(key, fmt::format("version {}, needed {}", version->toString(), needed),
                    {{"tool", name}, {"version", version->toString()}, {"needed", needed}});
    };
    if (*version < wanted.minimum)
        return wrongVersion(errors::kToolTooOld);
    if (wanted.limit && *version >= *wanted.limit)
        return wrongVersion(errors::kToolTooNew);
    return *version;
}

} // namespace

std::span<const Tool> allTools()
{
    static constexpr std::array tools{Tool::Python, Tool::Esptool, Tool::Ty};
    return tools;
}

std::string_view toolName(Tool tool)
{
    return spec(tool).name;
}

ToolLocator::ToolLocator(Options options) : m_options(std::move(options)) {}

ToolLookup ToolLocator::locate(Tool tool, std::stop_token stop) const
{
    const ToolSpec& wanted = spec(tool);
    const std::string name(wanted.name);
    std::vector<RejectedTool> rejected;

    if (const auto setting = m_options.settings.find(tool); setting != m_options.settings.end())
    {
        Result<Version> version = probe(tool, setting->second, m_options.environment, stop);
        if (version)
            return {ToolInfo{setting->second, *version, ToolOrigin::Settings}, {}};
        rejected.push_back({setting->second, ToolOrigin::Settings, version.error()});
        return {fail(std::move(version.error())), std::move(rejected)};
    }

    std::set<std::filesystem::path> tried;
    const auto firstUsable = [&](const std::vector<std::filesystem::path>& programs,
                                 ToolOrigin origin) -> std::optional<ToolInfo> {
        for (const std::filesystem::path& program : programs)
        {
            if (stop.stop_requested())
                return std::nullopt;
            // "python3" and "python" are often links to the same file.
            std::error_code error;
            const std::filesystem::path real = std::filesystem::weakly_canonical(program, error);
            if (!isProgram(program) || !tried.insert(error ? program : real).second)
                continue;
            Result<Version> version = probe(tool, program, m_options.environment, stop);
            if (version)
                return ToolInfo{program, *version, origin};
            rejected.push_back({program, origin, std::move(version.error())});
        }
        return std::nullopt;
    };

    if (m_options.bundledTools)
    {
        Environment bundled;
        bundled.set("PATH", pathToUtf8(*m_options.bundledTools));
        for (const std::string_view program : wanted.programs)
        {
            if (std::optional<ToolInfo> found = firstUsable(findPrograms(program, bundled), ToolOrigin::Bundled))
                return {std::move(*found), std::move(rejected)};
        }
    }
    for (const std::string_view program : wanted.programs)
    {
        if (std::optional<ToolInfo> found = firstUsable(findPrograms(program, m_options.environment), ToolOrigin::Path))
            return {std::move(*found), std::move(rejected)};
    }
    if (m_options.searchWellKnown)
    {
        if (std::optional<ToolInfo> found =
                firstUsable(detail::wellKnownPrograms(tool, m_options.environment), ToolOrigin::WellKnown))
            return {std::move(*found), std::move(rejected)};
    }

    // A wrong version says more than "not found", and a Store placeholder says nothing.
    const auto useful = std::ranges::find_if(
        rejected, [](const RejectedTool& r) { return r.reason.key != errors::kToolStorePlaceholder; });
    if (useful != rejected.end())
    {
        Error reason = useful->reason;
        return {fail(std::move(reason)), std::move(rejected)};
    }
    return {fail(errors::kToolNotFound, {}, {{"tool", name}}), std::move(rejected)};
}

} // namespace b2op::base
