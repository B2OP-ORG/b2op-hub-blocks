#include "hwtest/HardwareTests.h"

#include "base/Paths.h"
#include "device/ErrorKeys.h"
#include "device/MockHub.h"
#include "i18n/Translations.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>
#include <set>
#include <thread>

using namespace b2op;
using namespace std::chrono_literals;
using device::HubClient;
using device::MockHub;
using hwtest::Answer;
using hwtest::HardwareTests;
using hwtest::State;

namespace
{

class Listener final : public device::HubListener
{
  public:
    void onOutput(device::OutputStream, std::string_view text) override { output += text; }
    void onProgramStart(const std::string& path) override { started.push_back(path); }
    void onProgramEnd(bool, const std::string&) override { ++ended; }
    void onLost() override { lost = true; }
    std::string output;
    std::vector<std::string> started;
    std::atomic<int> ended = 0;
    std::atomic<bool> lost = false;
};

struct Setup
{
    explicit Setup(bool animated = true)
    {
        i18n::setTranslations(
            i18n::Translations::load(base::locatePaths().value().resources.value() / "generated" / "i18n").value());
        MockHub::Options options;
        options.chipId = "0000000000AA";
        options.animated = animated;
        options.files = {{"/sd/mine/main.py", "while True: pass"}};
        hub = std::make_shared<MockHub>(std::move(options));
        connect();
    }
    void connect()
    {
        client = std::make_unique<HubClient>(std::make_unique<device::MockTransport>(hub), listener);
        REQUIRE(client->connect());
    }

    static const hwtest::Entry& find(const std::vector<hwtest::Entry>& entries, std::string_view group,
                                     std::string_view name)
    {
        const auto entry =
            std::ranges::find_if(entries, [&](const hwtest::Entry& e) { return e.group == group && e.name == name; });
        REQUIRE(entry != entries.end());
        return *entry;
    }

    std::shared_ptr<MockHub> hub;
    Listener listener;
    std::unique_ptr<HubClient> client;
};

} // namespace

TEST_CASE("Every test has a name in every language")
{
    const Setup s;
    const HardwareTests tests({.interactive = true, .restart = true});
    std::set<std::string> names;
    for (const hwtest::Entry& entry : tests.entries())
    {
        for (const i18n::Language& language : i18n::translations().languages())
        {
            const std::string group = std::string(hwtest::kTexts) + entry.group;
            CAPTURE(entry.group);
            CAPTURE(entry.name);
            CHECK(i18n::translations().has(language.code, group + ".title"));
            CHECK(i18n::translations().has(language.code, group + "." + entry.name));
        }
        CHECK(names.insert(entry.group + "." + entry.name).second);
    }
}

TEST_CASE("The options choose the tests")
{
    const auto count = [](hwtest::Options options) { return HardwareTests(std::move(options)).entries().size(); };
    const std::size_t plain = count({});
    CHECK(count({.interactive = true}) > plain);
    CHECK(count({.restart = true}) > plain);
    CHECK(count({.only = {"files"}}) < plain);
    CHECK(count({.only = {"nonsense"}}) == 0);
    CHECK(count({.only = {"files.move"}}) == 1);
    CHECK(count({.only = {"files.download"}}) == 2); // and the upload, without which there is nothing
    CHECK(count({.only = {"pins.spi"}}) == 0);       // needs somebody
}

TEST_CASE("A simulated hub passes what it can do, and is left as it was")
{
    Setup s;
    REQUIRE(s.client->run("/sd/mine/main.py"));
    HardwareTests tests({});
    std::atomic<int> changes = 0;
    tests.changed = [&] { ++changes; };
    CHECK(tests.run(*s.client, {}) == HardwareTests::Next::Finished);
    CHECK(tests.isFinished());
    CHECK_FALSE(tests.ending());
    for (const hwtest::Entry& entry : tests.entries())
    {
        CAPTURE(entry.group);
        CAPTURE(entry.name);
        CAPTURE((entry.problem ? entry.problem->detail : ""));
        CHECK((entry.state == State::Passed || entry.state == State::Skipped));
    }
    CHECK(tests.count(State::Passed) > 20);
    CHECK(changes > 40);

    CHECK(s.client->listFolder("/sd").value() == std::vector<device::DirEntry>{{"mine", true}});
    CHECK(s.hub->name() == "Mock Hub");
    CHECK_FALSE(s.hub->isWatched());
    // Its program runs again, and nobody else has heard of those of the tests.
    CHECK(s.client->isProgramRunning());
    CHECK(s.listener.started == std::vector<std::string>{"/sd/mine/main.py", "/sd/mine/main.py"});
    CHECK(s.listener.ended == 1);
    CHECK(s.listener.output.empty());
    const std::string report = tests.report();
    CHECK(report.contains("0000000000AA"));
    CHECK(report.contains("Upload 100 kB"));
}

