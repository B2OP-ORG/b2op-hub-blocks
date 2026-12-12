#include "run/Runner.h"

#include "FakeLinks.h"
#include "TestSupport.h"
#include "base/Files.h"
#include "base/Paths.h"
#include "i18n/Translations.h"
#include "project/Manifest.h"
#include "run/FirmwareFiles.h"

#include <doctest/doctest.h>

#include <thread>

using namespace b2op;
using namespace b2op::run;
using namespace std::chrono_literals;
using device::DeviceManager;
using device::MockHub;
namespace fs = std::filesystem;

namespace
{

struct Setup
{
    Setup()
    {
        i18n::setTranslations(
            i18n::Translations::load(base::locatePaths().value().resources.value() / "generated" / "i18n").value());
        runner.ask.message = [this](const std::string& title, const std::string& body) {
            messages.push_back(title + ": " + body);
        };
        runner.ask.replaceRoot = [this](const std::string&, const std::string&, const RootClaim& claim,
                                        std::function<void(bool)> answer) {
            claims.push_back(claim);
            answer(replace);
        };
        runner.ask.pickDevice = [this](const std::string&, const std::string&, const std::vector<std::string>& keys,
                                       std::function<void(std::optional<std::string>)> answer) {
            ++picks;
            answer(keys.front());
        };
        project::Project p = project::newProject("Sync Test", project::FileMode::Python);
        p.files[0].content = "print('main')\n";
        p.files.push_back({"lib/util.py", "X = 1\n"});
        p.tidy();
        project::DiskState state;
        REQUIRE(project::writeProjectFolder(folder.path() / "sync_test", p, state));
        std::optional<base::Result<std::shared_ptr<project::Workbench::Opening>>> read;
        bench.read(folder.path() / "sync_test", [&](auto result) { read = std::move(result); });
        REQUIRE(until([&] { return read.has_value(); }));
        id = bench.adopt(*read->value(), false).id();
    }

    template <class Condition>
    bool until(Condition condition, std::chrono::milliseconds limit = 5s)
    {
        const auto end = std::chrono::steady_clock::now() + limit;
        while (!condition())
        {
            if (std::chrono::steady_clock::now() > end)
                return false;
            queue.run();
            runner.tick();
            std::this_thread::sleep_for(1ms);
        }
        return true;
    }
    /// Until nothing happens on the hubs any more.
    void settle()
    {
        until([&] {
            return !runner.isBusy() && std::ranges::none_of(manager->sessions(), [](const auto& s) {
                return s->isBusy() || s->isTransferring();
            });
        });
        for (int i = 0; i < 20; ++i)
        {
            queue.run();
            std::this_thread::sleep_for(1ms);
        }
    }

    std::shared_ptr<MockHub> plug(const std::string& port, const std::string& chip, std::string board = "B2OP Hub",
                                  std::map<std::string, std::string> files = {})
    {
        MockHub::Options options;
        options.name = "Hub " + chip.substr(10);
        options.chipId = chip;
        options.board = std::move(board);
        options.files = std::move(files);
        auto hub = std::make_shared<MockHub>(std::move(options));
        world->plug(port, hub, "S" + chip);
        return hub;
    }
    std::string connect(const std::string& port)
    {
        std::vector<DeviceManager::Found> found;
        REQUIRE(until([&] {
            found = manager->found();
            return std::ranges::any_of(found, [&](const auto& f) { return f.address == port; });
        }));
        std::optional<base::Result<std::string>> key;
        manager->connect(*std::ranges::find(found, port, &DeviceManager::Found::address),
                         [&](base::Result<std::string> result) { key = std::move(result); });
        REQUIRE(until([&] { return key.has_value(); }));
        REQUIRE(*key);
        return **key;
    }
    const project::OpenProject& open() const { return *bench.find(id); }
    void edit(const std::string& path, std::string content)
    {
        bench.setText(id, path, std::move(content), false);
    }
    int uploaded(const std::string& key)
    {
        const std::size_t before = notes(key).size();
        runner.upload(id, false, {key});
        settle();
        const std::vector<std::string> lines = notes(key);
        REQUIRE(lines.size() > before);
        const std::string& last = lines.back();
        if (last.find("up to date") != std::string::npos)
            return 0;
        return std::stoi(last.substr(last.find("OK: ") + 4));
    }
    std::vector<std::string> notes(const std::string& key) const
    {
        std::vector<std::string> result;
        for (const device::ConsoleLine& line : manager->console().lines())
        {
            if (line.device == key)
                result.push_back(line.text);
        }
        return result;
    }

