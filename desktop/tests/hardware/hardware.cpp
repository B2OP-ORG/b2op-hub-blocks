// Tries everything with a real hub and prints how long it took:
//
//   b2op_hardware_check                list serial ports, look for hubs over Bluetooth
//   b2op_hardware_check <address>      "/dev/ttyACM0", "COM3" or "AA:BB:CC:DD:EE:FF"
//       --interactive                  also tests that need somebody at the hub
//       --restart                      also tests that break the connection and restart the hub
//       --only=<group>,<group>.<test>  e.g. --only=files,screen.video
//       --language=<code>
//   b2op_hardware_check <address> live <seconds>
//   b2op_hardware_check <address> again <times>      connect and disconnect
//   b2op_hardware_check <address> return <seconds>   switch the hub off and on meanwhile; with
//                                                    0 seconds it restarts by itself
//   b2op_hardware_check <address> exec <file.py>     runs Python as in an interactive session and
//                                                    prints what it prints
//   b2op_hardware_check <address> scenes [<folder>]  pictures of scenes as the hub shows them, for
//                                                    the preview's test (tests/preview): every
//                                                    scene of tests/data/golden/scenes.json that
//                                                    the preview has pictures of, as PNG files in
//                                                    <folder> (tests/data/pictures/scenes). In a
//                                                    folder of its own on the hub, which must not
//                                                    be there yet; checks that nothing else on the
//                                                    hub has changed.
//   b2op_hardware_check <address> project [<address>…]   what the app does with a project:
//                                                    upload, run, reload, open from hub, on one or
//                                                    several hubs at once. In a folder of its own,
//                                                    which must not be there yet; checks that
//                                                    nothing else on the hubs has changed.
//
// The tests are those of the app ("Run hardware tests" in the menu of a device), in src/hwtest/.
// They write to the folder "b2op-test" on the hub and delete it at the end.

#include "base/Files.h"
#include "base/JsValue.h"
#include "base/Log.h"
#include "base/Paths.h"
#include "base/Strings.h"
#include "device/DeviceManager.h"
#include "device/HubClient.h"
#include "device/Links.h"
#include "hwtest/HardwareTests.h"
#include "i18n/Translations.h"
#include "live/LiveRuns.h"
#include "firmware/Esptool.h"
#include "firmware/Updater.h"
#include "base/ToolLocator.h"
#include "project/Folder.h"
#include "project/Paths.h"
#include "project/Workbench.h"
#include "run/FirmwareFiles.h"
#include "run/Runner.h"
#include "scene/Codegen.h"
#include "scene/Model.h"

#include <stb_image_write.h>

#include <fmt/format.h>

#include <filesystem>
#include <set>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