TEST_CASE("A damaged file is found")
{
    Setup s;
    s.hub->setFaults({.corruptEvery = 3000});
    HardwareTests tests({.only = {"files"}});
    (void)tests.run(*s.client, {});
    CHECK(tests.count(State::Failed) > 0);
}

TEST_CASE("Some tests run again, and the other results stay")
{
    Setup s;
    REQUIRE(s.client->run("/sd/mine/main.py"));
    s.hub->setFaults({.corruptEvery = 3000});
    HardwareTests tests({.only = {"files"}});
    (void)tests.run(*s.client, {});
    const std::vector<hwtest::Entry> before = tests.entries();
    REQUIRE(Setup::find(before, "files", "download").state != State::Passed);
    REQUIRE(Setup::find(before, "files", "move").state == State::Passed);

    s.hub->setFaults({});
    std::set<std::size_t> indices;
    for (std::size_t i = 0; i < before.size(); ++i)
    {
        if (before[i].name == "download")
            indices.insert(i);
    }
    tests.again(indices);
    CHECK_FALSE(tests.isFinished());
    CHECK(tests.progress().total == 2); // the upload comes first
    CHECK(tests.progress().done == 0);
    std::set<std::string> ran;
    tests.changed = [&] {
        for (const hwtest::Entry& entry : tests.entries())
        {
            if (entry.state == State::Running)
                ran.insert(entry.name);
        }
    };
    CHECK(tests.run(*s.client, {}) == HardwareTests::Next::Finished);
    CHECK(tests.isFinished());
    CHECK(ran == std::set<std::string>{"upload", "download"});
    const std::vector<hwtest::Entry> after = tests.entries();
    CHECK(Setup::find(after, "files", "download").state == State::Passed);
    CHECK(Setup::find(after, "files", "move").seconds == Setup::find(before, "files", "move").seconds);
    // The user's program has survived that twice.
    CHECK(s.client->isProgramRunning());
}

TEST_CASE("After a stop, the skipped tests can run")
{
    Setup s;
    HardwareTests tests({.only = {"files"}});
    std::stop_source stop;
    stop.request_stop();
    CHECK(tests.run(*s.client, stop.get_token()) == HardwareTests::Next::Finished);
    REQUIRE(tests.ending());
    std::set<std::size_t> all;
    for (std::size_t i = 0; i < tests.entries().size(); ++i)
        all.insert(i);
    tests.again(all);
    CHECK_FALSE(tests.ending());
    CHECK(tests.run(*s.client, {}) == HardwareTests::Next::Finished);
    // The one with an open file needs Python, which a simulated hub does not have.
    CHECK(tests.count(State::Passed) == static_cast<int>(all.size()) - 1);
}