    test::TemporaryDirectory folder;
    base::MainQueue queue;
    std::shared_ptr<test::FakeWorld> world = std::make_shared<test::FakeWorld>();
    std::unique_ptr<DeviceManager> manager = std::make_unique<DeviceManager>(
        DeviceManager::Needs{.queue = queue,
                             .serial = std::make_unique<test::FakeSerialPorts>(world),
                             .portInterval = 10ms});
    project::Workbench bench{{.queue = queue,
                              .stateFile = folder.path() / "state.json",
                              .locks = folder.path() / "locks",
                              .defaultWorkspace = folder.path() / "B2OP"}};
    UploadRecords records{folder.path() / "uploads.json"};
    Runner runner{{*manager, bench, records, queue}};
    int id = 0;
    std::vector<std::string> messages;
    std::vector<RootClaim> claims;
    bool replace = true;
    int picks = 0;
};

} // namespace

TEST_CASE("Firmware files")
{
    CHECK(isFirmwareFile("/ports_view.mpy"));
    CHECK(isFirmwareFile("/lib/mpu6050.mpy"));
    CHECK_FALSE(isFirmwareFile("/main.py"));
    CHECK(holdsFirmwareFiles("/lib"));
    CHECK(holdsFirmwareFiles("/lib/dfrobot/gravity"));
    CHECK(holdsFirmwareFiles("/icons"));
    CHECK_FALSE(holdsFirmwareFiles("/"));
    CHECK_FALSE(holdsFirmwareFiles("/stuff"));
}

TEST_CASE("Paths of projects on hubs")
{
    CHECK(projectRoot("Sync Test") == "/sd/sync_test");
    CHECK(devicePathOn(false, "Sync Test", "lib/my file.py") == "/sd/sync_test/lib/my_file.py");
    CHECK(devicePathOn(true, "Sync Test", "lib/util.py") == "/lib/util.py");
}

TEST_CASE_FIXTURE(Setup, "Uploads send everything first, then only what changed")
{
    const auto hub = plug("/dev/ttyACM0", "0000000000AA");
    const std::string key = connect("/dev/ttyACM0");
    CHECK(uploaded(key) == 2);
    CHECK(hub->file("/sd/sync_test/main.py") == "print('main')\n");
    CHECK(hub->file("/sd/sync_test/lib/util.py") == "X = 1\n");
    const std::string manifest = *hub->file("/sd/sync_test/b2op-project.json");
    CHECK(project::parseManifest(manifest)->value("id", "") == open().project().id);
    CHECK(manifest.find("\"sources\"") == std::string::npos);

    CHECK(uploaded(key) == 0);
    edit("lib/util.py", "X = 2\n");
    CHECK(runner.isFileUnsynced(id, "lib/util.py", {key}));
    CHECK_FALSE(runner.isFileUnsynced(id, "main.py", {key}));
    CHECK(uploaded(key) == 1);
    runner.upload(id, true, {key});
    settle();
    CHECK(notes(key).back().find("2 files") != std::string::npos);

    SUBCASE("the records stay for the next session")
    {
        UploadRecords again(folder.path() / "uploads.json");
        CHECK(again.of(open().project().id, key).size() == 3);
    }
    SUBCASE("a file of its own")
    {
        edit("main.py", "print(3)\n");
        runner.uploadFile(id, "main.py");
        settle();
        CHECK(hub->file("/sd/sync_test/main.py") == "print(3)\n");
    }
}

