#include "lsp/Client.h"
#include "lsp/ErrorKeys.h"

#include "TestSupport.h"

#include <doctest/doctest.h>

#include <chrono>
#include <thread>

using namespace b2op;
using namespace b2op::lsp;
using namespace std::chrono_literals;

namespace
{

/// Runs posted work until `done` says so; false after the timeout.
template <class F>
bool runUntil(base::MainQueue& queue, F done, std::chrono::milliseconds timeout = 10s)
{
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (!done())
    {
        if (std::chrono::steady_clock::now() > end)
            return false;
        if (queue.run() == 0)
            std::this_thread::sleep_for(2ms);
    }
    return true;
}

struct Fixture
{
    base::MainQueue queue;
    int ready = 0;
    std::vector<Client::State> states;
    std::vector<std::pair<std::string, Json>> notes;
    Json configuration = Json::array({"configured"});
    std::unique_ptr<Client> client;

    explicit Fixture(std::vector<std::string> arguments = {"fake-lsp"}, RestartPolicy policy = {})
    {
        if (policy.firstDelay == RestartPolicy{}.firstDelay)
            policy.firstDelay = 20ms;
        client = std::make_unique<Client>(Client::Needs{
            .queue = queue,
            .command = {.program = test::helperProgram(), .arguments = std::move(arguments)},
            .initializeParams = {{"processId", nullptr}, {"capabilities", Json::object()}},
            .restart = policy,
            .onNotification = [this](const std::string& method, const Json& params) { notes.emplace_back(method, params); },
            .onRequest = [this](const std::string& method, const Json&) {
                return method == "workspace/configuration" ? configuration : Json();
            },
            .onReady = [this] { ++ready; },
            .onState = [this](Client::State state) { states.push_back(state); },
            .onLog = {},
        });
    }

    bool running() { return runUntil(queue, [&] { return client->state() == Client::State::Running; }); }

    /// The result of one request, waiting for it.
    base::Result<Json> ask(const std::string& method, Json params = Json::object())
    {
        std::optional<base::Result<Json>> result;
        client->request(method, std::move(params), [&](base::Result<Json> r) { result = std::move(r); });
        REQUIRE(runUntil(queue, [&] { return result.has_value(); }));
        return *result;
    }
};

} // namespace

TEST_CASE("the client starts the server and talks to it")
{
    Fixture f;
    f.client->start();
    REQUIRE(f.running());
    CHECK(f.ready == 1);
    CHECK(f.client->serverInfo()["name"] == "fake");
    CHECK(f.client->capabilities()["positionEncoding"] == "utf-16");

    CHECK(f.ask("test/echo", {{"a", "árvíztűrő 😀"}}).value() == Json{{"a", "árvíztűrő 😀"}});
    // The server's own request is answered.
    CHECK(f.ask("test/ask").value() == Json::array({"configured"}));
    // Notifications arrive.
    CHECK(f.ask("test/notify", {{"n", 1}}).value().is_null());
    REQUIRE(f.notes.size() == 1);
    CHECK(f.notes[0].first == "test/note");
    // Unknown methods give an error.
    const base::Result<Json> unknown = f.ask("test/unknown");
    REQUIRE(!unknown);
    CHECK(unknown.error().key == errors::kServerError);
    f.client->stop();
    CHECK(f.client->state() == Client::State::Stopped);
}

TEST_CASE("answers in another order reach the right request")
{
    Fixture f;
    f.client->start();
    REQUIRE(f.running());
    std::vector<std::string> order;
    f.client->request("test/later", {}, [&](base::Result<Json> r) { order.push_back(r.value().get<std::string>()); });
    f.client->request("test/echo", "first", [&](base::Result<Json> r) { order.push_back(r.value().get<std::string>()); });
    REQUIRE(runUntil(f.queue, [&] { return order.size() == 2; }));
    CHECK(order == std::vector<std::string>{"first", "later"});
}

TEST_CASE("a cancelled request never gets its reply")
{
    Fixture f;
    f.client->start();
    REQUIRE(f.running());
    bool called = false;
    const int id = f.client->request("test/slow", {{"ms", 200}}, [&](base::Result<Json>) { called = true; });
    f.client->cancel(id);
    CHECK(f.client->pending() == 0);
    // A later request still works, and the slow answer was dropped.
    CHECK(f.ask("test/echo", 5).value() == 5);
    CHECK(!called);
}

TEST_CASE("broken output is skipped")
{
    Fixture f;
    f.client->start();
    REQUIRE(f.running());
    CHECK(f.ask("test/garbage").value() == "after garbage");
    CHECK(f.ask("test/echo", 1).value() == 1);
}

TEST_CASE("a crash fails waiting requests and the server comes back")
{
    Fixture f;
    f.client->start();
    REQUIRE(f.running());
    std::optional<base::Result<Json>> slow; // answered only after the next request, which crashes
    f.client->request("test/later", {}, [&](base::Result<Json> r) { slow = std::move(r); });
    const base::Result<Json> crash = f.ask("test/crash");
    REQUIRE(!crash);
    CHECK(crash.error().key == errors::kServerNotRunning);
    REQUIRE(slow.has_value());
    CHECK(!*slow);
    CHECK(f.client->lastError().has_value());

    // Requests while it is away fail at once instead of waiting.
    CHECK(f.client->state() != Client::State::Running);
    CHECK(!f.ask("test/echo", 1));

    REQUIRE(f.running());
    CHECK(f.ready == 2);
    CHECK(f.ask("test/echo", 2).value() == 2);
}

TEST_CASE("after too many crashes the client gives up until restart()")
{
    Fixture f({"fake-lsp"}, RestartPolicy{.firstDelay = 5ms, .longestDelay = 20ms, .maxRestarts = 2, .window = 60s});
    f.client->start();
    for (int i = 0; i < 3; ++i)
    {
        REQUIRE(f.running());
        (void)f.ask("test/crash");
    }
    REQUIRE(runUntil(f.queue, [&] { return f.client->state() == Client::State::Failed; }));
    // It stays failed.
    runUntil(f.queue, [] { return false; }, 100ms);
    CHECK(f.client->state() == Client::State::Failed);
    f.client->restart();
    REQUIRE(f.running());
    CHECK(f.ask("test/echo", 3).value() == 3);
}

TEST_CASE("a slow start: requests before it is ready fail, later ones work")
{
    Fixture f({"fake-lsp", "300"});
    f.client->start();
    CHECK(f.client->state() == Client::State::Starting);
    CHECK(!f.ask("test/echo", 1));
    REQUIRE(f.running());
    CHECK(f.ask("test/echo", 1).value() == 1);
}

TEST_CASE("a program that cannot be started fails without retrying")
{
    base::MainQueue queue;
    std::vector<Client::State> states;
    Client client(Client::Needs{.queue = queue,
                                .command = {.program = "/nonexistent/language-server"},
                                .initializeParams = Json::object(),
                                .restart = {},
                                .onNotification = {},
                                .onRequest = {},
                                .onReady = {},
                                .onState = [&](Client::State s) { states.push_back(s); },
                                .onLog = {}});
    client.start();
    REQUIRE(runUntil(queue, [&] { return client.state() == Client::State::Failed; }));
    REQUIRE(client.lastError().has_value());
    CHECK(client.lastError()->key != errors::kServerEnded);
}

TEST_CASE("the client can be destroyed while the server works")
{
    Fixture f;
    f.client->start();
    REQUIRE(f.running());
    f.client->request("test/slow", {{"ms", 300}}, [](base::Result<Json>) { FAIL("called after the end"); });
    f.client.reset();
    runUntil(f.queue, [] { return false; }, 400ms);
}
