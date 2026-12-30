#pragma once

#include <expected>
#include <string>
#include <string_view>
#include <vector>

namespace b2op::app
{

struct CommandLine
{
    enum class Action
    {
        Run,
        Version,
        Doctor,
        Help,
    };
    Action action = Action::Run;
    /// --renderer: "auto", "gpu" or "software"; empty for the one in the settings.
    std::string renderer;
    /// --widget-gallery
    bool gallery = false;
    /// --mock-hub
    bool simulatedHubs = false;
};

/// The error is a sentence for the terminal.
std::expected<CommandLine, std::string> parseCommandLine(const std::vector<std::string>& arguments);

/// Text for --help.
std::string_view usage();

} // namespace b2op::app
