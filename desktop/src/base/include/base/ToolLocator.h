#pragma once

#include "base/Environment.h"
#include "base/Result.h"
#include "base/Version.h"

#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <stop_token>
#include <string_view>
#include <vector>

namespace b2op::base
{

/// External programs the app uses but does not contain.
enum class Tool
{
    Python,
    Esptool,
    Ty,
};

std::span<const Tool> allTools();
/// Name in the settings file and for the user: "python3", "esptool", "ty".
std::string_view toolName(Tool tool);

enum class ToolOrigin
{
    Settings,  ///< path set by the user
    Bundled,   ///< inside our package
    Path,      ///< PATH
    WellKnown, ///< usual installation folder, Python launcher or registry
};

struct ToolInfo
{
    std::filesystem::path program;
    Version version;
    ToolOrigin origin = ToolOrigin::Path;
};

/// A program that was found but cannot be used.
struct RejectedTool
{
    std::filesystem::path program;
    ToolOrigin origin = ToolOrigin::Path;
    Error reason;
};

struct ToolLookup
{
    /// The program to use, or the reason why there is none.
    Result<ToolInfo> tool;
    /// Programs that were tried before, in search order.
    std::vector<RejectedTool> rejected;
};

/// Finds external programs: path from the settings, bundled copy, PATH, well-known folders.
/// The first usable one wins. A path from the settings is final: when it is unusable, the
/// user hears about it instead of getting another program silently.
class ToolLocator
{
  public:
    struct Options
    {
        std::map<Tool, std::filesystem::path> settings;
        /// Paths::tools
        std::optional<std::filesystem::path> bundledTools;
        Environment environment = Environment::forExternalPrograms();
        /// Off in tests, which must not find the computer's own programs.
        bool searchWellKnown = true;
    };

    explicit ToolLocator(Options options);

    /// Starts candidates to ask for their version, so not for the main thread.
    /// After a stop request it ends soon, with an error.
    ToolLookup locate(Tool tool, std::stop_token stop = {}) const;

  private:
    Options m_options;
};

} // namespace b2op::base
