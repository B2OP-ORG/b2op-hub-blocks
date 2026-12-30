#include "app/CommandLine.h"

#include <fmt/format.h>

namespace b2op::app
{

std::expected<CommandLine, std::string> parseCommandLine(const std::vector<std::string>& arguments)
{
    CommandLine result;
    for (const std::string& argument : arguments)
    {
        constexpr std::string_view renderer = "--renderer=";
        if (argument.starts_with(renderer))
        {
            result.renderer = argument.substr(renderer.size());
            if (result.renderer != "auto" && result.renderer != "gpu" && result.renderer != "software")
                return std::unexpected("--renderer is auto, gpu or software");
            continue;
        }
        if (argument == "--widget-gallery")
        {
            result.gallery = true;
            continue;
        }
        if (argument == "--mock-hub")
        {
            result.simulatedHubs = true;
            continue;
        }
        CommandLine::Action action;
        if (argument == "--version")
            action = CommandLine::Action::Version;
        else if (argument == "--doctor")
            action = CommandLine::Action::Doctor;
        else if (argument == "--help" || argument == "-h")
            action = CommandLine::Action::Help;
        else
            return std::unexpected(fmt::format("Unknown argument: {}", argument));
        if (result.action != CommandLine::Action::Run && result.action != action)
            return std::unexpected("Only one option can be used at a time");
        result.action = action;
    }
    return result;
}

std::string_view usage()
{
    return "Usage: b2op-hub-editor [option]\n"
           "\n"
           "  --version                         print the version\n"
           "  --doctor                          print directories and external programs, for problem reports\n"
           "  --help                            print this text\n"
           "  --renderer=auto|gpu|software      draw with the graphics card or the processor\n"
           "  --widget-gallery                  show all widgets, for developers\n"
           "  --mock-hub                        offer simulated hubs in the list of devices\n";
}

} // namespace b2op::app