TEST_CASE_FIXTURE(Setup, "A cancelled upload goes on where it stopped")
{
    const auto hub = plug("/dev/ttyACM0", "0000000000AA");
    const std::string key = connect("/dev/ttyACM0");
    bench.change(id, [](project::Project& p) {
        for (int i = 0; i < 6; ++i)
            p.files.push_back({"file" + std::to_string(i) + ".py", std::string(4000, 'x')});
        p.tidy();
        return project::Outcome{};
    });
    MockHub::Faults slow;
    slow.bytesPerSecond = 40000;
    hub->setFaults(slow);
    runner.upload(id, false, {key});
    // Cancelled during the fourth file or so.
    REQUIRE(until([&] {
        const TransferStatus* status = runner.transfer(key);
        return status && status->fileIndex >= 3;
    }));
    runner.cancel(key);
    settle();
    const std::vector<std::string> lines = notes(key);
    CHECK(lines.back().find("cancelled") != std::string::npos);
    CHECK(messages.empty());
    const int before = static_cast<int>(records.of(open().project().id, key).size());
    CHECK(before > 1);
    CHECK(before < 9);
    hub->setFaults({});
    // What went up is not sent again.
    CHECK(uploaded(key) == 9 - before);
    CHECK(hub->file("/sd/sync_test/file5.py") == std::string(4000, 'x'));
}

TEST_CASE_FIXTURE(Setup, "The link breaks during an upload")
{
    const auto hub = plug("/dev/ttyACM0", "0000000000AA");
    const std::string key = connect("/dev/ttyACM0");
    MockHub::Faults faults;
    faults.breakAfter = 300;
    hub->setFaults(faults);
    runner.upload(id, false, {key});
    REQUIRE(until([&] { return !messages.empty(); }));
    CHECK(messages[0].starts_with("Upload failed"));
    CHECK_FALSE(runner.isBusy());
    CHECK(runner.transfer(key) == nullptr);
}

TEST_CASE_FIXTURE(Setup, "Each hub has its own record")
{
    plug("/dev/ttyACM0", "0000000000AA");
    plug("/dev/ttyACM1", "0000000000BB");
    const std::string a = connect("/dev/ttyACM0");
    const std::string b = connect("/dev/ttyACM1");
    CHECK(uploaded(a) == 2);
    CHECK(uploaded(b) == 2);
    CHECK(uploaded(a) == 0);
    edit("main.py", "print('x')\n");
    CHECK(runner.isFileUnsynced(id, "main.py", {b}));
    SUBCASE("both at the same time")
    {
        runner.upload(id, false, {a, b});
        settle();
        CHECK_FALSE(runner.isFileUnsynced(id, "main.py", {a, b}));
    }
}

TEST_CASE_FIXTURE(Setup, "A board without an SD card holds one project in /")
{
    const auto hub = plug("/dev/ttyACM0", "0000000000AA", std::string(device::kGenericEsp32S3Model),
                          {{"/lib/mpu6050.mpy", "fw"}});
    const std::string key = connect("/dev/ttyACM0");
    CHECK(Runner::isSingleProject(*manager->find(key)));
    CHECK(uploaded(key) == 2);
    CHECK(claims.empty());
    CHECK(hub->file("/main.py") == "print('main')\n");
    CHECK(hub->file("/lib/util.py") == "X = 1\n");
    CHECK(hub->file("/b2op-project.json"));
    CHECK_FALSE(hub->file("/sd/sync_test/main.py"));
}

TEST_CASE_FIXTURE(Setup, "Replacing another project on a board without SD card asks first and keeps firmware files")
{
    const auto hub = plug("/dev/ttyACM0", "0000000000AA", std::string(device::kGenericEsp32S3Model),
                          {{"/b2op-project.json", R"({"format":"b2op-project","id":"other","title":"Other"})"},
                           {"/main.py", "old"},
                           {"/stuff/a.py", "a"},
                           {"/icons/icon_motor.mpy", "fw"},
                           {"/ports_view.mpy", "fw"},
                           {"/lib/mpu6050.mpy", "fw"},
                           {"/lib/mine.py", "other project's"}});
    const std::string key = connect("/dev/ttyACM0");
    replace = false;
    runner.upload(id, false, {key});
    settle();
    REQUIRE(claims.size() == 1);
    CHECK(claims[0].existing == "Other");
    CHECK(claims[0].entries == std::vector<std::string>{"b2op-project.json", "lib/mine.py", "main.py", "stuff/"});
    CHECK(hub->file("/main.py") == "old");
    CHECK(messages.empty()); // cancelled: nothing to complain about

    replace = true;
    CHECK(uploaded(key) == 2);
    CHECK(claims.size() == 2);
    CHECK_FALSE(hub->file("/stuff/a.py"));
    CHECK(hub->file("/main.py") == "print('main')\n");
    CHECK(hub->file("/icons/icon_motor.mpy"));
    CHECK(hub->file("/ports_view.mpy"));
    CHECK(hub->file("/lib/mpu6050.mpy"));
    CHECK_FALSE(hub->file("/lib/mine.py"));

    // Its own project now: no question.
    CHECK(uploaded(key) == 0);
    CHECK(claims.size() == 2);

    SUBCASE("trusted again on the next connection")
    {
        manager->disconnect(key);
        REQUIRE(until([&] { return manager->sessions().empty(); }));
        const std::string again = connect("/dev/ttyACM0");
        CHECK(uploaded(again) == 0);
        CHECK(claims.size() == 2);
    }
}

