#include "app/Application.h"

#include "app/CommandLine.h"
#include "app/Console.h"
#include "app/Doctor.h"
#include "base/BuildInfo.h"
#include "base/Log.h"
#include "base/Strings.h"

#include <fmt/format.h>

#include <system_error>
#include <utility>

namespace b2op::app
{

namespace
{

constexpr int kExitFailure = 1;
constexpr int kExitUsage = 2;

base::Json readSettings(const std::filesystem::path& file)
{
    std::error_code error;
    if (!std::filesystem::exists(file, error))
        return base::Json::object();
    base::Result<base::Json> settings = base::readJsonFile(file);
    if (!settings)
    {
        base::log::warning("Settings ignored: {}", settings.error().detail);
        return base::Json::object();
    }
    return std::move(*settings);
}

void startLog(const base::Paths& paths)
{
    base::log::Options options;
    options.file = paths.state / fmt::format("{}.log", base::kAppId);
    base::log::start(std::move(options));
    base::log::info("{} {}, {}, {}", base::kAppName, base::appVersion(), base::buildType(), base::buildPlatform());
}

} // namespace

std::map<base::Tool, std::filesystem::path> toolSettings(const base::Json& settings)
{
    std::map<base::Tool, std::filesystem::path> result;
    if (!settings.is_object() || !settings.contains("tools") || !settings["tools"].is_object())
        return result;
    const base::Json& tools = settings["tools"];
    for (const base::Tool tool : base::allTools())
    {
        const auto entry = tools.find(base::toolName(tool));
        if (entry != tools.end() && entry->is_string() && !entry->get_ref<const std::string&>().empty())
            result.emplace(tool, base::pathFromUtf8(entry->get_ref<const std::string&>()));
    }
    return result;
}

Application::Application(base::Paths paths, base::ToolLocator tools)
    : m_paths(std::move(paths)), m_mainQueue(std::make_unique<base::MainQueue>()), m_tools(std::move(tools))
{
}

base::Result<Application> Application::create()
{
    base::Result<base::Paths> paths = base::locatePaths();
    if (!paths)
        return base::fail(std::move(paths.error()));
    base::ToolLocator::Options tools;
    tools.settings = toolSettings(readSettings(paths->config / "settings.json"));
    tools.bundledTools = paths->tools;
    return Application(std::move(*paths), base::ToolLocator(std::move(tools)));
}

int runApplication(const std::vector<std::string>& arguments)
{
    const std::expected<CommandLine, std::string> commandLine = parseCommandLine(arguments);
    if (!commandLine)
    {
        attachConsole();
        printError(fmt::format("{}\n\n{}", commandLine.error(), usage()));
        return kExitUsage;
    }
    if (commandLine->action != CommandLine::Action::Run)
        attachConsole();
    if (commandLine->action == CommandLine::Action::Version)
    {
        printOut(fmt::format("{} {}\n", base::kAppId, base::appVersion()));
        return 0;
    }
    if (commandLine->action == CommandLine::Action::Help)
    {
        printOut(usage());
        return 0;
    }

    base::Result<Application> application = Application::create();
    if (!application)
    {
        attachConsole();
        printError(application.error().detail + "\n");
        return kExitFailure;
    }
    if (commandLine->action == CommandLine::Action::Doctor)
    {
        // Writes nothing to the disk, not even a log.
        printOut(doctorReport(application->paths(), application->tools()));
        return 0;
    }

    startLog(application->paths());
    // The window belongs here. Until there is one, say what the program can do.
    attachConsole();
    printOut(fmt::format("{} {} has no window yet.\n\n{}", base::kAppName, base::appVersion(), usage()));
    base::log::stop();
    return 0;
}

} // namespace b2op::app
