#include "Context.h"

#include "base/Log.h"
#include "base/Strings.h"
#include "device/ErrorKeys.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <thread>

namespace b2op::hwtest
{

using namespace std::chrono_literals;
namespace errors = device::errors;

namespace
{

/// Printed by python() at the end, to know that all output has arrived.
constexpr char kEndMark = '\x1E';
/// The hub has 2 KiB for a frame.
constexpr std::size_t kMaxCode = 1900;

/// A Python error without the traceback before it.
std::string lastLine(std::string_view text)
{
    const std::vector<std::string_view> lines = base::splitLines(base::trim(text));
    return lines.empty() ? std::string() : std::string(lines.back());
}

} // namespace

// ── Before and after ─────────────────────────────────────────────────────────────────────

base::Result<> Context::begin(device::HubClient& client, std::stop_token stop)
{
    m_client = &client;
    m_stop = std::move(stop);
    const device::Hello& hello = client.hello();
    m_board = device::boardProfile(hello.boardName, hello.caps.value_or(device::BoardCaps{}));
    m_folder = m_board.has("sd") ? "/sd/b2op-test" : "/b2op-test";
    wanted = HardwareTests::Next::Finished;
    {
        const std::lock_guard lock(m_mutex);
        m_restarted = m_lost = false;
    }
    // Right after connecting, the hub still tells whether a program runs.
    std::this_thread::sleep_for(300ms);
    const bool first = !m_before;
    if (first)
        m_before = client.isProgramRunning() ? client.program() : "";
    m_wasWatching = client.isWatching();
    m_wasEchoing = client.isEchoing();
    // The others should hear that the program ends.
    if (client.isProgramRunning())
    {
        if (base::Result<> stopped = client.stopProgram(); !stopped)
            return stopped;
    }
    client.setGuest(this);
    if (m_stop.stop_requested())
        return {};
    try
    {
        settle();
        if (first)
            removeFolder(m_folder); // from an earlier time, when the connection broke
        base::Result<> made = client.makeFolder(m_folder);
        if (!made && made.error().key == errors::kHub && m_board.has("sd"))
        {
            // Without a card, most of the tests work just as well.
            m_folder = "/b2op-test";
            if (first)
                removeFolder(m_folder);
            made = client.makeFolder(m_folder);
        }
        need(std::move(made));
    }
    catch (const Failure& failure)
    {
        return base::fail(failure.error);
    }
    return {};
}

void Context::end()
{
    if (!m_client)
        return;
    if (!isLost())
    {
        // Also after a stop request: this does not take long.
        m_stop = {};
        try
        {
            stopRunning();
            settle();
            removeFolder(m_folder);
        }
        catch (const Failure& failure)
        {
            base::log::warning("The hardware tests could not clean up: {}", failure.error.detail);
        }
        if (m_client->isWatching() != m_wasWatching)
            (void)m_client->watchLive(m_wasWatching);
        if (m_client->isEchoing() != m_wasEchoing)
            (void)m_client->setBleEcho(m_wasEchoing);
    }
    device::HubClient& client = *m_client;
    pause();
    if (m_before && !m_before->empty() && !client.isProgramRunning())
        (void)client.run(*m_before);
}

void Context::pause()
{
    if (m_client)
        m_client->setGuest(nullptr);
    m_client = nullptr;
}

base::Result<> Context::tidy()
{
    forgetEvents();
    (void)takeOutput();
    if (isLost())
        return {};
    try
    {
        stopRunning();
        settle();
    }
    catch (const Failure& failure)
    {
        return base::fail(failure.error);
    }
    forgetEvents();
    return {};
}

void Context::stopRunning()
{
    if (m_client->isProgramRunning())
        need(m_client->stopProgram());
}

void Context::settle()
{
    if (isSimulated())
        return;
    const Clock::time_point end = Clock::now() + 5s;
    while (true)
    {
        const base::Result<> done = execute("pass", 3s);
        if (done)
            return;
        const std::string& detail = done.error().detail;
        const bool busy = detail.contains("program running") || detail.contains("busy");
        // A stop request that came too late for the program ends this instead.
        const bool interrupted = detail.contains("KeyboardInterrupt") || detail.contains("SystemExit");
        if ((!busy && !interrupted) || Clock::now() > end)
            give(done.error());
        std::this_thread::sleep_for(30ms);
    }
}

void Context::removeFolder(const std::string& path)
{
    if (!isSimulated())
    {
        // By the hub itself: that is faster, and a board with little memory cannot list a folder
        // with many files.
        try
        {
            python(fmt::format("import os\n"
                               "def r(p):\n"
                               " for e in os.ilistdir(p):\n"
                               "  q=p+'/'+e[0]\n"
                               "  if e[1]==0x4000: r(q)\n"
                               "  else: os.remove(q)\n"
                               " os.rmdir(p)\n"
                               "try: os.stat('{0}')\n"
                               "except OSError: pass\n"
                               "else: r('{0}')\n",
                               path),
                   20s);
            return;
        }
        catch (const Failure& failure)
        {
            if (isLost() || failure.error.key != kUnexpected)
                throw;
            base::log::info("The hub's Python cannot delete {}: {}", path, failure.error.detail);
        }
    }
    const base::Result<std::vector<device::DirEntry>> entries = m_client->listFolder(path);
    if (!entries)
        return; // not there
    for (const device::DirEntry& entry : *entries)
    {
        const std::string inside = path + "/" + entry.name;
        if (entry.isFolder)
            removeFolder(inside);
        else
            need(m_client->remove(inside));
    }
    need(m_client->remove(path));
}

bool Context::isLost() const
{
    const std::lock_guard lock(m_mutex);
    return m_lost;
}

bool Context::answersWithin(std::chrono::milliseconds limit)
{
    for (const Clock::time_point end = Clock::now() + limit; Clock::now() < end && !isLost();)
    {
        if (m_client->ping())
            return true;
    }
    return false;
}

bool Context::hasRestarted()
{
    {
        const std::lock_guard lock(m_mutex);
        if (!std::exchange(m_restarted, false))
            return false;
    }
    // HELLO comes before the hub is ready for everything.
    std::this_thread::sleep_for(1s);
    (void)answersWithin(10s);
    return true;
}

bool Context::isSimulated() const
{
    return m_client->transport().kind() == device::LinkKind::Simulated;
}

// ── Steps ────────────────────────────────────────────────────────────────────────────────

void Context::give(base::Error error) const
{
    const bool missing = error.key == errors::kUnsupported;
    throw Failure{std::move(error), missing};
}

void Context::failed(std::string_view traceback)
{
    const std::string error = lastLine(traceback);
    const bool memory =
        error.starts_with("MemoryError") || error.contains("can't create thread") || error.contains("Out of Memory");
    if (memory && isSmall())
        skip("noMemory");
    fail("{}", error);
}

bool Context::isSmall()
{
    if (!m_small)
    {
        settle();
        m_small = value("(lambda g:g.mem_free()+g.mem_alloc()<1000000)(__import__('gc'))") == "True";
    }
    return *m_small;
}

void Context::skip(std::string_view reason, Values values)
{
    throw Failure{{"desktop.hwTests.skip." + std::string(reason), std::string(reason), std::move(values)}, true};
}

void Context::sleep(std::chrono::milliseconds time)
{
    (void)waitFor([] { return false; }, time);
}

bool Context::waitFor(const std::function<bool()>& condition, std::chrono::milliseconds limit)
{
    const Clock::time_point end = Clock::now() + limit;
    while (!condition())
    {
        if (m_stop.stop_requested())
            give({errors::kCancelled, "Cancelled", {}});
        if (isLost())
            give({errors::kLost, "The link is closed", {}});
        if (Clock::now() >= end)
            return false;
        std::this_thread::sleep_for(5ms);
    }
    return true;
}

base::Result<> Context::execute(std::string_view code, std::chrono::milliseconds limit)
{
    std::stop_source ending;
    const std::stop_callback alsoStop(m_stop, [&] { ending.request_stop(); });
    std::atomic<bool> late = false;
    base::Result<> done;
    {
        // The client waits as long as it takes. A hub that hangs must not hold up the tests.
        const std::jthread alarm([&](const std::stop_token& finished) {
            std::mutex mutex;
            std::condition_variable_any condition;
            std::unique_lock lock(mutex);
            condition.wait_for(lock, finished, limit, [] { return false; });
            if (!finished.stop_requested())
            {
                late = true;
                ending.request_stop();
            }
        });
        done = m_client->execute(code, ending.get_token());
    }
    if (done || !errors::isCancelled(done.error()))
        return done;
    // The hub still works on it.
    (void)m_client->stopProgramNow();
    if (late)
        return base::fail(errors::kNoAnswer, fmt::format("No answer within {} s", limit.count() / 1000));
    return done;
}

std::string Context::python(std::string_view code, std::chrono::milliseconds limit)
{
    // The console takes one statement at a time. A JSON string is a Python string too.
    const std::string all = std::string(code) + "\nprint('" + kEndMark + "')\n";
    const std::string statement = "exec(" + nlohmann::json(all).dump() + ",{})";
    if (statement.size() > kMaxCode)
        fail("{} bytes of Python are too long for the hub", statement.size());
    (void)takeOutput();
    if (const base::Result<> done = execute(statement, limit); !done)
    {
        if (done.error().key == errors::kHub)
            failed(done.error().detail);
        give(done.error());
    }
    waitFor([&] { return output().contains(kEndMark); }, 2s);
    const std::string printed = takeOutput();
    check(printed.contains(kEndMark), "the output is incomplete: \"{}\"", printed);
    return std::string(base::trim(std::string_view(printed).substr(0, printed.find(kEndMark))));
}

std::string Context::value(std::string_view expression, std::chrono::milliseconds limit)
{
    if (!m_client->supports(device::Capability::ExecEval))
        return python(fmt::format("print(repr({}))", expression), limit);
    base::Result<std::string> result = m_client->evaluate(expression, m_stop);
    if (!result && result.error().key == errors::kHub)
        fail("{}: {}", expression, lastLine(result.error().detail));
    return need(std::move(result));
}

bool Context::has(std::string_view module, std::string_view name)
{
    return value(fmt::format("hasattr(__import__('{}'),'{}')", module, name)) == "True";
}

void Context::startProgram(std::string_view code)
{
    stopRunning();
    settle();
    const std::string file = path("test.py");
    need(m_client->writeFile(file, device::asBytes(code), m_stop));
    forgetEvents();
    (void)takeOutput();
    need(m_client->run(file));
}

std::string Context::waitForOutput(std::string_view text, std::chrono::milliseconds limit)
{
    waitFor([&] { return output().contains(text) || !ended().empty(); }, limit);
    std::string printed = output();
    if (!printed.contains(text))
    {
        const std::vector<Ending> endings = ended();
        if (!endings.empty() && !endings.back().ok)
            fail("the program ended: {}", lastLine(endings.back().message));
        fail("no \"{}\" in the output \"{}\"", text, lastLine(printed));
    }
    return printed;
}

Context::Ending Context::waitForEnd(std::chrono::milliseconds limit)
{
    if (!waitFor([&] { return !ended().empty(); }, limit))
        fail("the program did not end within {} s", limit.count() / 1000);
    return ended().back();
}

Context::Ending Context::runProgram(std::string_view code, std::chrono::milliseconds limit)
{
    startProgram(code);
    return waitForEnd(limit);
}

std::string Context::checkProgram(std::string_view code, std::chrono::milliseconds limit)
{
    const Ending ending = runProgram(code, limit);
    // Firmware sends the error as output too, and perhaps only there.
    if (!ending.ok)
        failed(ending.message.contains("Error") ? ending.message : ending.output);
    return std::string(base::trim(ending.output));
}

void Context::stopProgram()
{
    stopRunning();
    settle();
}

// ── The person at the hub ────────────────────────────────────────────────────────────────

namespace
{

base::Error sentence(std::string_view question, Values values)
{
    return {"desktop.hwTests.ask." + std::string(question), std::string(question), std::move(values)};
}

} // namespace

void Context::confirm(std::string_view question, Values values)
{
    const Answer answer =
        m_tests.ask(Question::Kind::YesNo, sentence(question, std::move(values)), [this] { return isLost(); }, m_stop);
    waitFor([] { return true; }, 0ms);
    if (answer == Answer::Skip)
        skip("byUser");
    if (answer == Answer::No)
        throw Failure{{"desktop.hwTests.problem.saidNo", std::string(question), {}}};
}

void Context::ready(std::string_view instruction, Values values)
{
    if (m_tests.ask(
            Question::Kind::Continue, sentence(instruction, std::move(values)), [this] { return isLost(); }, m_stop) ==
        Answer::Skip)
        skip("byUser");
}

void Context::waitForUser(std::string_view instruction, Values values, const std::function<bool()>& done)
{
    if (m_tests.ask(
            Question::Kind::Wait, sentence(instruction, std::move(values)), [&] { return isLost() || done(); },
            m_stop) == Answer::Skip)
        skip("byUser");
    if (isLost())
        give({errors::kLost, "The link is closed", {}});
}

// ── Reports of the hub ───────────────────────────────────────────────────────────────────

std::string Context::takeOutput()
{
    const std::lock_guard lock(m_mutex);
    return std::exchange(m_output, {});
}

std::string Context::output() const
{
    const std::lock_guard lock(m_mutex);
    return m_output;
}

device::LiveFrame Context::live() const
{
    const std::lock_guard lock(m_mutex);
    return m_live;
}

int Context::liveMessages() const
{
    const std::lock_guard lock(m_mutex);
    return m_liveMessages;
}

void Context::forgetLive()
{
    const std::lock_guard lock(m_mutex);
    m_live = {};
    m_liveMessages = 0;
}

std::vector<std::string> Context::started() const
{
    const std::lock_guard lock(m_mutex);
    return m_started;
}

std::vector<Context::Ending> Context::ended() const
{
    const std::lock_guard lock(m_mutex);
    return m_ended;
}

std::vector<device::RemoteEvent> Context::remoteEvents() const
{
    const std::lock_guard lock(m_mutex);
    return m_remote;
}

std::vector<device::NetEvent> Context::netEvents() const
{
    const std::lock_guard lock(m_mutex);
    return m_net;
}

void Context::forgetEvents()
{
    const std::lock_guard lock(m_mutex);
    m_started.clear();
    m_ended.clear();
    m_remote.clear();
    m_net.clear();
}

void Context::onOutput(device::OutputStream, std::string_view text)
{
    const std::lock_guard lock(m_mutex);
    for (const char c : text)
    {
        if (c != '\r')
            m_output += c;
    }
}

void Context::onProgramStart(const std::string& path)
{
    const std::lock_guard lock(m_mutex);
    m_started.push_back(path);
}

void Context::onProgramEnd(bool ok, const std::string& message)
{
    const std::lock_guard lock(m_mutex);
    m_ended.push_back({ok, message, m_output});
}

void Context::onRemote(const device::RemoteEvent& event)
{
    const std::lock_guard lock(m_mutex);
    m_remote.push_back(event);
}

void Context::onNet(const device::NetEvent& event)
{
    const std::lock_guard lock(m_mutex);
    m_net.push_back(event);
}

void Context::onLive(const device::LiveFrame& frame)
{
    const std::lock_guard lock(m_mutex);
    ++m_liveMessages;
    m_live.merge(frame);
}

void Context::onRestart()
{
    const std::lock_guard lock(m_mutex);
    m_restarted = true;
}

void Context::onLost()
{
    const std::lock_guard lock(m_mutex);
    m_lost = true;
}

} // namespace b2op::hwtest