TEST_CASE_FIXTURE(Setup, "Running")
{
    const auto a = plug("/dev/ttyACM0", "0000000000AA");
    const auto b = plug("/dev/ttyACM1", "0000000000BB");
    const std::string keyA = connect("/dev/ttyACM0");
    const std::string keyB = connect("/dev/ttyACM1");

    SUBCASE("each bound hub runs its file")
    {
        bench.change(id, [](project::Project& p) {
            project::createFile(p, "", "b.py", "while True: pass\n", std::nullopt);
            p.bind("0000000000AA", std::string("main.py"));
            p.bind("0000000000BB", std::string("b.py"));
            p.bind("0000000000FF", std::string("main.py"), "Away");
            return project::Outcome{};
        });
        runner.run(id);
        REQUIRE(until([&] { return runner.lastRun(keyA) && runner.lastRun(keyB) && !runner.isBusy(); }));
        settle();
        CHECK(runner.lastRun(keyA)->path == "/sd/sync_test/main.py");
        CHECK(runner.lastRun(keyB)->path == "/sd/sync_test/b.py");
        // Every file went to both hubs.
        CHECK(a->file("/sd/sync_test/b.py"));
        CHECK(b->file("/sd/sync_test/lib/util.py"));
        std::vector<std::string> devices = runner.projectDevices(id);
        std::ranges::sort(devices);
        CHECK(devices == std::vector<std::string>{keyA, keyB});
        CHECK(picks == 0);
        // The hub's name is kept with its binding.
        CHECK(until([&] { return open().project().binding("0000000000AA")->name == "Hub AA"; }));
        CHECK(open().project().binding("0000000000FF")->name == "Away");
    }
    SUBCASE("a bound file that is missing")
    {
        bench.change(id, [](project::Project& p) {
            p.bind("0000000000AA", std::string("gone.py"));
            return project::Outcome{};
        });
        runner.run(id);
        REQUIRE(messages.size() == 1);
        CHECK(messages[0].starts_with("Missing file"));
    }
    SUBCASE("reload: stop, upload what changed, start again")
    {
        manager->setActive(keyA);
        edit("main.py", "while True: pass\n");
        runner.run(id);
        REQUIRE(until([&] { return manager->find(keyA)->isRunning(); }));
        settle();
        edit("main.py", "while True:\n    pass\n");
        runner.reload(id);
        REQUIRE(until([&] { return runner.isReloading(keyA); }, 1s));
        REQUIRE(until([&] { return !runner.isReloading(keyA) && manager->find(keyA)->isRunning(); }));
        CHECK(a->file("/sd/sync_test/main.py") == "while True:\n    pass\n");
        const std::vector<std::string> lines = notes(keyA);
        CHECK(std::ranges::find(lines, "[reload]") != lines.end());
        runner.stop(id);
        CHECK(until([&] { return !manager->find(keyA)->isRunning(); }));
    }
    SUBCASE("stop during a reload: the program does not start again")
    {
        manager->setActive(keyA);
        edit("main.py", "while True: pass\n");
        runner.run(id);
        REQUIRE(until([&] { return manager->find(keyA)->isRunning(); }));
        settle();
        edit("main.py", std::string(20000, '#') + "\nwhile True: pass\n");
        MockHub::Faults slow;
        slow.bytesPerSecond = 20000;
        a->setFaults(slow);
        runner.reload(id);
        REQUIRE(until([&] { return runner.isSyncing(keyA); }));
        runner.stop(id);
        settle();
        a->setFaults({});
        until([] { return false; }, 300ms);
        CHECK_FALSE(manager->find(keyA)->isRunning());
        CHECK_FALSE(runner.isReloading(keyA));
        CHECK(messages.empty());

        // Pressed after the upload, while the start is being prepared.
        std::function<void(base::Result<>)> prepared;
        runner.beforeRun = [&](const std::string&, const RunTarget&, std::function<void(base::Result<>)> done) {
            prepared = std::move(done);
        };
        runner.reload(id);
        REQUIRE(until([&] { return prepared != nullptr; }));
        runner.stop(id);
        prepared({});
        settle();
        until([] { return false; }, 300ms);
        CHECK_FALSE(manager->find(keyA)->isRunning());
        CHECK_FALSE(runner.isReloading(keyA));
    }
    SUBCASE("something to prepare before the start; an error stops it")
    {
        manager->setActive(keyA);
        runner.beforeRun = [](const std::string&, const RunTarget& target, std::function<void(base::Result<>)> done) {
            CHECK(target.entry == "main.py");
            done(base::fail("desktop.deviceErrors.hub", "no", {{"message", "not ready"}}));
        };
        runner.run(id);
        settle();
        REQUIRE(messages.size() == 1);
        CHECK(messages[0].find("not ready") != std::string::npos);
        CHECK_FALSE(manager->find(keyA)->isRunning());
    }
}