using namespace b2op;
using namespace b2op::device;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace
{

int failures = 0;

/// Colours only where somebody sees them: not in a file, and not if NO_COLOR is set.
bool wantsColours()
{
    if (const char* no = std::getenv("NO_COLOR"); no && *no)
        return false;
#ifdef _WIN32
    const HANDLE output = ::GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    return ::GetConsoleMode(output, &mode) && ::SetConsoleMode(output, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
#else
    const char* const terminal = std::getenv("TERM");
    return ::isatty(STDOUT_FILENO) && terminal && std::string_view(terminal) != "dumb";
#endif
}

/// Good things green, bad ones red, warnings yellow, and details (indented) grey.
std::string coloured(const std::string& line)
{
    static const bool colours = wantsColours();
    if (!colours)
        return line;
    const auto paint = [](std::string_view text, const char* code) {
        return fmt::format("\x1B[{}m{}\x1B[0m", code, text);
    };
    if (line.starts_with("ok "))
        return paint("ok", "32") + line.substr(2);
    if (line.starts_with("FAILED"))
        return paint("FAILED", "1;31") + line.substr(6);
    if (line == "Everything works.")
        return paint(line, "1;32");
    if (line.ends_with(" FAILED"))
        return paint(line, "1;31");
    if (line.starts_with(">>"))
        return paint(line, "1;36");
    if (line.starts_with("- "))
        return paint(line, "90");
    if (line.contains("link lost") || line.contains("THE HUB HAS RESTARTED"))
        return paint(line, "33");
    return line.starts_with("        ") ? paint(line, "90") : line;
}

template <class... Args>
void say(fmt::format_string<Args...> format, Args&&... args)
{
    std::fputs((coloured(fmt::format(format, std::forward<Args>(args)...)) + "\n").c_str(), stdout);
    std::fflush(stdout);
}

double secondsSince(Clock::time_point start)
{
    return std::chrono::duration<double>(Clock::now() - start).count();
}

template <class T>
bool check(const char* what, const base::Result<T>& result, Clock::time_point start)
{
    if (result)
    {
        say("ok      {:<28} {:8.3f} s", what, secondsSince(start));
        return true;
    }
    ++failures;
    say("FAILED  {:<28} {:8.3f} s  {} ({})", what, secondsSince(start), i18n::tr(result.error()),
        result.error().detail);
    return false;
}

bool expect(const char* what, bool good)
{
    say("{}  {}", good ? "ok    " : "FAILED", what);
    failures += !good;
    return good;
}

class Listener final : public HubListener
{
  public:
    void onLive(const LiveFrame&) override { ++live; }
    void onRestart() override { say("        THE HUB HAS RESTARTED"); }
    void onLost() override
    {
        say("        link lost");
        lost = true;
    }
    std::atomic<int> live = 0;
    std::atomic<bool> lost = false;
};

/// "<b>Press</b>" without the tags, which are for the app.
std::string plain(const std::string& text)
{
    std::string result;
    bool inside = false;
    for (const char c : text)
    {
        inside = inside || c == '<';
        if (!inside)
            result += c;
        inside = inside && c != '>';
    }
    return result;
}

/// Prints the results as they come, and asks the questions of the tests.
class Screen
{
  public:
    explicit Screen(hwtest::HardwareTests& tests) : m_tests(tests)
    {
        tests.changed = [this] { update(); };
        // Never joined: nobody can interrupt the reading. main() leaves without it.
        std::thread([&tests] {
            for (int c = 0; (c = std::getchar()) != EOF;)
            {
                const std::optional<hwtest::Question> question = tests.question();
                const bool waits = question && question->kind == hwtest::Question::Kind::Wait;
                if (!question || (c == '\n' && question->kind != hwtest::Question::Kind::Continue))
                    continue;
                if (c == 's')
                    tests.answer(question->number, hwtest::Answer::Skip);
                else if (!waits && (c == 'y' || c == '\n'))
                    tests.answer(question->number, hwtest::Answer::Yes);
                else if (!waits && c == 'n')
                    tests.answer(question->number, hwtest::Answer::No);
            }
        }).detach();
    }

  private:
    void update()
    {
        const std::vector<hwtest::Entry> entries = m_tests.entries();
        for (; m_printed < entries.size(); ++m_printed)
        {
            const hwtest::Entry& entry = entries[m_printed];
            if (entry.state == hwtest::State::Waiting || entry.state == hwtest::State::Running)
                break;
            const std::string name = entry.group + "." + entry.name;
            const std::string text = entry.problem ? plain(hwtest::describe(*entry.problem)) : entry.note;
            const char* const state = entry.state == hwtest::State::Passed   ? "ok"
                                      : entry.state == hwtest::State::Failed ? "FAILED"
                                                                             : "-";
            say("{:<7} {:<24} {:8.3f} s  {}", state, name, entry.seconds, text);
        }
        const std::optional<hwtest::Question> question = m_tests.question();
        if (!question || question->number == m_asked)
            return;
        m_asked = question->number;
        constexpr const char* keys[] = {"y/n/s(kip)", "Enter/s(kip)", "s(kip)"};
        say(">>      {}  [{}]", plain(i18n::tr(question->text)), keys[static_cast<int>(question->kind)]);
    }

    hwtest::HardwareTests& m_tests;
    std::size_t m_printed = 0;
    int m_asked = 0;
};

/// All tests of the app. `connect` makes a new link.
int runTests(const hwtest::Options& options, const std::function<std::unique_ptr<Transport>()>& link, bool ble)
{
    hwtest::HardwareTests tests(options);
    Screen screen(tests);
    Listener listener;
    auto next = hwtest::HardwareTests::Next::Reconnect;
    bool first = true;
    while (next != hwtest::HardwareTests::Next::Finished)
    {
        const auto start = Clock::now();
        std::unique_ptr<HubClient> client;
        base::Result<> connected;
        do
        {
            // The hub needs a moment to start, and BlueZ ends a connection two seconds later. A
            // new one would still find it and then lose it.
            if (!first)
                std::this_thread::sleep_for(ble ? 3s : 1s);
            client = std::make_unique<HubClient>(link(), listener);
            connected = client->connect();
        } while (!connected && !first && secondsSince(start) < 60);
        if (!check("connect", connected, start))
        {
            tests.giveUp(connected.error());
            break;
        }
        first = false;
        next = tests.run(*client, {});
        client->close();
    }
    if (const std::optional<base::Error> ending = tests.ending())
    {
        ++failures;
        say("FAILED  ended early: {}", hwtest::describe(*ending));
    }
    const int failed = tests.count(hwtest::State::Failed) + failures;
    say("{} passed, {} failed, {} skipped", tests.count(hwtest::State::Passed), tests.count(hwtest::State::Failed),
        tests.count(hwtest::State::Skipped));
    say("{}", failed ? fmt::format("{} FAILED", failed) : "Everything works.");
    // The next run would still find the old connection.
    if (ble)
        std::this_thread::sleep_for(3s);
    return failed != 0;
}

/// The whole device manager at work: the hub may come and go.
int waitForReturn(const std::string& address, int seconds)
{
    base::MainQueue queue;
    DeviceManager manager({.queue = queue, .serial = systemSerialPorts(), .bluetooth = systemBluetooth()});
    const auto start = Clock::now();
    std::size_t lines = 0;
    const auto run = [&] {
        queue.run();
        const auto& log = manager.console().lines();
        for (; lines < log.size(); ++lines)
            say("{:6.1f} s  {}", secondsSince(start), log[lines].text);
        std::this_thread::sleep_for(5ms);
    };
    manager.startScan();
    bool connecting = false;
    bool restarted = seconds > 0;
    while (secondsSince(start) < (seconds > 0 ? seconds : 25))
    {
        run();
        if (Session* session = manager.active(); session && !restarted && secondsSince(start) > 5)
        {
            restarted = true;
            say("{:6.1f} s  restarting the hub", secondsSince(start));
            session->run<void>([](HubClient& client, const std::stop_token&) {
                (void)client.stopProgram();
                std::this_thread::sleep_for(300ms);
                return client.execute("import machine; machine.reset()");
            });
        }
        for (const DeviceManager::Found& device : manager.found())
        {
            if (device.address != address || connecting)
                continue;
            connecting = true;
            manager.stopScan();
            manager.connect(device);
            break;
        }
    }
    const bool connected = manager.active() != nullptr;
    expect("connected at the end", connected);
    return !connected;
}

/// Every name on the hub except below `skip`, from the session's thread.
base::Result<std::set<std::string>> hubTree(HubClient& client, const std::set<std::string>& skip)
{
    std::set<std::string> names;
    std::function<base::Result<>(const std::string&)> walk = [&](const std::string& folder) -> base::Result<> {
        base::Result<std::vector<DirEntry>> entries = client.listFolder(folder);
        if (!entries)
            return base::fail(entries.error());
        for (const DirEntry& entry : *entries)
        {
            const std::string path = project::devJoin(folder, entry.name);
            if (skip.contains(path))
                continue;
            names.insert(path + (entry.isFolder ? "/" : ""));
            if (entry.isFolder)
                if (auto inner = walk(path); !inner)
                    return inner;
        }
        return {};
    };
    if (auto walked = walk("/"); !walked)
        return base::fail(walked.error());
    return names;
}

void removeTree(HubClient& client, const std::string& path)
{
    if (base::Result<std::vector<DirEntry>> entries = client.listFolder(path))
    {
        for (const DirEntry& entry : *entries)
        {
            const std::string child = project::devJoin(path, entry.name);
            if (entry.isFolder)
                removeTree(client, child);
            else
                (void)client.remove(child);
        }
    }
    (void)client.remove(path);
}

/// The app's own classes at work with a project: DeviceManager, Workbench, Runner. With several
/// hubs, each runs a file of its own, all at the same time.
int checkProject(const std::vector<std::string>& addresses)
{
    namespace fs = std::filesystem;
    const fs::path folder =
        fs::temp_directory_path() / fmt::format("b2op-project-check-{}", Clock::now().time_since_epoch().count());
    base::MainQueue queue;
    DeviceManager manager({.queue = queue, .serial = systemSerialPorts(), .bluetooth = systemBluetooth()});
    std::optional<project::Workbench> bench(project::Workbench::Needs{.queue = queue,
                                                                      .stateFile = folder / "state.json",
                                                                      .locks = folder / "locks",
                                                                      .defaultWorkspace = folder / "B2OP",
                                                                      .saveDelay = 100ms});
    run::UploadRecords records(folder / "uploads.json");
    run::Runner runner({manager, *bench, records, queue});
    std::vector<std::string> messages;
    runner.ask.message = [&](const std::string& title, const std::string& body) {
        messages.push_back(title + ": " + body);
        say("        message: {}: {}", title, body);
    };
    // Never replace what the user has.
    runner.ask.replaceRoot = [&](const std::string&, const std::string&, const run::RootClaim&,
                                 std::function<void(bool)> answer) {
        messages.push_back("asked to replace");
        answer(false);
    };
    const auto until = [&](const std::function<bool()>& condition, std::chrono::seconds limit) {
        const auto end = Clock::now() + limit;
        while (!condition() && Clock::now() < end)
        {
            queue.run();
            runner.tick();
            bench->tick();
            std::this_thread::sleep_for(5ms);
        }
        return condition();
    };
    const auto onHub = [&]<class T>(const std::string& key, std::function<base::Result<T>(HubClient&)> work) {
        std::optional<base::Result<T>> result;
        if (Session* session = manager.find(key))
        {
            session->run<T>([&](HubClient& client, const std::stop_token&) { return work(client); },
                            [&](base::Result<T> done) { result = std::move(done); });
            until([&] { return result.has_value(); }, 120s);
        }
        return result ? std::move(*result) : base::Result<T>(base::fail("desktop.deviceErrors.noAnswer", "no answer"));
    };
    const auto printed = [&](const std::string& key, std::string_view text) {
        return std::ranges::any_of(manager.console().lines(), [&](const ConsoleLine& line) {
            return line.device == key && line.text.contains(text);
        });
    };

    // Connect them all.
    auto start = Clock::now();
    if (std::ranges::any_of(addresses, [](const std::string& a) { return a.size() == 17 && a[2] == ':'; }))
        manager.startScan();
    std::set<std::string> asked;
    until([&] {
        for (const DeviceManager::Found& device : manager.found())
        {
            if (std::ranges::find(addresses, device.address) != addresses.end() && !asked.contains(device.address) &&
                manager.connecting() == 0)
            {
                asked.insert(device.address);
                manager.connect(device);
            }
        }
        return manager.sessions().size() == addresses.size();
    }, 60s);
    manager.stopScan();
    if (manager.sessions().size() != addresses.size())
    {
        expect("connected", false);
        return 1;
    }
    struct Hub
    {
        std::string key;
        std::string chipId;
        bool single = false;
        std::string root;
        std::string entry;
        std::string marker;
        std::set<std::string> before;
        std::string running;
    };
    const std::string title = "B2OP test project";
    std::vector<Hub> hubs;
    for (const std::unique_ptr<Session>& session : manager.sessions())
    {
        Hub hub;
        hub.key = session->key();
        hub.chipId = session->hello().chipId;
        hub.single = run::Runner::isSingleProject(*session);
        hub.root = run::projectRootOn(hub.single, title);
        hub.entry = hubs.empty() ? "main.py" : fmt::format("hub{}.py", hubs.size() + 1);
        hub.marker = fmt::format("hub {} of {}", hubs.size() + 1, addresses.size());
        say("ok      {:<28} {:8.3f} s  {} ({}), {}", "connect", secondsSince(start), session->hello().boardName,
            session->linkName(), hub.single ? "one project in /" : "projects on the SD card");
        hubs.push_back(std::move(hub));
    }

    for (Hub& hub : hubs)
    {
        // The user's program is stopped meanwhile and started again at the end.
        if (manager.find(hub.key)->isRunning())
        {
            hub.running = onHub.operator()<std::string>(hub.key, [&](HubClient& client) -> base::Result<std::string> {
                              const std::string program = client.program();
                              if (auto stopped = client.stopProgram(); !stopped)
                                  return base::fail(stopped.error());
                              return program;
                          }).value_or("");
            until([&] { return !manager.find(hub.key)->isRunning(); }, 10s);
            say("        stopped {}", hub.running);
        }
        // Free, or nothing of the user's would be touched.
        const std::string top = hub.single ? "/" : "/sd";
        base::Result<std::vector<DirEntry>> list = onHub.operator()<std::vector<DirEntry>>(
            hub.key, [&](HubClient& client) { return client.listFolder(top); });
        if (!check("look at the hub", list, start))
            return 1;
        for (const DirEntry& entry : *list)
        {
            const std::string path = project::devJoin(top, entry.name);
            const bool ours = !hub.single && entry.name == project::devBaseName(hub.root);
            const bool theirs =
                hub.single && !(entry.isFolder ? run::holdsFirmwareFiles(path) : run::isFirmwareFile(path));
            if (ours || theirs)
            {
                say("FAILED  {} is there already: the check leaves the hub alone", path);
                return 1;
            }
        }
        base::Result<std::set<std::string>> tree = onHub.operator()<std::set<std::string>>(
            hub.key, [&](HubClient& client) { return hubTree(client, {hub.root}); });
        if (!check("every name on the hub", tree, start))
            return 1;
        hub.before = std::move(*tree);
        say("        {} names", hub.before.size());
    }

    // A project of the workbench, as the app makes it; every hub bound to a file of its own.
    const fs::path projectFolder =
        bench->createProject(bench->defaultWorkspace(), title, project::FileMode::Python).value();
    const auto program = [](const std::string& marker, int value) {
        return fmt::format("import time\nprint('{}:', {})\nwhile True:\n    time.sleep(0.1)\n", marker, value);
    };
    for (const Hub& hub : hubs)
        (void)base::writeFile(projectFolder / hub.entry, program(hub.marker, 42));
    (void)base::writeFile(projectFolder / "lib/helper.py", "VALUE = 1\n");
    std::optional<base::Result<std::shared_ptr<project::Workbench::Opening>>> opening;
    bench->read(projectFolder, [&](auto read) { opening = std::move(read); });
    until([&] { return opening.has_value(); }, 10s);
    const int id = bench->adopt(*opening->value(), false).id();
    bench->change(id, [&](project::Project& p) {
        for (const Hub& hub : hubs)
            p.bind(hub.chipId, hub.entry, manager.find(hub.key)->name());
        return project::Outcome{};
    });

    bool good = true;
    const auto all = [&](const std::function<bool(const Hub&)>& condition) { return std::ranges::all_of(hubs, condition); };
    // Run: every hub gets everything and starts its file, at the same time.
    start = Clock::now();
    runner.run(id);
    good = expect("run: every hub runs its file",
                  until([&] { return all([&](const Hub& h) { return printed(h.key, h.marker + ": 42"); }); }, 180s)) &&
           good;
    say("        {:.1f} s", secondsSince(start));
    good = expect("run: what the hubs run", all([&](const Hub& h) {
                      return runner.lastRun(h.key) &&
                             runner.lastRun(h.key)->path == run::devicePathOn(h.single, title, h.entry);
                  })) &&
           good;
    std::vector<std::string> keys;
    for (const Hub& hub : hubs)
        keys.push_back(hub.key);
    good = expect("run: nothing left to upload", !runner.isFileUnsynced(id, "lib/helper.py", keys)) && good;

    // Reload after an edit: stop, upload the one changed file, start again.
    const Hub& first = hubs.front();
    bench->setContent(id, first.entry, program(first.marker, 48));
    start = Clock::now();
    runner.reload(id);
    good = expect("reload: runs the new code", until([&] { return printed(first.key, first.marker + ": 48"); }, 60s)) &&
           good;
    say("        {:.1f} s", secondsSince(start));
    // The others take their time too.
    until([&] {
        return !runner.isBusy() && all([&](const Hub& h) { return manager.find(h.key)->isRunning(); });
    }, 60s);
    good = expect("reload: only one file was uploaded", all([&](const Hub& h) { return printed(h.key, "upload OK: 1 file"); })) &&
           good;

    runner.stop(id);
    good = expect("stop", until([&] { return all([&](const Hub& h) { return !manager.find(h.key)->isRunning(); }); }, 20s)) &&
           good;
    runner.upload(id, false);
    good = expect("upload: up to date",
                  until([&] { return all([&](const Hub& h) { return printed(h.key, "everything already up to date"); }); },
                        30s)) &&
           good;

    // Open from hub, from each of them.
    for (const Hub& hub : hubs)
    {
        std::optional<base::Result<std::vector<run::HubProject>>> listed;
        runner.listHubProjects(hub.key, [&](auto result) { listed = std::move(result); });
        until([&] { return listed.has_value(); }, 60s);
        good = expect("open from hub: listed", listed && *listed && std::ranges::any_of(**listed, [&](const run::HubProject& p) {
                                                   return p.folder == hub.root && p.title == title;
                                               })) &&
               good;
        std::optional<base::Result<project::Entries>> entries;
        runner.downloadProject(hub.key, hub.root, [&](auto result) { entries = std::move(result); });
        until([&] { return entries.has_value(); }, 120s);
        bool same = entries && *entries;
        if (same)
        {
            const project::Imported back = project::projectFromEntries(**entries, "x");
            const project::Project& mine = bench->find(id)->project();
            same = back.project.id == mine.id && back.project.files.size() == mine.files.size() &&
                   back.project.hubs == mine.hubs;
            for (const project::ProjectFile& file : mine.files)
            {
                const project::ProjectFile* there = back.project.file(file.path);
                same = same && there && there->content == file.content;
            }
        }
        good = expect("open from hub: the same project", same) && good;
    }

    bench->saveAllNow();
    good = expect("saved in its folder", base::readFile(projectFolder / first.entry).value_or("").contains("48")) && good;
    good = expect("no messages", messages.empty()) && good;

    // Away again, and everything else as it was.
    for (const Hub& hub : hubs)
    {
        (void)onHub.operator()<bool>(hub.key, [&](HubClient& client) -> base::Result<bool> {
            (void)client.stopProgram();
            if (!hub.single)
            {
                removeTree(client, hub.root);
                return true;
            }
            for (const Hub& other : hubs)
                (void)client.remove("/" + other.entry);
            (void)client.remove("/lib/helper.py");
            (void)client.remove("/" + std::string(project::kManifestName));
            if (!hub.before.contains("/lib/"))
                (void)client.remove("/lib");
            return true;
        });
        base::Result<std::set<std::string>> after = onHub.operator()<std::set<std::string>>(
            hub.key, [&](HubClient& client) { return hubTree(client, {hub.root}); });
        if (check("every name on the hub again", after, start))
        {
            for (const std::string& name : hub.before)
                if (!after->contains(name))
                    good = expect(fmt::format("still there: {}", name).c_str(), false) && good;
            for (const std::string& name : *after)
                if (!hub.before.contains(name))
                    good = expect(fmt::format("not there before: {}", name).c_str(), false) && good;
            good = expect("nothing else on the hub has changed", hub.before == *after) && good;
        }
        if (!hub.running.empty())
        {
            (void)onHub.operator()<bool>(hub.key, [&](HubClient& client) -> base::Result<bool> {
                if (auto started = client.run(hub.running); !started)
                    return base::fail(started.error());
                return true;
            });
            say("        started {} again", hub.running);
        }
    }
    bench.reset();
    std::error_code ignored;
    fs::remove_all(folder, ignored);
    if (good && failures == 0)
        say("Everything works.");
    else
        say("{} FAILED", failures);
    return failures != 0;
}

/// Whether a connection lasts.
int watchLive(std::unique_ptr<Transport> link, int seconds)
{
    Listener listener;
    HubClient client(std::move(link), listener);
    if (!check("connect", client.connect(), Clock::now()))
        return 1;
    check("watch", client.watchLive(true), Clock::now());
    for (int i = 1; i <= seconds && !listener.lost; ++i)
    {
        std::this_thread::sleep_for(1s);
        if (i % 60 == 0 || i == seconds)
            say("        {} s: {} messages, ping {}", i, listener.live.load(), client.ping().has_value());
    }
    expect("the link is still there", !listener.lost);
    client.close();
    return failures != 0;
}

/// Output and the end of programs, for the scene pictures.
class ProgramListener final : public HubListener
{
  public:
    void onOutput(OutputStream, std::string_view text) override
    {
        const std::lock_guard lock(mutex);
        output += text;
    }
    void onProgramEnd(bool ok, const std::string& message) override
    {
        const std::lock_guard lock(mutex);
        ended = ok;
        traceback = message;
    }
    void onLost() override
    {
        say("        link lost");
        lost = true;
    }
    void reset()
    {
        const std::lock_guard lock(mutex);
        output.clear();
        ended.reset();
        traceback.clear();
    }

    std::mutex mutex;
    std::string output;
    std::optional<bool> ended;
    std::string traceback;
    std::atomic<bool> lost = false;
};

/// "containers tabview" → "containers-tabview", as tests/preview names the pictures.
std::string pictureName(const std::string& caseName)
{
    std::string out;
    for (const char c : caseName)
        out += std::isalnum(static_cast<unsigned char>(c)) ? static_cast<char>(std::tolower(static_cast<unsigned char>(c))) : '-';
    return out;
}

/// The program that shows scene module `module` as a program would, lets a second pass and
/// writes LVGL's snapshot of it (RGB565) to `<folder>/snap.bin`.
std::string snapshotProgram(const std::string& folder, const std::string& module)
{
    return fmt::format("import time, lvgl as lv\n"
                       "import {0} as m\n"
                       "m.show()\n"
                       "t = time.ticks_ms()\n"
                       "while time.ticks_diff(time.ticks_ms(), t) < 1000:\n"
                       "    lv.timer_handler()\n"
                       "    time.sleep_ms(5)\n"
                       "b = lv.snapshot_take(m.root, lv.COLOR_FORMAT.RGB565)\n"
                       "h = b.header\n"
                       "with open('{1}/snap.bin', 'wb') as f:\n"
                       "    f.write(b.data.__dereference__(h.stride * h.h))\n"
                       "print('snapshot', h.w, h.h, h.stride)\n"
                       "b.destroy()\n",
                       module, folder);
}

/// RGB565 (little-endian, rows `stride` bytes apart) as an RGB PNG, the way the LCD shows it.
std::string pngOf(const Bytes& snapshot, int width, int height, int stride)
{
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(width) * height * 3);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
        {
            const std::size_t at = static_cast<std::size_t>(y) * stride + static_cast<std::size_t>(x) * 2;
            const std::uint16_t p = static_cast<std::uint16_t>(snapshot[at] | (snapshot[at + 1] << 8));
            const int r = (p >> 11) & 0x1F, g = (p >> 5) & 0x3F, b = p & 0x1F;
            std::uint8_t* out = &rgb[(static_cast<std::size_t>(y) * width + x) * 3];
            out[0] = static_cast<std::uint8_t>((r << 3) | (r >> 2));
            out[1] = static_cast<std::uint8_t>((g << 2) | (g >> 4));
            out[2] = static_cast<std::uint8_t>((b << 3) | (b >> 2));
        }
    std::string png;
    stbi_write_png_to_func([](void* context, void* data, int size) { static_cast<std::string*>(context)->append(static_cast<const char*>(data), static_cast<std::size_t>(size)); },
                           &png, width, height, 3, rgb.data(), width * 3);
    return png;
}

/// Runs a file of Python on the hub, as typed into its REPL.
int executeFile(std::unique_ptr<Transport> link, const std::filesystem::path& file)
{
    const base::Result<std::string> code = base::readFile(file);
    if (!check("read the file", code, Clock::now()))
        return 1;
    ProgramListener listener;
    HubClient client(std::move(link), listener);
    const auto start = Clock::now();
    if (!check("connect", client.connect(), start))
        return 1;
    client.setTimeout(10s);
    // One statement, as at the prompt: the whole file goes through exec().
    const base::Result<> done = client.execute("exec(" + base::jsonQuote(*code) + ")");
    std::this_thread::sleep_for(200ms); // the last output
    {
        const std::lock_guard lock(listener.mutex);
        std::fputs(listener.output.c_str(), stdout);
    }
    check("exec", done, start);
    client.close();
    return failures != 0;
}

/// Pictures of scenes, taken by the hub's LVGL.
int captureScenes(std::unique_ptr<Transport> link, const std::filesystem::path& out)
{
    namespace fs = std::filesystem;
    const base::Result<base::Json> golden = base::readJsonFile(fs::path(B2OP_TEST_DATA) / "golden" / "scenes.json");
    if (!check("read the scenes", golden, Clock::now()))
        return 1;
    ProgramListener listener;
    HubClient client(std::move(link), listener);
    auto start = Clock::now();
    if (!check("connect", client.connect(), start))
        return 1;
    // Folders on an SD card take their time.
    client.setTimeout(10s);
    std::string running;
    if (client.isProgramRunning())
    {
        running = client.program();
        (void)client.stopProgram();
        say("        stopped {}", running);
    }
    const base::Result<std::vector<DirEntry>> top = client.listFolder("/");
    if (!check("look at the hub", top, start))
        return 1;
    const bool sd = std::ranges::any_of(*top, [](const DirEntry& e) { return e.isFolder && e.name == "sd"; });
    const std::string folder = sd ? "/sd/b2op-scenes" : "/b2op-scenes";
    const base::Result<std::set<std::string>> before = hubTree(client, {});
    if (!check("every name on the hub", before, start))
        return 1;
    if (before->contains(folder + "/"))
    {
        say("FAILED  {} is there already: the check leaves the hub alone", folder);
        return 1;
    }
    say("        {} names", before->size());
    if (!check("make the folder", client.makeFolder(folder), start))
        return 1;

    std::error_code made;
    fs::create_directories(out, made);
    int count = 0;
    for (const base::Json& c : (*golden)["cases"])
    {
        const std::string name = c["name"].get<std::string>();
        if (!(name.starts_with("kind ") || name == "every kind" || name.starts_with("containers ")))
            continue;
        const base::Result<scene::SceneDoc> doc = scene::parseScene(c["header"].get<std::string>());
        if (!doc)
            continue;
        start = Clock::now();
        const std::string module = fmt::format("scene{}", count++);
        const std::string python = scene::sceneToPython(*doc, module);
        const std::string program = snapshotProgram(folder, module);
        const auto bytes = [](std::string_view text) { return ByteView(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()); };
        if (!check(("upload " + name).c_str(), client.writeFile(folder + "/" + module + ".py", bytes(python)), start) ||
            !check("upload the program", client.writeFile(folder + "/snap.py", bytes(program)), start))
            break;
        listener.reset();
        if (!check("run", client.run(folder + "/snap.py"), start))
            break;
        const auto end = Clock::now() + 60s;
        while (Clock::now() < end && !listener.lost)
        {
            {
                const std::lock_guard lock(listener.mutex);
                if (listener.ended)
                    break;
            }
            std::this_thread::sleep_for(20ms);
        }
        std::string output, traceback;
        bool ok = false;
        {
            const std::lock_guard lock(listener.mutex);
            output = listener.output;
            traceback = listener.traceback;
            ok = listener.ended.value_or(false);
        }
        int width = 0, height = 0, stride = 0;
        const std::size_t at = output.find("snapshot ");
        if (!ok || at == std::string::npos || std::sscanf(output.c_str() + at, "snapshot %d %d %d", &width, &height, &stride) != 3)
        {
            expect(("snapshot of " + name).c_str(), false);
            say("        {}{}", output, traceback);
            continue;
        }
        const base::Result<Bytes> snapshot = client.readFile(folder + "/snap.bin");
        if (!check(("snapshot of " + name).c_str(), snapshot, start))
            continue;
        if (snapshot->size() < static_cast<std::size_t>(stride) * height || width * 2 > stride)
        {
            expect("snapshot size", false);
            continue;
        }
        (void)base::writeFile(out / (pictureName(name) + ".png"), pngOf(*snapshot, width, height, stride));
        (void)client.remove(folder + "/" + module + ".py");
    }

    removeTree(client, folder);
    const base::Result<std::set<std::string>> after = hubTree(client, {});
    if (check("every name on the hub again", after, start))
    {
        for (const std::string& name : *before)
            if (!after->contains(name))
                expect(fmt::format("still there: {}", name).c_str(), false);
        for (const std::string& name : *after)
            if (!before->contains(name))
                expect(fmt::format("not there before: {}", name).c_str(), false);
        expect("nothing else on the hub has changed", *before == *after);
    }
    if (!running.empty())
    {
        check("start the program again", client.run(running), Clock::now());
        say("        started {} again", running);
    }
    client.close();
    say("{} pictures in {}", count, out.string());
    if (failures == 0)
        say("Everything works.");
    else
        say("{} FAILED", failures);
    return failures != 0;
}

/// Runs a file live (on this computer, the hub runs a live session) on one or more hubs, as the
/// app does; `stopAfter` seconds > 0: then the hub is told to stop, as with the Stop button.
int liveRun(const std::vector<std::string>& addresses, const std::filesystem::path& file, int stopAfter, bool stopFirst)
{
    namespace fs = std::filesystem;
    const base::Result<std::string> code = base::readFile(file);
    if (!check("read the file", code, Clock::now()))
        return 1;
    const fs::path folder = fs::temp_directory_path() / fmt::format("b2op-live-check-{}", Clock::now().time_since_epoch().count());
    base::MainQueue queue;
    DeviceManager manager({.queue = queue, .serial = systemSerialPorts(), .bluetooth = systemBluetooth()});
    project::Workbench bench(project::Workbench::Needs{
        .queue = queue, .stateFile = folder / "state.json", .locks = folder / "locks", .defaultWorkspace = folder / "B2OP", .saveDelay = 100ms});
    project::Project p = project::newProject("Live Check", project::FileMode::Python);
    p.files[0].content = *code;
    p.tidy();
    project::DiskState state;
    if (!check("write the project", project::writeProjectFolder(folder / "live_check", p, state), Clock::now()))
        return 1;
    std::optional<base::Result<std::shared_ptr<project::Workbench::Opening>>> read;
    bench.read(folder / "live_check", [&](auto result) { read = std::move(result); });
    live::LiveRuns lives({.devices = manager,
                          .bench = bench,
                          .queue = queue,
                          .shims = base::locatePaths().value().resources.value() / "generated" / "live",
                          .findPython =
                              [] {
                                  return [](std::stop_token stop) -> base::Result<fs::path> {
                                      base::ToolLookup found = base::ToolLocator({}).locate(base::Tool::Python, stop);
                                      if (!found.tool)
                                          return base::fail(std::move(found.tool.error()));
                                      return found.tool->program;
                                  };
                              },
                          .message = [](const std::string& title, const std::string& body) { say("        message: {}: {}", title, body); }});
    const auto until = [&](const std::function<bool()>& condition, std::chrono::milliseconds limit) {
        const auto end = Clock::now() + limit;
        while (!condition() && Clock::now() < end)
        {
            queue.run();
            lives.tick();
            bench.tick();
            std::this_thread::sleep_for(2ms);
        }
        return condition();
    };
    if (!until([&] { return read.has_value(); }, 10s) || !*read)
    {
        expect("open the project", false);
        return 1;
    }
    const int id = bench.adopt(*read->value(), false).id();

    auto start = Clock::now();
    if (std::ranges::any_of(addresses, [](const std::string& a) { return a.size() == 17 && a[2] == ':'; }))
        manager.startScan();
    std::set<std::string> asked;
    until([&] {
        for (const DeviceManager::Found& device : manager.found())
            if (std::ranges::find(addresses, device.address) != addresses.end() && !asked.contains(device.address) && manager.connecting() == 0)
            {
                asked.insert(device.address);
                manager.connect(device);
            }
        return manager.sessions().size() == addresses.size();
    }, 60s);
    manager.stopScan();
    if (!expect("connected", manager.sessions().size() == addresses.size()))
        return 1;
    say("        connected in {} ms", std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());

    std::vector<std::string> keys;
    for (const auto& session : manager.sessions())
        keys.push_back(session->key());
    // The user's program is stopped meanwhile and started again at the end.
    const auto onHub = [&](const std::string& key, std::function<base::Result<std::string>(HubClient&)> work) {
        std::optional<base::Result<std::string>> result;
        manager.find(key)->run<std::string>([&](HubClient& client, const std::stop_token&) { return work(client); },
                                            [&](base::Result<std::string> done) { result = std::move(done); });
        until([&] { return result.has_value(); }, 30s);
        return result ? std::move(*result) : base::Result<std::string>(base::fail("desktop.deviceErrors.noAnswer", "no answer"));
    };
    std::map<std::string, std::string> userPrograms;
    for (const std::string& key : keys)
    {
        const std::string running = onHub(key, [](HubClient& client) -> base::Result<std::string> {
                                        return client.isProgramRunning() ? client.program() + "|" : std::string();
                                    }).value_or("");
        if (running.empty())
            continue;
        userPrograms[key] = onHub(key, [](HubClient& client) -> base::Result<std::string> {
                                const std::string program = client.program();
                                if (auto stopped = client.stopProgram(); !stopped)
                                    return base::fail(stopped.error());
                                return program;
                            }).value_or("");
        until([&] { return !manager.find(key)->isRunning(); }, 10s);
        say("        stopped {}", userPrograms[key]);
    }
    // A program the hub ran before we came (its boot program): only when the user said so.
    if (stopFirst)
        for (const std::string& key : keys)
            if (!userPrograms.contains(key))
            {
                check("stop what the hub runs", onHub(key, [](HubClient& client) -> base::Result<std::string> {
                                                     if (auto stopped = client.stopProgram(); !stopped)
                                                         return base::fail(stopped.error());
                                                     return std::string();
                                                 }),
                      Clock::now());
                until([] { return false; }, 1s);
            }
    const auto restore = [&] {
        for (const auto& [key, program] : userPrograms)
            if (!program.empty() && manager.find(key))
            {
                check("start the user's program again", onHub(key, [program](HubClient& client) -> base::Result<std::string> {
                                                           if (auto run = client.run(program); !run)
                                                               return base::fail(run.error());
                                                           return std::string();
                                                       }),
                      Clock::now());
                say("        started {} again", program);
            }
    };
    std::map<std::string, std::optional<bool>> started;
    start = Clock::now();
    for (const std::string& key : keys)
        lives.start(key, id, "main.py", "/sd/live_check/main.py", [&started, key](bool ok) { started[key] = ok; });
    if (!expect("sessions began", until([&] { return started.size() == keys.size() && std::ranges::all_of(started, [](const auto& s) { return s.second.has_value(); }); }, 30s) &&
                                       std::ranges::all_of(started, [](const auto& s) { return *s.second; })))
    {
        for (const ConsoleLine& line : manager.console().lines())
            say("        | {}", line.text);
        restore();
        return 1;
    }
    say("        began in {} ms", std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
    const auto output = [&] {
        return std::ranges::any_of(manager.console().lines(), [](const ConsoleLine& l) { return l.kind == device::ConsoleKind::Output; });
    };
    until(output, 30s);
    say("        first output after {} ms", std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
    if (stopAfter > 0)
    {
        until([] { return false; }, std::chrono::seconds(stopAfter));
        const auto stopped = Clock::now();
        for (const std::string& key : keys)
            manager.stopProgram(key);
        until([&] { return lives.processCount() == 0; }, 10s);
        say("        Python gone {} ms after Stop", std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - stopped).count());
    }
    const bool over = until([&] {
        return lives.processCount() == 0 && std::ranges::none_of(keys, [&](const std::string& k) { return lives.isLive(k) || (manager.find(k) && manager.find(k)->isRunning()); });
    }, 120s);
    for (const ConsoleLine& line : manager.console().lines())
        say("        | {}{}", keys.size() > 1 ? manager.label(line.device) + ": " : "", line.text);
    expect("no Python left and no session", over);
    restore();
    if (failures == 0)
        say("Everything works.");
    else
        say("{} FAILED", failures);
    std::error_code ec;
    fs::remove_all(folder, ec);
    return failures != 0;
}

/// Firmware: what the hub runs, the latest from the server (downloaded and checked), esptool and
/// the chip. Nothing is written unless `write`: then the whole update runs as in the app.
int checkFirmware(const std::string& port, bool write, bool eraseAll)
{
    namespace fs = std::filesystem;
    const fs::path cache = fs::temp_directory_path() / "b2op-firmware-check";
    base::MainQueue queue;
    DeviceManager manager({.queue = queue, .serial = systemSerialPorts(), .bluetooth = systemBluetooth()});
    const auto until = [&](const std::function<bool()>& condition, std::chrono::milliseconds limit) {
        const auto end = Clock::now() + limit;
        while (!condition() && Clock::now() < end)
        {
            queue.run();
            std::this_thread::sleep_for(5ms);
        }
        return condition();
    };
    auto start = Clock::now();
    until([&] { return std::ranges::any_of(manager.found(), [&](const auto& f) { return f.address == port; }); }, 10s);
    std::optional<base::Result<std::string>> connected;
    for (const DeviceManager::Found& f : manager.found())
        if (f.address == port)
            manager.connect(f, [&](base::Result<std::string> r) { connected = std::move(r); });
    if (!until([&] { return connected.has_value(); }, 30s) || !check("connect", *connected, start))
        return 1;
    const device::Hello hello = manager.find(**connected)->hello();
    say("        {} {} runs firmware {}", hello.boardName, hello.boardVersion, hello.firmware);

    firmware::Store store(cache);
    start = Clock::now();
    base::Result<firmware::Catalog> catalog = store.catalog(std::string(firmware::kCatalogUrl));
    if (!check("firmware list", catalog, start))
        return 1;
    const firmware::Entry* entry = catalog->find(hello.boardName, hello.boardVersion);
    if (!entry && !hello.boardVersion.empty() && hello.boardVersion[0] != 'v')
        entry = catalog->find(hello.boardName, "v" + hello.boardVersion);
    if (!expect("the board is in the list", entry != nullptr))
        return 1;
    say("        latest {}{}", entry->latestVersion, firmware::isNewer(entry->latestVersion, hello.firmware) ? " (newer)" : "");
    start = Clock::now();
    base::Result<firmware::LocalFirmware> files = store.fetch(*entry, entry->latestVersion);
    if (!check("download", files, start))
        return 1;
    std::uint64_t bytes = 0;
    for (const fs::path& f : files->files)
        bytes += fs::file_size(f);
    say("        {} files, {} bytes, {}, chip {}", files->files.size(), bytes, files->verified ? "verified" : "not verified (no checksums)",
        files->manifest.chipFamily);

    firmware::EsptoolSources sources;
    start = Clock::now();
    base::Result<firmware::Esptool> tool = firmware::findEsptool(sources);
    if (!check("esptool", tool, start))
        return 1;
    say("        esptool {} ({})", tool->version.toString(), tool->program.string());

    if (write)
    {
        firmware::Updater updater({.devices = manager, .queue = queue, .store = store, .findEsptool = [&] {
                                       return [t = *tool](std::stop_token) -> base::Result<firmware::Esptool> { return t; };
                                   }});
        start = Clock::now();
        updater.start({.entry = *entry, .version = entry->latestVersion, .port = port, .baud = 460800, .eraseAll = eraseAll, .folder = {},
                       .hubKey = **connected});
        std::size_t shown = 0;
        while (updater.running())
        {
            queue.run();
            updater.tick();
            const std::vector<std::string> log = updater.log();
            for (; shown < log.size(); ++shown)
                say("        | {}", log[shown]);
            std::this_thread::sleep_for(20ms);
        }
        for (const std::vector<std::string> log = updater.log(); shown < log.size(); ++shown)
            say("        | {}", log[shown]);
        expect("updated", updater.phase() == firmware::Updater::Phase::Done);
        say("        {} s, now {}", std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - start).count(), updater.newVersion());
    }
    else
    {
        // Only asks the chip, then lets it start as before.
        const std::string key = **connected;
        manager.disconnect(key);
        until([&] { return manager.find(key) == nullptr; }, 10s);
        until([] { return false; }, 500ms);
        base::ProcessOptions probe;
        probe.program = tool->program;
        probe.arguments = firmware::chipIdArguments(*tool, port, 115200);
        for (std::string& a : probe.arguments)
            if (a == "no-reset" || a == "no_reset")
                a = tool->major() >= 5 ? "hard-reset" : "hard_reset";
        start = Clock::now();
        base::Result<base::ProcessOutput> out = base::runProcess(probe, 60s);
        if (!check("ask the chip", out, start))
            return 1;
        const std::optional<std::string> chip = firmware::chipIn(out->output + out->error);
        say("        chip {}", chip.value_or("?"));
        expect("esptool ended well", out->exitCode == 0);
        expect("the firmware's chip", chip && firmware::sameChip(*chip, files->manifest.chipFamily));
        // Back as before.
        connected.reset();
        until([&] { return std::ranges::any_of(manager.found(), [&](const auto& f) { return f.address == port; }); }, 20s);
        until([] { return false; }, 1500ms);
        for (const DeviceManager::Found& f : manager.found())
            if (f.address == port)
                manager.connect(f, [&](base::Result<std::string> r) { connected = std::move(r); });
        expect("the hub is back", until([&] { return connected.has_value() && connected->has_value(); }, 30s));
    }
    if (failures == 0)
        say("Everything works.");
    else
        say("{} FAILED", failures);
    return failures != 0;
}

int list()
{
    for (const SerialPort& port : systemSerialPorts()->list())
        say("{}  {}  {}", port.path, port.product, port.id());
    say("Looking for hubs over Bluetooth…");
    std::stop_source stop;
    const std::jthread timer([&] {
        std::this_thread::sleep_for(8s);
        stop.request_stop();
    });
    std::mutex mutex;
    std::map<std::string, BleDevice> seen;
    const base::Result<> scanned = systemBluetooth()->scan(
        [&](const BleDevice& device) {
            const std::lock_guard lock(mutex);
            if (!seen.contains(device.address))
                say("{}  {}  {} dBm", device.address, device.name, device.signal.value_or(0));
            seen[device.address] = device;
        },
        stop.get_token());
    if (!scanned)
        say("{} ({})", i18n::tr(scanned.error()), scanned.error().detail);
    stop.request_stop();
    std::quick_exit(scanned ? 0 : 1); // without waiting for the timer
}

} // namespace

