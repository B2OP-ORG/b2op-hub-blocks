#pragma once

// A project, a simulated hub and live mode with a real Python, for the tests of live mode.

#include "live/LiveRuns.h"

#include "FakeLinks.h"
#include "TestSupport.h"
#include "base/Files.h"
#include "base/Process.h"
#include "device/DeviceManager.h"
#include "i18n/Translations.h"
#include "project/Folder.h"
#include "project/Workbench.h"
#include "run/Runner.h"

#include <doctest/doctest.h>

#include <map>
#include <mutex>
#include <thread>

namespace b2op::test::livetest
{

using namespace std::chrono_literals;
using device::DeviceManager;
using device::MockHub;
namespace fs = std::filesystem;
using base::Json;

inline std::optional<fs::path> python()
{
#ifdef _WIN32
    const char* names[] = {"python", "python3"};
#else
    const char* names[] = {"python3", "python"};
#endif
    for (const char* name : names)
        if (const auto found = base::findPrograms(name, base::Environment::current()); !found.empty())
            return found.front();
    return std::nullopt;
}

/// The app's remote controller as live mode sees it: controls with values, and what the
/// program did.
struct FakeRemote
{
    std::optional<Json> controls; // none: edit mode
    std::vector<Json> events;
    unsigned revision = 0;
    /// What the controller does with a program's event (it sets its controls).
    std::function<void(const Json& event)> onEvent;
};

struct Setup
{
    explicit Setup(std::string main, device::ProtocolVersion version = {1, 8, 0}, bool withPython = true,
                   std::map<std::string, std::string> more = {})
    {
        i18n::setTranslations(i18n::Translations::load(std::filesystem::path(B2OP_SOURCE_DIR) / "data" / "generated" / "i18n").value());
        pythonPath = withPython ? python() : std::nullopt;
        project::Project p = project::newProject("Live Test", project::FileMode::Python);
        p.files[0].content = std::move(main);
        p.files.push_back({"lib/helper.py", "def twice(x):\n    return 2 * x\n"});
        for (auto& [path, text] : more)
            p.files.push_back({path, std::move(text)});
        p.settings["liveMode"] = true;
        p.tidy();
        project::DiskState state;
        REQUIRE(project::writeProjectFolder(folder.path() / "live_test", p, state));
        std::optional<base::Result<std::shared_ptr<project::Workbench::Opening>>> read;
        bench.read(folder.path() / "live_test", [&](auto result) { read = std::move(result); });
        REQUIRE(until([&] { return read.has_value(); }));
        id = bench.adopt(*read->value(), false).id();

        MockHub::Options options;
        options.chipId = "0000000000AA";
        options.version = version;
        hub = std::make_shared<MockHub>(std::move(options));
        hub->evaluate = [this](const std::string& expression) -> std::string {
            {
                const std::lock_guard lock(logMutex);
                evaluated.push_back(expression);
            }
            if (evaluateHook)
                if (std::optional<std::string> v = evaluateHook(expression))
                    return *v;
            if (expression == "hub.battery.voltage()")
                return "7400";
            if (expression.starts_with("boom"))
                throw std::runtime_error("Traceback (most recent call last):\nNameError: name 'boom' isn't defined");
            return "None";
        };
        hub->execute = [this](const std::string& code) {
            const std::lock_guard lock(logMutex);
            executed.push_back(code);
            return std::string();
        };
        world->plug("/dev/ttyACM0", hub, "SAA");
        std::vector<DeviceManager::Found> found;
        REQUIRE(until([&] {
            found = manager->found();
            return !found.empty();
        }));
        std::optional<base::Result<std::string>> connected;
        manager->connect(found.front(), [&](base::Result<std::string> r) { connected = std::move(r); });
        REQUIRE(until([&] { return connected.has_value(); }));
        REQUIRE(*connected);
        key = **connected;
        runner.runLive = [this](const std::string& k, const run::RunTarget& t, std::function<void(bool)> done) {
            lives.start(k, t.project, t.entry, t.path, std::move(done));
        };
    }

