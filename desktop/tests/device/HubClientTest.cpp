#include "device/HubClient.h"
#include "device/ErrorKeys.h"
#include "device/MockHub.h"

#include <doctest/doctest.h>
#include <fmt/format.h>

#include <algorithm>
#include <atomic>
#include <future>
#include <mutex>
#include <thread>

using namespace b2op;
using namespace b2op::device;
using namespace std::chrono_literals;

namespace
{

/// Writes down everything the hub reports.
class Recorder final : public HubListener
{
  public:
    void onOutput(OutputStream stream, std::string_view text) override
    {
        const std::lock_guard lock(m_mutex);
        (stream == OutputStream::Output ? output : error) += text;
    }
    void onProgramStart(const std::string& path) override { add("start " + path); }
    void onProgramEnd(bool ok, const std::string& message) override
    {
        add(std::string(ok ? "end" : "failed") + (message.empty() ? "" : " " + message));
    }
    void onRemote(const RemoteEvent& event) override
    {
        const std::lock_guard lock(m_mutex);
        remote.push_back(event);
    }
    void onNet(const NetEvent& event) override { add("net " + event.name); }
    void onLive(const LiveFrame& frame) override
    {
        const std::lock_guard lock(m_mutex);
        live.push_back(frame);
    }
    void onEcho(const Frame& frame) override { add(formatEcho(frame)); }
    void onRestart() override { add("restart"); }
    void onLost() override { add("lost"); }

    std::vector<std::string> events() const
    {
        const std::lock_guard lock(m_mutex);
        return m_events;
    }
    template <class Function>
    auto read(Function function) const
    {
        const std::lock_guard lock(m_mutex);
        return function(*this);
    }
    std::string output;
    std::string error;
    std::vector<RemoteEvent> remote;
    std::vector<LiveFrame> live;