int main(int argc, char** argv)
{
    base::log::start({.stderrLevel = std::getenv("B2OP_DEBUG") ? base::log::Level::Debug : base::log::Level::Warning});
    i18n::setTranslations(
        i18n::Translations::load(base::locatePaths().value().resources.value() / "generated" / "i18n").value());
    if (argc < 2)
        return list();

    const std::string address = argv[1];
    const bool ble = address.size() == 17 && address[2] == ':';
    const std::unique_ptr<SerialPorts> ports = systemSerialPorts();
    const std::unique_ptr<Bluetooth> bluetooth = systemBluetooth();
    if (argc > 3 && std::string_view(argv[2]) == "again")
    {
        for (int i = 0; i < std::atoi(argv[3]); ++i)
        {
            Listener quiet;
            HubClient client(ble ? bluetooth->transport(address, address) : ports->transport({.path = address}), quiet);
            const auto begin = Clock::now();
            if (check("connect", client.connect(), begin))
            {
                std::this_thread::sleep_for(1500ms);
                expect("and it stays connected", client.ping().has_value());
            }
        }
        return failures != 0;
    }

    if (argc > 2 && std::string_view(argv[2]) == "firmware")
    {
        // firmware [--write [--erase-all]]: only with --write is anything written
        bool write = false;
        bool erase = false;
        for (int i = 3; i < argc; ++i)
        {
            write = write || std::string_view(argv[i]) == "--write";
            erase = erase || std::string_view(argv[i]) == "--erase-all";
        }
        return checkFirmware(address, write, erase);
    }
    if (argc > 3 && std::string_view(argv[2]) == "liverun")
    {
        // liverun <file.py> [--stop-after=N] [more addresses]
        std::vector<std::string> addresses{address};
        int stopAfter = 0;
        bool stopFirst = false;
        for (int i = 4; i < argc; ++i)
        {
            const std::string_view a = argv[i];
            if (a.starts_with("--stop-after="))
                stopAfter = std::atoi(argv[i] + 13);
            else if (a == "--stop-first")
                stopFirst = true;
            else
                addresses.emplace_back(a);
        }
        return liveRun(addresses, argv[3], stopAfter, stopFirst);
    }
    if (argc > 2 && std::string_view(argv[2]) == "project")
    {
        std::vector<std::string> addresses{address};
        for (int i = 3; i < argc; ++i)
            addresses.emplace_back(argv[i]);
        return checkProject(addresses);
    }
    if (argc > 3 && std::string_view(argv[2]) == "return")
        return waitForReturn(address, std::atoi(argv[3]));

    const auto link = [&] {
        return ble ? bluetooth->transport(address, address) : ports->transport({.path = address});
    };
    if (argc > 3 && std::string_view(argv[2]) == "live")
        return watchLive(link(), std::atoi(argv[3]));
    if (argc > 3 && std::string_view(argv[2]) == "exec")
        return executeFile(link(), argv[3]);
    if (argc > 2 && std::string_view(argv[2]) == "scenes")
        return captureScenes(link(), argc > 3 ? std::filesystem::path(argv[3])
                                              : std::filesystem::path(B2OP_TEST_DATA) / "pictures" / "scenes");

    hwtest::Options options;
    if (const auto paths = base::locatePaths(); paths && paths->resources)
        options.stubs = *paths->resources / "stubs";
    for (int i = 2; i < argc; ++i)
    {
        const std::string_view argument = argv[i];
        if (argument == "--interactive")
            options.interactive = true;
        else if (argument == "--restart")
            options.restart = true;
        else if (argument.starts_with("--only="))
        {
            for (const std::string_view name : base::split(argument.substr(7), ','))
                options.only.emplace(name);
        }
        else if (argument.starts_with("--language="))
            i18n::translations().setLanguage(argument.substr(11));
        else
        {
            say("Unknown argument: {}", argument);
            return 2;
        }
    }
    const int result = runTests(options, link, ble);
    std::quick_exit(result); // without waiting for the keyboard
}
