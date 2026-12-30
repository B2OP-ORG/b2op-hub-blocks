#include "app/Application.h"

#include "app/CommandLine.h"
#include "app/Console.h"
#include "app/Doctor.h"
#include "base/BuildInfo.h"
#include "base/Log.h"
#include "device/DeviceManager.h"
#include "ui/MainWindow.h"

#include <fmt/format.h>

#include <utility>

namespace b2op::app
{

namespace
{

constexpr int kExitFailure = 1;
constexpr int kExitUsage = 2;

void startLog(const base::Paths& paths)
{
    base::log::Options options;
    options.file = paths.state / fmt::format("{}.log", base::kAppId);
    base::log::start(std::move(options));
    base::log::info("{} {}, {}, {}", base::kAppName, base::appVersion(), base::buildType(), base::buildPlatform());
}

} // namespace

Application::Application(base::Paths paths)
    : m_paths(std::move(paths)), m_mainQueue(std::make_unique<base::MainQueue>()),
      m_settings(m_paths.config / "settings.json")
{
}

base::Result<Application> Application::create()
{
    base::Result<base::Paths> paths = base::locatePaths();
    if (!paths)
        return base::fail(std::move(paths.error()));
    return Application(std::move(*paths));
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
        base::ToolLocator::Options tools;
        tools.settings = application->settings().settings().tools();
        tools.bundledTools = application->paths().tools;
        const std::unique_ptr<device::Bluetooth> bluetooth = device::systemBluetooth();
        const std::unique_ptr<device::SerialPorts> serial = device::systemSerialPorts();
        printOut(doctorReport(application->paths(), tools, bluetooth.get(), serial.get()));
        return 0;
    }

    startLog(application->paths());
    int exitCode = 0;
    {
        // Outlives the window, which shows it.
        device::DeviceManager devices({.queue = application->mainQueue(),
                                       .knownFile = application->paths().data / "devices.json",
                                       .serial = device::systemSerialPorts(),
                                       .bluetooth = device::systemBluetooth()});
        base::Result<std::unique_ptr<ui::MainWindow>> window =
            ui::MainWindow::create({.settings = application->settings(),
                                    .queue = application->mainQueue(),
                                    .paths = application->paths(),
                                    .devices = devices,
                                    .renderer = commandLine->renderer,
                                    .gallery = commandLine->gallery,
                                    .simulatedHubs = commandLine->simulatedHubs});
        if (window)
        {
            (*window)->run();
        }
        else
        {
            base::log::error("{}", window.error().detail);
            showFatalError(std::string(base::kAppName), window.error().detail);
            exitCode = kExitFailure;
        }
    }
    base::log::stop();
    return exitCode;
}

} // namespace b2op::app