  private:
    void add(std::string event)
    {
        const std::lock_guard lock(m_mutex);
        m_events.push_back(std::move(event));
    }
    mutable std::mutex m_mutex;
    std::vector<std::string> m_events;
};

template <class Condition>
bool eventually(Condition condition, std::chrono::milliseconds limit = 5s)
{
    const auto end = std::chrono::steady_clock::now() + limit;
    while (!condition())
    {
        if (std::chrono::steady_clock::now() > end)
            return false;
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

struct Setup
{
    explicit Setup(MockHub::Options options = {}) : hub(std::make_shared<MockHub>(std::move(options))) {}

    void connect() { REQUIRE(client.connect()); }
    std::vector<Frame> frames(Kind kind) const
    {
        std::vector<Frame> found;
        for (Frame& frame : hub->received())
        {
            if (frame.kind == static_cast<std::uint8_t>(kind))
                found.push_back(std::move(frame));
        }
        return found;
    }

    Recorder recorder;
    std::shared_ptr<MockHub> hub;
    HubClient client{std::make_unique<MockTransport>(hub), recorder};
};

std::string repeated(std::size_t size)
{
    std::string text;
    for (std::size_t i = 0; i < size; ++i)
        text += static_cast<char>(i * 7);
    return text;
}

std::string text(const base::Result<Bytes>& bytes)
{
    REQUIRE(bytes);
    return std::string(asText(*bytes));
}

} // namespace

// ── Getting to know each other ───────────────────────────────────────────────────────────

TEST_CASE("Connecting tells who the hub is")
{
    Setup s({.name = "Rex", .chipId = "0011223344AA"});
    s.connect();
    const Hello& hello = s.client.hello();
    CHECK(hello.boardName == "B2OP Hub");
    CHECK(hello.deviceName == "Rex");
    CHECK(hello.chipId == "0011223344AA");
    CHECK(hello.version == ProtocolVersion{1, 9, 0});
    CHECK(s.hub->clock().has_value());
    CHECK(s.recorder.events().empty());
    s.client.close();
    CHECK(s.recorder.events().empty()); // closing is not losing
}

TEST_CASE("Every supported version connects and has its features")
{
    for (int minor = kMinProtocolMinor; minor <= Features::newestMinor() + 2; ++minor)
    {
        CAPTURE(minor);
        Setup s({.version = {1, minor, 0}});
        s.connect();
        CHECK(s.client.supports(Kind::Net) == (minor >= 6));
        CHECK(s.client.supports(Kind::Live) == (minor >= 7));
        CHECK(s.client.listTrash().has_value() == (minor >= 9));
        const base::Result<> watched = s.client.watchLive(true);
        CHECK(watched.has_value() == (minor >= 7));
        if (!watched)
            CHECK(watched.error().key == errors::kUnsupported);
        CHECK(s.client.evaluate("1").has_value() == (minor >= 7));
        CHECK(s.client.ping());
    }
}

TEST_CASE("Hubs this program cannot work with")
{
    const auto errorOf = [](MockHub::Options options, MockHub::Faults faults = {}) {
        Setup s(std::move(options));
        s.client.setTimeout(50ms);
        s.hub->setFaults(faults);
        const base::Result<> connected = s.client.connect();
        REQUIRE_FALSE(connected);
        CHECK(errors::isRefusal(connected.error()));
        // The link is closed, so another program could use it.
        CHECK(s.hub->attach());
        return connected.error();
    };
    CHECK(errorOf({.version = {1, 3, 0}}).key == errors::kHubTooOld);
    CHECK(errorOf({.version = {1, 3, 0}}).values.front().second == "1.3.0");
    CHECK(errorOf({.version = {0, 0, 0}}).values.front().second == "< 1.0.0");
    CHECK(errorOf({.version = {2, 0, 0}}).key == errors::kAppTooOld);
    CHECK(errorOf({}, {.withoutCaps = true}).key == errors::kNoBoardCaps);
    CHECK(errorOf({}, {.silent = true}).key == errors::kNoHello);
}

TEST_CASE("The size of fast writes comes from the system, else from the hub")
{
    Setup s;
    s.hub->setFaults({.maxPayload = 0});
    s.connect();
    CHECK(s.client.transport().maxPayload() == 182);
    CHECK(s.frames(Kind::MtuReq).size() == 1);
    Setup t;
    t.hub->setFaults({.maxPayload = 100});
    t.connect();
    CHECK(t.frames(Kind::MtuReq).empty());
}

TEST_CASE("Connecting can be cancelled")
{
    Setup s;
    s.hub->setFaults({.silent = true});
    s.client.setTimeout(100ms);
    std::stop_source stop;
    stop.request_stop();
    const base::Result<> connected = s.client.connect(stop.get_token());
    REQUIRE_FALSE(connected);
    CHECK(errors::isCancelled(connected.error()));
}

// ── Requests ─────────────────────────────────────────────────────────────────────────────

TEST_CASE("Files")
{
    Setup s({.files = {{"/sd/a.py", "x"}, {"/sd/sub/b.py", "y"}}});
    s.connect();
    CHECK(s.client.listFolder("/sd").value() == std::vector<DirEntry>{{"a.py", false}, {"sub", true}});

    REQUIRE(s.client.writeFile("/sd/új.py", asBytes("print('hi')\n")));
    CHECK(text(s.client.readFile("/sd/új.py")) == "print('hi')\n");
    REQUIRE(s.client.writeFile("/sd/empty.py", {}));
    CHECK(text(s.client.readFile("/sd/empty.py")).empty());

    REQUIRE(s.client.move("/sd/a.py", "/sd/c.py"));
    CHECK_FALSE(s.hub->file("/sd/a.py"));
    REQUIRE(s.client.copy("/sd/c.py", "/sd/d.py"));
    CHECK(s.hub->file("/sd/d.py") == "x");
    REQUIRE(s.client.remove("/sd/d.py"));
    CHECK_FALSE(s.hub->file("/sd/d.py"));
    REQUIRE(s.client.makeFolder("/sd/x/y"));
    CHECK(s.client.listFolder("/sd/x").value() == std::vector<DirEntry>{{"y", true}});

    const base::Result<Bytes> missing = s.client.readFile("/sd/none");
    REQUIRE_FALSE(missing);
    CHECK(missing.error().key == errors::kHub);
    CHECK(missing.error().values.front().second == "read: no such file: /sd/none");
    CHECK(s.client.writeFile(std::string(256, 'x'), {}).error().key == errors::kPathTooLong);
}

TEST_CASE("Trash")
{
    Setup s({.files = {{"/sd/a.py", "x"}, {"/sd/sub/b.py", "yy"}, {"/sd/sub/deep/c.py", "zzz"}}});
    s.connect();
    CHECK(s.client.listTrash().value().empty());
    const std::string file = s.client.moveToTrash("/sd/a.py").value();
    const std::string folder = s.client.moveToTrash("/sd/sub").value();
    CHECK_FALSE(s.hub->file("/sd/a.py"));
    // The hub's own folder for it is nothing to see, or to delete.
    CHECK(s.client.listFolder("/sd").value().empty());
    std::vector<TrashItem> items = s.client.listTrash().value();
    REQUIRE(items.size() == 2);
    CHECK(items[0].id == file);
    CHECK(items[0].path == "/sd/a.py");
    CHECK(items[0].time > 1'700'000'000);
    CHECK(items[1].isFolder);
    CHECK(items[1].size == 5);

    CHECK(s.client.restoreFromTrash(folder).value() == "/sd/sub");
    CHECK(s.hub->file("/sd/sub/deep/c.py") == "zzz");
    REQUIRE(s.client.writeFile("/sd/a.py", asBytes("new")));
    const base::Result<std::string> taken = s.client.restoreFromTrash(file);
    REQUIRE_FALSE(taken);
    CHECK(taken.error().key == errors::kNameTaken);
    CHECK(s.hub->file("/sd/a.py") == "new");
    CHECK(s.client.restoreFromTrash(file, "/sd/new/a.py").value() == "/sd/new/a.py");
    CHECK(s.hub->file("/sd/new/a.py") == "x");
    CHECK(s.client.restoreFromTrash(file).error().key == errors::kFileGone);
    CHECK(s.client.moveToTrash("/sd/none").error().key == errors::kFileGone);

    const std::string again = s.client.moveToTrash("/sd/a.py").value();
    REQUIRE(s.client.moveToTrash("/sd/new"));
    REQUIRE(s.client.deleteFromTrash(again));
    CHECK(s.client.deleteFromTrash(again).error().key == errors::kFileGone);
    CHECK(s.client.listTrash().value().size() == 1);
    REQUIRE(s.client.emptyTrash());
    CHECK(s.client.listTrash().value().empty());
}

TEST_CASE("The trash with many items comes in pages")
{
    MockHub::Options options;
    for (int i = 0; i < 100; ++i)
        options.files[fmt::format("/sd/a file with a long name {:03}.txt", i)] = "";
    Setup s(std::move(options));
    s.connect();
    for (int i = 0; i < 100; ++i)
        REQUIRE(s.client.moveToTrash(fmt::format("/sd/a file with a long name {:03}.txt", i)));
    const std::vector<TrashItem> items = s.client.listTrash().value();
    REQUIRE(items.size() == 100);
    for (int i = 0; i < 100; ++i)
        CHECK(items[static_cast<std::size_t>(i)].path == fmt::format("/sd/a file with a long name {:03}.txt", i));
}

TEST_CASE("Moving to the trash can be stopped, unless it is too late")
{
    Setup s({.files = {{"/sd/a.py", "x"}}});
    s.connect();
    s.hub->setFaults({.holdTransfers = true});
    std::stop_source stop;
    auto moved = std::async(std::launch::async, [&] { return s.client.moveToTrash("/sd/a.py", stop.get_token()); });
    REQUIRE(eventually([&] { return s.hub->transfersHeld() == 1; }));
    stop.request_stop();
    CHECK(errors::isCancelled(moved.get().error()));
    CHECK(s.hub->file("/sd/a.py") == "x");

    // The hub hears of it only when it has done the work: then there is an item, and its id
    // must not get lost.
    s.hub->setFaults({.holdTransfers = true, .holdAborts = true});
    std::stop_source late;
    auto done = std::async(std::launch::async, [&] { return s.client.moveToTrash("/sd/a.py", late.get_token()); });
    REQUIRE(eventually([&] { return s.hub->transfersHeld() == 1; }));
    late.request_stop();
    REQUIRE(eventually([&] { return s.frames(Kind::Abort).size() == 2; }));
    s.hub->letTransfers(1);
    const base::Result<std::string> id = done.get();
    REQUIRE(id);
    CHECK(s.hub->trash().front().id == *id);
}

TEST_CASE("Files that a program has open")
{
    Setup s({.files = {{"/sd/sub/log.txt", "x"}, {"/sd/b.txt", "y"}}});
    s.connect();
    s.hub->setOpenFiles({"/sd/sub/log.txt"});
    CHECK(s.client.remove("/sd/sub/log.txt").error().key == errors::kFileInUse);
    CHECK(s.client.move("/sd/sub", "/sd/other").error().key == errors::kFileInUse);
    CHECK(s.client.copy("/sd/b.txt", "/sd/sub/log.txt").error().key == errors::kFileInUse);
    CHECK(s.client.moveToTrash("/sd/sub").error().key == errors::kFileInUse);
    s.hub->setOpenFiles({});
    CHECK(s.client.moveToTrash("/sd/sub"));
}

TEST_CASE("A folder that does not fit into one answer")
{
    for (const int minor : {7, 8})
    {
        CAPTURE(minor);
        MockHub::Options options{.version = {1, minor, 0}};
        for (int i = 0; i < 120; ++i)
            options.files[fmt::format("/sd/a file with a long name {:03}.txt", i)] = "";
        Setup s(std::move(options));
        s.connect();
        const std::vector<DirEntry> entries = s.client.listFolder("/sd").value();
        // Older firmware cuts the list without a word.
        CHECK(entries.size() == (minor < 8 ? 62 : 120));
        CHECK(entries.back().name == fmt::format("a file with a long name {:03}.txt", entries.size() - 1));
    }
}

TEST_CASE("Folders are removed with old and new firmware")
{
    for (const int patch : {0, 1})
    {
        CAPTURE(patch);
        Setup s({.version = {1, 7, patch}, .files = {{"/sd/Ár \"víz\"/x", ""}}});
        s.connect();
        const std::string folder = "/sd/Ár \"víz\"";
        CHECK_FALSE(s.client.remove(folder)); // not empty
        REQUIRE(s.client.remove(folder + "/x"));
        REQUIRE(s.client.remove(folder));
        CHECK(s.client.listFolder("/sd")->empty());
        CHECK(s.frames(Kind::Exec).size() == (patch == 0 ? 2 : 0));
    }
}

TEST_CASE("Old data from a USB-serial converter is ignored")
{
    Setup s({.files = {{"/sd/a.py", "print(\"new\")"}}});
    Bytes old = makeFrame(Kind::Stdout, kUnsolicited, 0, asBytes("old\n"));
    append(old, makeFrame(Kind::ProgStart, kUnsolicited, 0, asBytes("/old.py")));
    append(old, asBytes("\x02 half a frame"));
    s.hub->setFaults({.replayed = old});
    s.connect();
    CHECK(s.recorder.events().empty());
    CHECK_FALSE(s.client.isProgramRunning());
    REQUIRE(s.client.run("/sd/a.py"));
    CHECK(eventually([&] { return s.recorder.events() == std::vector<std::string>{"start /sd/a.py", "end"}; }));
    CHECK(s.recorder.read([](const Recorder& r) { return r.output; }) == "new\n");
}

TEST_CASE("Old data does not hide that nobody answers")
{
    Setup s;
    s.client.setTimeout(50ms);
    s.hub->setFaults({.silent = true, .replayed = makeFrame(Kind::Stdout, kUnsolicited, 0, asBytes("old\n"))});
    CHECK(s.client.connect().error().key == errors::kNoHello);
}

TEST_CASE("Files of many pieces arrive complete")
{
    const std::string content = repeated(20'000);
    Setup s;
    s.connect();
    for (const bool fast : {true, false})
    {
        CAPTURE(fast);
        s.hub->setFaults({.maxPayload = fast ? std::size_t{182} : std::size_t{20}});
        std::vector<std::size_t> steps;
        REQUIRE(s.client.writeFile("/sd/big", asBytes(content), {}, [&](std::size_t done, std::size_t total) {
            CHECK(total == content.size());
            steps.push_back(done);
        }));
        CHECK(s.hub->file("/sd/big") == content);
        CHECK(std::ranges::is_sorted(steps));
        CHECK(steps.back() == content.size());

        steps.clear();
        CHECK(text(s.client.readFile("/sd/big", {}, [&](std::size_t done, std::size_t) { steps.push_back(done); })) ==
              content);
        CHECK(std::ranges::is_sorted(steps));
        CHECK(steps.back() == content.size());
    }
}

TEST_CASE("Fast uploads: one whole frame per write, and it fits")
{
    Setup s;
    s.connect();
    const std::string content = repeated(20'000);
    REQUIRE(s.client.writeFile("/sd/big", asBytes(content)));
    const std::vector<std::size_t> writes = s.hub->fastWrites();
    const std::size_t chunk = 182 - kDataFrameOverhead;
    CHECK(writes.size() == (content.size() + chunk - 1) / chunk);
    CHECK(std::ranges::max(writes) == 182);
    const std::vector<Frame> data = s.frames(Kind::Data);
    CHECK(readBig32(data[1].payload, 0) == chunk);
    CHECK(data[0].sequence == s.frames(Kind::Upload)[0].sequence);
}

TEST_CASE("At most 4 KiB are on their way without a progress report")
{
    Setup s;
    s.connect();
    s.client.setTimeout(100ms);
    s.hub->setFaults({.silent = true, .maxPayload = 20});
    // The hub accepts, but then says nothing more.
    std::jthread ack([&] {
        REQUIRE(eventually([&] { return !s.frames(Kind::Upload).empty(); }));
        s.hub->emit(makeFrame(Kind::Ack, s.frames(Kind::Upload)[0].sequence, 0));
    });
    const base::Result<> written = s.client.writeFile("/sd/big", asBytes(repeated(64 * 1024)));
    REQUIRE_FALSE(written);
    CHECK(written.error().key == errors::kNoAnswer);
    CHECK(s.frames(Kind::Data).size() == kUploadWindow / kUploadChunk);
    CHECK(eventually([&] { return s.frames(Kind::Abort).size() == 1; })); // the hub is told
}

TEST_CASE("Uploads fall back to acknowledged writes when fast ones get lost")
{
    Setup s;
    s.connect();
    s.client.setTimeout(100ms);
    s.hub->setFaults({.loseFastWrites = true});
    const std::string content = repeated(9000);
    REQUIRE(s.client.writeFile("/sd/big", asBytes(content)));
    CHECK(s.hub->file("/sd/big") == content);
    // The link has learned it.
    const std::size_t before = s.hub->fastWrites().size();
    REQUIRE(s.client.writeFile("/sd/big2", asBytes(content)));
    CHECK(s.hub->fastWrites().size() == before);
}

TEST_CASE("Pieces of a file in any order, twice, or missing")
{
    Setup s;
    s.connect();
    s.client.setTimeout(300ms);
    s.hub->setFaults({.silent = true});
    const auto piece = [](std::uint32_t offset, std::string_view data) {
        Bytes payload;
        appendBig(payload, offset, 4);
        append(payload, asBytes(data));
        return payload;
    };
    const auto answer = [&](std::size_t before, const std::vector<Bytes>& pieces) {
        REQUIRE(eventually([&] { return s.frames(Kind::Read).size() > before; }));
        const std::uint8_t sequence = s.frames(Kind::Read).back().sequence;
        Bytes size;
        appendBig(size, 6, 4);
        s.hub->emit(makeFrame(Kind::Ack, sequence, 0, size));
        for (const Bytes& payload : pieces)
            s.hub->emit(makeFrame(Kind::Data, sequence, 0, payload));
        s.hub->emit(makeFrame(Kind::Ok, sequence, 0));
    };
    const auto read = [&](const std::vector<Bytes>& pieces, const std::vector<Bytes>& secondTime = {}) {
        const std::size_t before = s.frames(Kind::Read).size();
        std::future<base::Result<Bytes>> result =
            std::async(std::launch::async, [&] { return s.client.readFile("/sd/x"); });
        answer(before, pieces);
        if (!secondTime.empty())
            answer(before + 1, secondTime);
        return result.get();
    };
    CHECK(text(read({piece(3, "def"), piece(0, "abc")})) == "abcdef");
    CHECK(text(read({piece(0, "abc")}, {piece(0, "abc"), piece(3, "def")})) == "abcdef"); // the second try
    const base::Result<Bytes> twice = read({piece(0, "abc"), piece(0, "abc")}, {piece(3, "def")});
    REQUIRE_FALSE(twice);
    CHECK(twice.error().key == errors::kIncomplete);
    CHECK(twice.error().detail == "3 of 6 bytes");
    CHECK(read({piece(4, "abc")}).error().key == errors::kBadAnswer);
}

TEST_CASE("Answers find their request, whatever the order")
{
    Setup s;
    s.connect();
    s.hub->setFaults({.silent = true});
    auto first = std::async(std::launch::async, [&] { return s.client.evaluate("a"); });
    REQUIRE(eventually([&] { return s.frames(Kind::Exec).size() == 1; }));
    auto second = std::async(std::launch::async, [&] { return s.client.evaluate("b"); });
    REQUIRE(eventually([&] { return s.frames(Kind::Exec).size() == 2; }));
    const std::vector<Frame> requests = s.frames(Kind::Exec);
    s.hub->emit(makeFrame(Kind::Ok, requests[1].sequence, 0, asBytes("B")));
    s.hub->emit(makeFrame(Kind::Ok, requests[0].sequence, 0, asBytes("A")));
    CHECK(first.get() == "A");
    CHECK(second.get() == "B");
}

TEST_CASE("Request numbers wrap around and leave out the hub's own")
{
    Setup s;
    s.connect();
    for (int i = 0; i < 600; ++i)
        REQUIRE(s.client.ping());
    for (const Frame& frame : s.frames(Kind::Ping))
        REQUIRE(frame.sequence != kUnsolicited);
}

TEST_CASE("No answer, or a broken link")
{
    Setup s;
    s.connect();
    s.client.setTimeout(50ms);
    s.hub->setFaults({.silent = true});
    CHECK(s.client.ping().error().key == errors::kNoAnswer);
    auto waiting = std::async(std::launch::async, [&] { return s.client.execute("x"); });
    REQUIRE(eventually([&] { return !s.frames(Kind::Exec).empty(); }));
    s.hub->breakLink();
    CHECK(waiting.get().error().key == errors::kLost);
    CHECK(eventually([&] { return s.recorder.events() == std::vector<std::string>{"lost"}; }));
    CHECK(s.client.ping().error().key == errors::kLost);
}

TEST_CASE("The link breaks in the middle of everything")
{
    const std::string content = repeated(50'000);
    MockHub* connected = nullptr;
    const std::function<bool(HubClient&)> operations[] = {
        [&](HubClient& client) {
            return client
                .writeFile("/sd/b", asBytes(content), {}, [&](std::size_t, std::size_t) { connected->breakLink(); })
                .has_value();
        },
        [&](HubClient& client) { return client.readFile("/sd/a").has_value(); },
        [&](HubClient& client) { return client.copy("/sd/a", "/sd/c").has_value(); },
        [&](HubClient& client) { return client.listFolder("/sd").has_value(); },
        [&](HubClient& client) { return client.run("/sd/p.py").has_value(); },
        [&](HubClient& client) { return client.execute("print(\"x\")").has_value(); },
        [&](HubClient& client) { return client.watchLive(true).has_value(); },
        [&](HubClient& client) { return client.stopProgram().has_value(); },
    };
    for (std::size_t i = 0; i < std::size(operations); ++i)
    {
        CAPTURE(i);
        Setup s({.files = {{"/sd/a", content}, {"/sd/p.py", "while True"}}});
        s.connect();
        connected = s.hub.get();
        if (i > 0)
            s.hub->setFaults({.breakAfter = i == 1 ? std::size_t{2000} : std::size_t{1}});
        CHECK_FALSE(operations[i](s.client));
        CHECK(eventually([&] { return !s.recorder.events().empty() && s.recorder.events().back() == "lost"; }));
        // The hub may come back.
        s.hub->setFaults({});
        Recorder recorder;
        HubClient again(std::make_unique<MockTransport>(s.hub), recorder);
        CHECK(again.connect());
        CHECK(text(again.readFile("/sd/a")) == content);
    }
}

TEST_CASE("Damaged bytes do not confuse the client for long")
{
    Setup s({.files = {{"/sd/a", repeated(3000)}}});
    s.connect();
    s.client.setTimeout(50ms);
    s.hub->setFaults({.corruptEvery = 97});
    for (int i = 0; i < 30; ++i)
        (void)s.client.readFile("/sd/a");
    s.hub->setFaults({});
    CHECK(eventually([&] { return s.client.ping().has_value(); }, 10s));
    CHECK(text(s.client.readFile("/sd/a")) == repeated(3000));
}

// ── One transfer at a time ───────────────────────────────────────────────────────────────

TEST_CASE("Transfers wait for each other")
{
    const std::string a = repeated(20'000);
    const std::string b = repeated(15'000);
    Setup s({.files = {{"/sd/a", a}, {"/sd/b", b}}});
    s.connect();
    auto readA = std::async(std::launch::async, [&] { return text(s.client.readFile("/sd/a")); });
    auto readB = std::async(std::launch::async, [&] { return text(s.client.readFile("/sd/b")); });
    auto write = std::async(std::launch::async, [&] { return s.client.writeFile("/sd/w", asBytes(a)).has_value(); });
    auto copy = std::async(std::launch::async, [&] { return s.client.copy("/sd/a", "/sd/c").has_value(); });
    CHECK(readA.get() == a);
    CHECK(readB.get() == b);
    CHECK(write.get());
    CHECK(copy.get());
    CHECK(s.hub->file("/sd/w") == a);
}

TEST_CASE("A cancelled download ends when the hub has confirmed it")
{
    Setup s({.files = {{"/sd/a", repeated(5000)}, {"/sd/b", "b"}}});
    s.connect();
    s.hub->setFaults({.holdTransfers = true, .holdAborts = true});
    std::stop_source stop;
    std::atomic<int> steps = 0;
    auto reading = std::async(std::launch::async, [&] {
        return s.client.readFile("/sd/a", stop.get_token(), [&](std::size_t, std::size_t) { ++steps; });
    });
    s.hub->letTransfers(1);
    REQUIRE(eventually([&] { return steps == 2; })); // the size, and one piece
    stop.request_stop();
    REQUIRE(eventually([&] { return !s.frames(Kind::Abort).empty(); }));
    CHECK(s.frames(Kind::Abort)[0].payload == Bytes{s.frames(Kind::Read)[0].sequence});
    s.hub->letTransfers(1); // still on its way
    CHECK(reading.wait_for(50ms) == std::future_status::timeout);
    CHECK(steps == 2);
    s.hub->setFaults({});
    const base::Result<Bytes> result = reading.get();
    REQUIRE_FALSE(result);
    CHECK(errors::isCancelled(result.error()));
    CHECK(text(s.client.readFile("/sd/b")) == "b");
}

TEST_CASE("A cancelled upload leaves no file")
{
    Setup s;
    s.connect();
    std::stop_source stop;
    const base::Result<> result = s.client.writeFile("/sd/big", asBytes(repeated(64 * 1024)), stop.get_token(),
                                                     [&](std::size_t, std::size_t) { stop.request_stop(); });
    REQUIRE_FALSE(result);
    CHECK(errors::isCancelled(result.error()));
    CHECK_FALSE(s.hub->file("/sd/big"));
    CHECK(s.hub->transfersHeld() == 0);
    CHECK(s.client.writeFile("/sd/small", asBytes("x")));
}

TEST_CASE("Too late to cancel is cancelled all the same")
{
    Setup s({.files = {{"/sd/a", "hi"}}});
    s.connect();
    s.hub->setFaults({.holdTransfers = true, .holdAborts = true});
    std::stop_source stop;
    auto reading = std::async(std::launch::async, [&] { return s.client.readFile("/sd/a", stop.get_token()); });
    REQUIRE(eventually([&] { return s.hub->transfersHeld() == 1; }));
    stop.request_stop();
    REQUIRE(eventually([&] { return !s.frames(Kind::Abort).empty(); }));
    s.hub->letTransfers(10); // finished before the hub hears of it
    const base::Result<Bytes> result = reading.get();
    REQUIRE_FALSE(result);
    CHECK(errors::isCancelled(result.error()));
    s.hub->setFaults({});
    CHECK(s.client.ping());
}

TEST_CASE("A transfer cancelled while it waits is never started")
{
    Setup s({.files = {{"/sd/a", repeated(3000)}}});
    s.connect();
    s.hub->setFaults({.holdTransfers = true});
    auto first = std::async(std::launch::async, [&] { return s.client.readFile("/sd/a"); });
    REQUIRE(eventually([&] { return s.hub->transfersHeld() == 1; }));
    std::stop_source stop;
    auto second = std::async(std::launch::async, [&] { return s.client.readFile("/sd/a", stop.get_token()); });
    stop.request_stop();
    CHECK(errors::isCancelled(second.get().error()));
    CHECK(s.frames(Kind::Read).size() == 1);
    s.hub->setFaults({});
    CHECK(text(first.get()) == repeated(3000));
}

TEST_CASE("Closing ends a transfer and tells the hub")
{
    Setup s({.files = {{"/sd/a", repeated(3000)}}});
    s.connect();
    s.hub->setFaults({.holdTransfers = true});
    auto reading = std::async(std::launch::async, [&] { return s.client.readFile("/sd/a"); });
    REQUIRE(eventually([&] { return s.hub->transfersHeld() == 1; }));
    s.client.close();
    CHECK_FALSE(reading.get());
    CHECK(s.frames(Kind::Abort).size() == 1);
}

// ── Programs ─────────────────────────────────────────────────────────────────────────────

TEST_CASE("A program runs, prints and ends")
{
    Setup s({.files = {{"/sd/a.py", "print(\"hello\")"}}});
    s.connect();
    REQUIRE(s.client.run("/sd/a.py"));
    CHECK(eventually([&] { return s.recorder.events() == std::vector<std::string>{"start /sd/a.py", "end"}; }));
    CHECK(s.recorder.read([](const Recorder& r) { return r.output; }) == "hello\n");
    CHECK_FALSE(s.client.isProgramRunning());
    CHECK(s.client.run("/sd/none.py").error().key == errors::kHub);
}

TEST_CASE("Stopping a program")
{
    Setup s({.files = {{"/sd/a.py", "while True: pass"}}});
    s.connect();
    REQUIRE(s.client.run("/sd/a.py"));
    CHECK(s.client.isProgramRunning());
    REQUIRE(s.client.stopProgram());
    CHECK_FALSE(s.client.isProgramRunning());
    REQUIRE(s.client.ping());
    // The hub reports the end too, but the listener hears of it once.
    CHECK(s.recorder.events() == std::vector<std::string>{"start /sd/a.py", "end"});

    REQUIRE(s.client.run("/sd/a.py"));
    REQUIRE(s.client.stopProgramNow());
    CHECK(eventually([&] { return !s.client.isProgramRunning(); }));
}

TEST_CASE("A program that fails, and one that runs already")
{
    Setup s({.files = {{"/sd/a.py", "while True: pass"}}});
    s.connect();
    REQUIRE(s.client.run("/sd/a.py"));
    s.hub->programEnds(false, "TypeError: boom");
    CHECK(eventually([&] { return s.recorder.events().back() == "failed TypeError: boom"; }));
    s.hub->emitOutput("Traceback\n", true);
    CHECK(eventually([&] { return s.recorder.read([](const Recorder& r) { return r.error; }) == "Traceback\n"; }));

    REQUIRE(s.client.run("/sd/a.py"));
    s.client.close(); // leaves it running
    CHECK(s.hub->isRunning());
    Recorder recorder;
    HubClient again(std::make_unique<MockTransport>(s.hub), recorder);
    REQUIRE(again.connect());
    CHECK(again.isProgramRunning());
    CHECK(recorder.events() == std::vector<std::string>{"start /sd/a.py"});
    again.close({.stopProgram = true});
    CHECK_FALSE(s.hub->isRunning());
}

TEST_CASE("Python in the console")
{
    Setup s;
    s.connect();
    REQUIRE(s.client.execute("print(\"x\")"));
    CHECK(eventually([&] { return s.recorder.read([](const Recorder& r) { return r.output; }) == "x\n"; }));
    s.hub->evaluate = [](const std::string& expression) -> std::string {
        if (expression == "1/0")
            throw std::runtime_error("ZeroDivisionError: divide by zero");
        return "<" + expression + ">";
    };
    CHECK(s.client.evaluate("a+b") == "<a+b>");
    CHECK(s.client.evaluate("1/0").error().values.front().second == "ZeroDivisionError: divide by zero");

    // Takes as long as it takes, but can be given up.
    s.client.setTimeout(20ms);
    s.hub->setFaults({.silent = true});
    std::stop_source stop;
    auto running = std::async(std::launch::async, [&] { return s.client.execute("sleep", stop.get_token()); });
    CHECK(running.wait_for(100ms) == std::future_status::timeout);
    stop.request_stop();
    CHECK(errors::isCancelled(running.get().error()));
}

TEST_CASE("The hub restarts while the link stays")
{
    Setup s({.files = {{"/sd/a.py", "while True: pass"}}});
    s.connect();
    REQUIRE(s.client.run("/sd/a.py"));
    s.hub->restart();
    CHECK(eventually([&] { return s.recorder.events() == std::vector<std::string>{"start /sd/a.py", "restart"}; }));
}

// ── Live state, names, echo ──────────────────────────────────────────────────────────────

TEST_CASE("Live state")
{
    Setup s;
    s.connect();
    REQUIRE(s.client.watchLive(true));
    const auto count = [&] { return s.recorder.read([](const Recorder& r) { return r.live.size(); }); };
    REQUIRE(eventually([&] { return count() == 1; }));
    CHECK(s.recorder.read([](const Recorder& r) { return r.live[0].battery->percent; }) == 80);
    s.hub->emitLive({.buttons = LiveFrame::Buttons{2, 2}});
    REQUIRE(eventually([&] { return count() == 2; }));
    s.client.close();
    CHECK_FALSE(s.hub->isWatched());
    CHECK(s.frames(Kind::Live).back().payload == Bytes{0}); // told, not just cut off
}

TEST_CASE("Live sessions")
{
    Setup s;
    s.connect();
    REQUIRE(s.client.beginSession("/sd/x/main.py"));
    CHECK(s.hub->session() == "/sd/x/main.py");
    CHECK(s.client.beginSession("other").error().values.front().second == "busy");
    REQUIRE(s.client.endSession(false, "ValueError"));
    CHECK(eventually([&] {
        return s.recorder.events() == std::vector<std::string>{"start /sd/x/main.py", "failed /sd/x/main.py"};
    }));
}

TEST_CASE("Hardware commands and what a version does not have")
{
    Setup s({.version = {1, 6, 0}});
    s.connect();
    CHECK(decodeBattery(s.client.command(encodeCommand(Command::HubGetBattery)).value())->percent == 80);
    const std::size_t before = s.hub->received().size();
    const base::Result<Bytes> unsupported = s.client.command(encodeCommand(Command::GpioWrite, {2, 1}));
    REQUIRE_FALSE(unsupported);
    CHECK(unsupported.error().values.front().second == "GPIO_WRITE");
    CHECK(s.hub->received().size() == before); // not even asked
    CHECK(s.client.command(Bytes{0x77}).error().key == errors::kHub);
}

TEST_CASE("Copies of the Bluetooth traffic never reach a request")
{
    Setup s;
    s.connect();
    CHECK(s.client.setBleEcho(true) == true);
    CHECK(s.hub->echoesBle());
    s.client.setTimeout(100ms);
    s.hub->setFaults({.silent = true});
    auto ping = std::async(std::launch::async, [&] { return s.client.ping(); });
    const std::size_t before = s.frames(Kind::Ping).size();
    REQUIRE(eventually([&] { return s.frames(Kind::Ping).size() >= before; }));
    s.hub->emit(makeFrame(Kind::Ok, s.frames(Kind::Ping).back().sequence, flags::kEcho));
    s.hub->emit(makeFrame(Kind::Stdout, kUnsolicited, flags::kEcho, asBytes("hi\n")));
    CHECK_FALSE(ping.get());
    CHECK(s.recorder.read([](const Recorder& r) { return r.output; }).empty());
    CHECK(s.recorder.events().back() == "[BLE hub→host] STDOUT seq=ff \"hi\\n\"");
    s.hub->setFaults({});
    CHECK(s.client.setBleEcho(false) == false);
}

// ── Remote controller ────────────────────────────────────────────────────────────────────

TEST_CASE("Controls reach the hub")
{
    Setup s;
    s.connect();
    REQUIRE(s.client.remoteDefine(
        {{0, RemoteType::Int, "speed"}, {1, RemoteType::Bool, "light"}, {2, RemoteType::Text, "msg"}}));
    REQUIRE(s.client.remoteSet({{0, std::int32_t{-40}}, {1, true}, {2, std::string("hé")}}));
    const auto slots = s.hub->remoteSlots();
    CHECK(slots.at(0).value == RemoteValue(std::int32_t{-40}));
    CHECK(slots.at(1).value == RemoteValue(true));
    CHECK(slots.at(2).value == RemoteValue(std::string("hé")));
    CHECK(s.client.remoteSet({{9, true}}).error().values.front().second == "REMOTE: unknown id 9");
    CHECK_FALSE(s.client.remoteDefine({{3, RemoteType::Int, ""}}));
    REQUIRE(s.client.remoteClear({1}));
    CHECK_FALSE(s.hub->remoteSlots().contains(1));
    REQUIRE(s.client.remoteClear());
    CHECK(s.hub->remoteSlots().empty());
}

TEST_CASE("Values that change all the time are sent without waiting")
{
    Setup s;
    s.connect();
    REQUIRE(s.client.remoteDefine({{0, RemoteType::Int, "speed"}, {1, RemoteType::Text, "msg"}}));
    REQUIRE(s.client.remoteStream({{0, std::int32_t{7}}}));
    // Too long for one write without acknowledgement.
    REQUIRE(s.client.remoteStream({{1, std::string(200, 'x')}}));
    CHECK(s.hub->fastWrites().size() == 1);
    CHECK(s.hub->remoteSlots().at(0).value == RemoteValue(std::int32_t{7}));
    CHECK(s.hub->remoteSlots().at(1).value == RemoteValue(std::string(200, 'x')));
    CHECK(s.frames(Kind::Remote).back().flags == flags::kNoAck);
    // One that was overtaken is dropped.
    const std::uint8_t last = s.frames(Kind::Remote).back().sequence;
    const Bytes late = packRemote(RemoteOp::Set, {encodeRemoteEntry({0, std::int32_t{50}})})[0];
    s.hub->hostWrites(makeFrame(Kind::Remote, static_cast<std::uint8_t>(last - 1), flags::kNoAck, late), false);
    CHECK(s.hub->remoteSlots().at(0).value == RemoteValue(std::int32_t{7}));
}

TEST_CASE("Messages of the program, and controls it changes")
{
    Setup s;
    s.connect();
    REQUIRE(s.client.remoteDefine({{0, RemoteType::Int, "speed"}, {1, RemoteType::Text, "msg"}}));
    const auto events = [&] { return s.recorder.read([](const Recorder& r) { return r.remote; }); };
    const std::size_t before = events().size(); // connecting clears all messages
    CHECK(s.hub->programCreates(5, "level", RemoteType::Float));
    CHECK_FALSE(s.hub->programCreates(6, "speed", RemoteType::Int)); // a control has this name
    CHECK(s.hub->programSends(0, std::int32_t{42}));
    CHECK(s.hub->programSends(5, 1.5f));
    REQUIRE(s.client.remoteClear({1}));
    s.hub->programEnds();
    CHECK(s.hub->programSends(0, std::int32_t{-3})); // controls outlive the program
    CHECK_FALSE(s.hub->programSends(5, 1.0f));
    REQUIRE(eventually([&] { return events().size() == before + 5; }));
    const std::vector<RemoteEvent> all = events();
    CHECK(all[before] == RemoteEvent(RemoteDefined{{{5, RemoteType::Float, "level"}}}));
    CHECK(all[before + 1] == RemoteEvent(RemoteChanged{{{0, std::int32_t{42}}}}));
    CHECK(all[before + 2] == RemoteEvent(RemoteChanged{{{5, 1.5f}}}));
    CHECK(all[before + 3] == RemoteEvent(RemoteCleared{}));
    CHECK(all[before + 4] == RemoteEvent(RemoteChanged{{{0, std::int32_t{-3}}}}));
}