TEST_CASE_FIXTURE(Setup, "A project comes back from the hub as it went")
{
    plug("/dev/ttyACM0", "0000000000AA");
    const std::string key = connect("/dev/ttyACM0");
    bench.change(id, [](project::Project& p) {
        p.bind("0000000000AA", std::string("main.py"), "Hub AA");
        p.setMode("main.py", project::FileMode::Python);
        p.folders.push_back("empty");
        p.tidy();
        return project::Outcome{};
    });
    runner.upload(id, true, {key});
    settle();

    std::optional<base::Result<std::vector<HubProject>>> list;
    runner.listHubProjects(key, [&](auto result) { list = std::move(result); });
    REQUIRE(until([&] { return list.has_value(); }));
    REQUIRE(*list);
    REQUIRE((*list)->size() == 1);
    CHECK((**list)[0].title == "Sync Test");
    CHECK((**list)[0].folder == "/sd/sync_test");

    std::optional<base::Result<project::Entries>> entries;
    runner.downloadProject(key, (**list)[0].folder, [&](auto result) { entries = std::move(result); });
    REQUIRE(until([&] { return entries.has_value(); }));
    REQUIRE(*entries);
    const project::Imported back = project::projectFromEntries(**entries, "x");
    const project::Project& original = open().project();
    CHECK(back.project.id == original.id);
    CHECK(back.project.title == original.title);
    CHECK(back.project.hubs == original.hubs);
    CHECK(back.project.folders == original.folders);
    REQUIRE(back.project.files.size() == original.files.size());
    for (std::size_t i = 0; i < original.files.size(); ++i)
    {
        CHECK(back.project.files[i].path == original.files[i].path);
        CHECK(back.project.files[i].content == original.files[i].content);
    }
    CHECK(project::manifestText(back.project) == project::manifestText(original, {.sources = false}));
}

TEST_CASE_FIXTURE(Setup, "Folders on the hub")
{
    const auto hub = plug("/dev/ttyACM0", "0000000000AA", "B2OP Hub", {{"/sd/a/existing.py", "1"}});
    const std::string key = connect("/dev/ttyACM0");
    std::optional<base::Result<>> made;
    manager->find(key)->run<void>(
        [](device::HubClient& client, const std::stop_token&) { return ensureFolders(client, {"/sd/a/b/c"}); },
        [&](base::Result<> result) { made = result; });
    REQUIRE(until([&] { return made.has_value(); }));
    CHECK(*made);
    made.reset();
    manager->find(key)->run<void>(
        [](device::HubClient& client, const std::stop_token&) {
            return ensureFolders(client, {"/sd/a/existing.py/x"});
        },
        [&](base::Result<> result) { made = result; });
    REQUIRE(until([&] { return made.has_value(); }));
    REQUIRE_FALSE(*made);
    CHECK(made->error().key == "runs.sync.isFile");
}