TEST_CASE("Questions: yes, no and skip")
{
    Setup s(false);
    HardwareTests tests({.interactive = true, .only = {"buttons", "motion"}});
    std::vector<std::string> asked;
    std::atomic<bool> finished = false;
    const std::jthread person([&] {
        int last = 0;
        while (!finished)
        {
            std::this_thread::sleep_for(2ms);
            const std::optional<hwtest::Question> question = tests.question();
            if (!question || question->number == last)
                continue;
            last = question->number;
            asked.push_back(question->text.key);
            if (question->text.key == "desktop.hwTests.ask.pressCenter")
            {
                s.hub->emitLive({.buttons = device::LiveFrame::Buttons{1, 1}});
                s.hub->emitLive({.buttons = device::LiveFrame::Buttons{0, 0}});
            }
            else if (question->text.key == "desktop.hwTests.ask.pressUp")
            {
                tests.answer(last + 1, Answer::No); // not this one
                tests.answer(last, Answer::Skip);
            }
            else if (question->kind == hwtest::Question::Kind::Continue)
            {
                tests.answer(last, Answer::Yes);
            }
            else if (question->text.key == "desktop.hwTests.ask.tiltForward")
            {
                tests.answer(last, Answer::Skip);
            }
        }
    });
    (void)tests.run(*s.client, {});
    finished = true;
    const std::vector<hwtest::Entry> entries = tests.entries();
    const hwtest::Entry& press = Setup::find(entries, "buttons", "press");
    CHECK(press.state == State::Skipped);
    CHECK(press.problem->key == "desktop.hwTests.skip.byUser");
    CHECK(std::ranges::find(asked, "desktop.hwTests.ask.pressUp") != asked.end());
    CHECK(Setup::find(entries, "motion", "tilt").state != State::Waiting);
}

TEST_CASE("Stopping cleans up")
{
    Setup s(false);
    HardwareTests tests({.interactive = true, .only = {"files", "buttons"}});
    std::stop_source stop;
    tests.changed = [&] {
        if (tests.question())
            stop.request_stop();
    };
    CHECK(tests.run(*s.client, stop.get_token()) == HardwareTests::Next::Finished);
    CHECK(tests.isFinished());
    REQUIRE(tests.ending());
    CHECK(device::errors::isCancelled(*tests.ending()));
    CHECK(tests.count(State::Waiting) + tests.count(State::Running) == 0);
    CHECK(s.client->listFolder("/sd").value() == std::vector<device::DirEntry>{{"mine", true}});
    CHECK_FALSE(s.client->isProgramRunning());
}

TEST_CASE("The tests go on after the connection broke")
{
    Setup s;
    REQUIRE(s.client->run("/sd/mine/main.py"));
    HardwareTests tests({.only = {"files"}});
    bool broken = false;
    tests.changed = [&] {
        const std::vector<hwtest::Entry> entries = tests.entries();
        if (!broken && Setup::find(entries, "files", "upload").state == State::Running)
        {
            broken = true;
            s.hub->breakLink();
        }
    };
    REQUIRE(tests.run(*s.client, {}) == HardwareTests::Next::Reconnect);
    CHECK(tests.hasLostHub());
    CHECK_FALSE(tests.isFinished());
    s.connect();
    CHECK(tests.run(*s.client, {}) == HardwareTests::Next::Finished);
    const std::vector<hwtest::Entry> entries = tests.entries();
    CHECK(Setup::find(entries, "files", "upload").state == State::Failed);
    CHECK(Setup::find(entries, "files", "upload").problem->key == device::errors::kLost);
    CHECK(Setup::find(entries, "files", "download").state == State::Skipped);
    CHECK(Setup::find(entries, "files", "move").state == State::Passed);
    CHECK(s.client->listFolder("/sd").value() == std::vector<device::DirEntry>{{"mine", true}});
    CHECK(s.client->isProgramRunning());
}

TEST_CASE("A hub that restarts during a test")
{
    Setup s;
    HardwareTests tests({.only = {"files"}});
    bool done = false;
    tests.changed = [&] {
        const std::vector<hwtest::Entry> entries = tests.entries();
        if (!done && Setup::find(entries, "files", "copy").state == State::Running)
        {
            done = true;
            s.hub->restart();
        }
    };
    CHECK(tests.run(*s.client, {}) == HardwareTests::Next::Finished);
    const std::vector<hwtest::Entry> entries = tests.entries();
    CHECK(Setup::find(entries, "files", "copy").state == State::Failed);
    CHECK(Setup::find(entries, "files", "copy").problem->key == "desktop.hwTests.problem.crashed");
    CHECK(Setup::find(entries, "files", "move").state == State::Passed);
}

TEST_CASE("The hub does not come back")
{
    const Setup s;
    HardwareTests tests({.only = {"files"}});
    tests.giveUp(base::fail(device::errors::kHubNotFound, "gone").error());
    CHECK(tests.isFinished());
    CHECK(tests.count(State::Skipped) == static_cast<int>(tests.entries().size()));
    CHECK(tests.ending()->key == device::errors::kHubNotFound);
}