    template <class Condition>
    bool until(Condition condition, std::chrono::milliseconds limit = 20s)
    {
        const auto end = std::chrono::steady_clock::now() + limit;
        while (!condition())
        {
            if (std::chrono::steady_clock::now() > end)
                return false;
            queue.run();
            runner.tick();
            lives.tick();
            std::this_thread::sleep_for(1ms);
        }
        return true;
    }
    void wait(std::chrono::milliseconds time)
    {
        until([] { return false; }, time);
    }
    std::string console() const
    {
        std::string out;
        for (const device::ConsoleLine& line : manager->console().lines())
            out += line.text + (line.text.ends_with('\n') ? "" : "\n");
        return out;
    }
    bool has(std::string_view text) const { return console().find(text) != std::string::npos; }
    /// What the program printed (stdout), or wrote to stderr.
    std::string printed(bool errors = false) const
    {
        std::string out;
        for (const device::ConsoleLine& line : manager->console().lines())
            if (line.kind == (errors ? device::ConsoleKind::Error : device::ConsoleKind::Output))
                out += line.text + "\n";
        return out;
    }
    /// Started, ran and the session was there.
    void start()
    {
        std::optional<bool> started;
        startedAt = hub->received().size();
        lives.start(key, id, "main.py", "/sd/live_test/main.py", [&](bool ok) { started = ok; });
        REQUIRE(until([&] { return started.has_value(); }));
        REQUIRE(*started);
        CHECK(hub->session() == std::optional<std::string>("/sd/live_test/main.py"));
    }
    /// Over: no Python, no session.
    bool over()
    {
        return until([&] {
            return !lives.isLive(key) && lives.processCount() == 0 && !hub->session() && (!manager->find(key) || !manager->find(key)->isRunning());
        });
    }

    test::TemporaryDirectory folder;
    base::MainQueue queue;
    std::shared_ptr<test::FakeWorld> world = std::make_shared<test::FakeWorld>();
    std::unique_ptr<DeviceManager> manager = std::make_unique<DeviceManager>(
        DeviceManager::Needs{.queue = queue, .serial = std::make_unique<test::FakeSerialPorts>(world), .portInterval = 10ms});
    project::Workbench bench{{.queue = queue,
                              .stateFile = folder.path() / "state.json",
                              .locks = folder.path() / "locks",
                              .defaultWorkspace = folder.path() / "B2OP"}};
    run::UploadRecords records{folder.path() / "uploads.json"};
    run::Runner runner{{*manager, bench, records, queue}};
    std::optional<fs::path> pythonPath;
    std::vector<std::pair<std::string, std::string>> messages;
    live::LiveRuns lives{{.devices = *manager,
                          .bench = bench,
                          .queue = queue,
                          .shims = fs::path(B2OP_SOURCE_DIR) / "data" / "generated" / "live",
                          .findPython =
                              [this] {
                                  return [path = pythonPath](std::stop_token) -> base::Result<fs::path> {
                                      if (!path)
                                          return base::fail("desktop.errors.toolNotFound", "python", {{"tool", "python3"}});
                                      return *path;
                                  };
                              },
                          .message = [this](const std::string& t, const std::string& b) { messages.emplace_back(t, b); },
                          .remote = {.controls = [this](const std::string&) { return remote.controls; },
                                     .revision = [this] { return remote.revision; },
                                     .apply =
                                         [this](const std::string&, const Json& event) {
                                             remote.events.push_back(event);
                                             if (remote.onEvent)
                                                 remote.onEvent(event);
                                         }}}};
    std::shared_ptr<MockHub> hub;
    std::mutex logMutex;
    std::vector<std::string> executed;
    std::vector<std::string> evaluated;
    std::function<std::optional<std::string>(const std::string& expression)> evaluateHook;
    FakeRemote remote;
    /// The binary commands the hub got since the program's start.
    std::vector<std::vector<int>> commands() const
    {
        std::vector<std::vector<int>> out;
        const std::vector<device::Frame> frames = hub->received();
        for (std::size_t i = startedAt; i < frames.size(); ++i)
            if (frames[i].kind == static_cast<std::uint8_t>(device::Kind::Cmd))
                out.emplace_back(frames[i].payload.begin(), frames[i].payload.end());
        return out;
    }
    std::size_t startedAt = 0;
    std::vector<std::string> execLog()
    {
        const std::lock_guard lock(logMutex);
        return executed;
    }
    std::vector<std::string> evalLog()
    {
        const std::lock_guard lock(logMutex);
        return evaluated;
    }
    /// The hub's state before the program starts (held by a watch of the test's own).
    void hubState(const device::LiveFrame& frame)
    {
        if (!watch)
            watch = manager->find(key)->watchLive();
        REQUIRE(until([&] { return hub->isWatched(); }));
        hub->emitLive(frame);
        REQUIRE(until([&] {
            const device::LiveFrame& live = manager->find(key)->live();
            return live.battery == frame.battery && std::ranges::all_of(frame.portTypes, [&](const auto& t) {
                       return live.portTypes.contains(t.first) && live.portTypes.at(t.first) == t.second;
                   });
        }));
    }
    std::shared_ptr<const void> watch;
    std::string key;
    int id = 0;
};

#define SKIP_WITHOUT_PYTHON(s)                                                                                         \
    if (!(s).pythonPath)                                                                                               \
    {                                                                                                                  \
        MESSAGE("no Python here: skipped");                                                                            \
        return;                                                                                                        \
    }


} // namespace b2op::test::livetest