TEST_CASE("Run plan")
{
    i18n::setTranslations(
        i18n::Translations::load(base::locatePaths().value().resources.value() / "generated" / "i18n").value());
    project::Project p = project::newProject("P", project::FileMode::Python);
    const auto label = [](const std::string& key) { return key; };
    CHECK(resolveRunPlan(p, {}, "", label).problem->title == "No hub connected");
    const std::vector<Runnable> two{{"chip:A", "A"}, {"chip:B", "B"}};
    CHECK(resolveRunPlan(p, two, "", label).pick);
    CHECK(resolveRunPlan(p, two, "chip:B", label).items == std::vector<PlanItem>{{"chip:B", "main.py"}});
    CHECK(resolveRunPlan(p, {two[0]}, "", label).items == std::vector<PlanItem>{{"chip:A", "main.py"}});
    p.bind("A", std::string("main.py"));
    CHECK(resolveRunPlan(p, two, "chip:B", label).items == std::vector<PlanItem>{{"chip:A", "main.py"}});
    project::deleteFile(p, "main.py");
    CHECK(resolveRunPlan(p, two, "chip:B", label).problem->title == "Missing file");
    p.hubs.clear();
    CHECK(resolveRunPlan(p, two, "chip:B", label).problem->title == "No main.py");
}

TEST_CASE("Auto-reload")
{
    using Mode = ReloadRule::Mode;
    project::Project p = project::newProject("P", project::FileMode::Python);
    p.files.push_back({"blocks.py", project::newBlocksContent() + "print(1)\n"});
    p.setMode("blocks.py", project::FileMode::Blocks);
    AutoReload reload;
    reload.setRules({ReloadRule{Mode::Delay, 1000ms}, ReloadRule{Mode::Off}, ReloadRule{Mode::Focus}});
    const auto t0 = AutoReload::Clock::now();

    // Not running: nothing.
    p.file("main.py")->content = "x";
    reload.changed(p, t0);
    CHECK_FALSE(reload.due(false, t0 + 5s));
    p.file("main.py")->content = "";

    reload.started(p);
    SUBCASE("python files: when the focus leaves the editor")
    {
        p.file("main.py")->content = "print(2)\n";
        reload.changed(p, t0);
        CHECK_FALSE(reload.due(false, t0 + 10s));
        reload.focusLeft();
        CHECK(reload.due(false, t0 + 10s));
        CHECK(reload.changedNames(p) == std::vector<std::string>{"main.py"});
    }
    SUBCASE("an edit that was undone is no change")
    {
        p.file("main.py")->content = "print(2)\n";
        reload.changed(p, t0);
        p.file("main.py")->content = "";
        reload.changed(p, t0);
        reload.focusLeft();
        CHECK_FALSE(reload.due(false, t0));
    }
    SUBCASE("blocks: after the delay, and only when the Python changes")
    {
        p.file("blocks.py")->content = project::newBlocksContent().replace(40, 1, "5") + "print(1)\n";
        reload.changed(p, t0);
        CHECK_FALSE(reload.nextWake());
        p.file("blocks.py")->content = project::newBlocksContent() + "print(2)\n";
        reload.changed(p, t0);
        CHECK(reload.nextWake() == t0 + 1000ms);
        CHECK_FALSE(reload.due(false, t0 + 500ms));
        // Busy: a little later.
        CHECK_FALSE(reload.due(true, t0 + 1000ms));
        CHECK(reload.nextWake() == t0 + 1000ms + AutoReload::kRetry);
        CHECK(reload.due(false, t0 + 2000ms));
        CHECK_FALSE(reload.nextWake());
    }
    SUBCASE("stopped: nothing more")
    {
        p.file("blocks.py")->content = project::newBlocksContent() + "print(2)\n";
        reload.changed(p, t0);
        reload.stopped();
        CHECK_FALSE(reload.due(false, t0 + 5s));
    }
}
