#include "lsp/Client.h"

#include "base/Log.h"
#include "base/Process.h"
#include "base/Strings.h"
#include "lsp/ErrorKeys.h"
#include "lsp/Framing.h"

#include <fmt/format.h>

#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

namespace b2op::lsp
{

using namespace std::chrono_literals;

// ── Pump: the thread that runs the program and moves its bytes ──────────────────────────────

struct Client::Pump
{
    base::MainQueue& queue;
    std::shared_ptr<bool> alive; // the Client; posted work checks it first
    Client* client;

    std::mutex mutex;
    std::condition_variable wake;
    std::deque<std::string> outgoing;
    bool activity = false;
    bool quit = false;
    /// Set by start(): the next program to run, after the delay.
    std::optional<std::pair<unsigned, std::chrono::milliseconds>> startRequest;
    /// The running program should end; wait this long for it before ending it by force.
    std::optional<std::chrono::milliseconds> endRequest;
    std::jthread thread;

    Pump(base::MainQueue& q, std::shared_ptr<bool> a, Client* c) : queue(q), alive(std::move(a)), client(c)
    {
        thread = std::jthread([this] { loop(); });
    }

    ~Pump()
    {
        {
            std::lock_guard lock(mutex);
            quit = true;
        }
        wake.notify_all();
        thread.join();
    }

    void request(unsigned generation, std::chrono::milliseconds delay)
    {
        {
            std::lock_guard lock(mutex);
            startRequest = {generation, delay};
            outgoing.clear();
        }
        wake.notify_all();
    }

    void end(std::chrono::milliseconds grace)
    {
        {
            std::lock_guard lock(mutex);
            endRequest = grace;
            startRequest.reset();
        }
        wake.notify_all();
    }

    void write(std::string bytes)
    {
        {
            std::lock_guard lock(mutex);
            outgoing.push_back(std::move(bytes));
        }
        wake.notify_all();
    }

    template <class F>
    void post(F function)
    {
        queue.post([weak = std::weak_ptr<bool>(alive), function = std::move(function)]() mutable {
            if (weak.lock())
                function();
        });
    }

    void loop()
    {
        while (true)
        {
            unsigned generation = 0;
            {
                std::unique_lock lock(mutex);
                wake.wait(lock, [&] { return quit || startRequest.has_value(); });
                if (quit)
                    return;
                const auto [g, delay] = *startRequest;
                generation = g;
                if (delay > 0ms)
                {
                    // Waits, unless a newer request or the end comes first.
                    if (wake.wait_for(lock, delay, [&] { return quit || !startRequest || startRequest->first != g; }))
                        continue;
                }
                startRequest.reset();
                endRequest.reset();
                outgoing.clear();
                activity = false;
            }
            run(generation);
        }
    }

    void run(unsigned generation)
    {
        Client& c = *client;
        base::ProcessOptions options;
        options.program = c.m_needs.command.program;
        options.arguments = c.m_needs.command.arguments;
        options.workingDirectory = c.m_needs.command.workingDirectory;
        options.onActivity = [this] {
            {
                std::lock_guard lock(mutex);
                activity = true;
            }
            wake.notify_all();
        };
        base::Result<base::Process> started = base::Process::start(std::move(options));
        if (!started)
        {
            post([this, generation, error = started.error()]() mutable { client->onEnded(generation, std::move(error)); });
            return;
        }
        base::Process& process = *started;
        post([this, generation] { client->onStarted(generation); });

        FrameReader reader;
        std::string errorLine;
        std::string errorTail;
        std::optional<std::chrono::steady_clock::time_point> forceEndAt;
        while (true)
        {
            std::deque<std::string> sending;
            bool ending = false;
            std::optional<std::chrono::milliseconds> grace;
            {
                std::unique_lock lock(mutex);
                wake.wait_for(lock, 200ms, [&] {
                    return quit || activity || !outgoing.empty() || endRequest.has_value() || startRequest.has_value();
                });
                activity = false;
                sending.swap(outgoing);
                if (quit || startRequest)
                    ending = true;
                if (endRequest && !forceEndAt)
                    grace = *endRequest;
            }
            for (const std::string& bytes : sending)
                process.write(bytes);
            if (grace)
            {
                // After the last messages ("shutdown", "exit"): it may end by itself first.
                forceEndAt = std::chrono::steady_clock::now() + *grace;
                process.closeInput();
            }

            reader.feed(process.take(base::Process::Stream::Output));
            for (std::string& body : reader.take())
            {
                base::Result<Json> message = base::parseJson(body);
                if (!message)
                {
                    base::log::warning("Language server: a message is not JSON: {}", body.substr(0, 200));
                    continue;
                }
                post([this, generation, message = std::move(*message)]() mutable {
                    client->onMessage(generation, std::move(message));
                });
            }
            for (const char ch : process.take(base::Process::Stream::Error))
            {
                if (ch != '\n')
                {
                    errorLine += ch;
                    continue;
                }
                if (!errorLine.empty() && errorLine.back() == '\r')
                    errorLine.pop_back();
                errorTail = errorTail.size() > 2000 ? errorTail.substr(errorTail.size() - 1000) : errorTail;
                errorTail += errorLine + "\n";
                post([this, line = std::move(errorLine)] {
                    if (client->m_needs.onLog)
                        client->m_needs.onLog(line);
                });
                errorLine.clear();
            }

            const std::optional<int> exit = process.exitCode();
            const bool outputDone = process.atEnd(base::Process::Stream::Output);
            const bool forced = forceEndAt && std::chrono::steady_clock::now() >= *forceEndAt;
            if ((exit && outputDone) || ending || forced)
            {
                if (!exit)
                    process.kill();
                base::Error error{errors::kServerEnded, fmt::format("exit code {}. {}", exit.value_or(-1), errorTail),
                                  {{"code", std::to_string(exit.value_or(-1))}}};
                post([this, generation, error = std::move(error)]() mutable {
                    client->onEnded(generation, std::move(error));
                });
                return;
            }
        }
    }
};

// ── Client ───────────────────────────────────────────────────────────────────────────────────

Client::Client(Needs needs) : m_needs(std::move(needs)) {}

Client::~Client()
{
    // Their owners may be gone already.
    m_pending.clear();
    m_needs.onState = nullptr;
    m_needs.onReady = nullptr;
    m_needs.onNotification = nullptr;
    m_needs.onLog = nullptr;
    stop();
}

void Client::setState(State state)
{
    if (m_state == state)
        return;
    m_state = state;
    if (m_needs.onState)
        m_needs.onState(state);
}

void Client::start()
{
    if (m_state == State::Starting || m_state == State::Running || m_state == State::Waiting)
        return;
    if (!m_pump)
        m_pump = std::make_unique<Pump>(m_needs.queue, m_alive, this);
    m_stopping = false;
    m_lastError.reset();
    m_capabilities = Json();
    setState(State::Starting);
    m_pump->request(++m_generation, 0ms);
}

void Client::restart()
{
    m_ends.clear();
    if (m_state == State::Running || m_state == State::Starting)
    {
        // A new start ends the running program first.
        failPending("restarted");
        m_capabilities = Json();
        setState(State::Starting);
        m_pump->request(++m_generation, 0ms);
        return;
    }
    start();
}

void Client::stop()
{
    if (!m_pump)
        return;
    m_stopping = true;
    if (m_state == State::Running)
    {
        // Polite first: the reply to "shutdown" is not awaited, "exit" follows at once.
        send({{"jsonrpc", "2.0"}, {"id", m_nextId++}, {"method", "shutdown"}, {"params", nullptr}});
        send({{"jsonrpc", "2.0"}, {"method", "exit"}, {"params", nullptr}});
    }
    m_pump->end(500ms);
    ++m_generation; // whatever still comes is from before
    failPending("stopped");
    m_pump.reset(); // waits for the thread
    m_initializeId.reset();
    setState(State::Stopped);
}

int Client::request(const std::string& method, Json params, Reply reply)
{
    const int id = m_nextId++;
    if (m_state != State::Running)
    {
        m_needs.queue.post([reply = std::move(reply)] {
            reply(base::fail(errors::kServerNotRunning));
        });
        return id;
    }
    m_pending.emplace(id, std::move(reply));
    send({{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", std::move(params)}});
    return id;
}

void Client::cancel(int id)
{
    if (m_pending.erase(id) == 0)
        return;
    notify("$/cancelRequest", {{"id", id}});
}

void Client::notify(const std::string& method, Json params)
{
    if (m_state != State::Running)
        return;
    send({{"jsonrpc", "2.0"}, {"method", method}, {"params", std::move(params)}});
}

void Client::send(Json message)
{
    if (m_pump)
        m_pump->write(frame(message.dump(-1, ' ', false, Json::error_handler_t::replace)));
}

void Client::failPending(const std::string& detail)
{
    auto pending = std::exchange(m_pending, {});
    for (auto& [id, reply] : pending)
        reply(base::fail(errors::kServerNotRunning, detail));
}

void Client::onStarted(unsigned generation)
{
    if (generation != m_generation)
        return;
    setState(State::Starting);
    const int id = m_nextId++;
    m_initializeId = id;
    send({{"jsonrpc", "2.0"}, {"id", id}, {"method", "initialize"}, {"params", m_needs.initializeParams}});
}

void Client::onMessage(unsigned generation, Json message)
{
    if (generation != m_generation || !message.is_object())
        return;
    const auto method = message.find("method");
    const auto id = message.find("id");
    if (method != message.end() && method->is_string())
    {
        const std::string name = method->get<std::string>();
        const Json params = message.value("params", Json());
        if (id != message.end())
        {
            Json result;
            if (m_needs.onRequest)
                result = m_needs.onRequest(name, params);
            send({{"jsonrpc", "2.0"}, {"id", *id}, {"result", std::move(result)}});
        }
        else if (m_needs.onNotification && m_state == State::Running)
            m_needs.onNotification(name, params);
        return;
    }
    if (id == message.end() || !id->is_number_integer())
        return;
    const int number = id->get<int>();
    const auto error = message.find("error");
    if (m_initializeId && number == *m_initializeId)
    {
        m_initializeId.reset();
        if (error != message.end())
        {
            m_lastError = base::Error{errors::kServerBroken, error->dump()};
            m_pump->end(500ms);
            return;
        }
        const Json result = message.value("result", Json::object());
        m_capabilities = result.value("capabilities", Json::object());
        m_serverInfo = result.value("serverInfo", Json::object());
        send({{"jsonrpc", "2.0"}, {"method", "initialized"}, {"params", Json::object()}});
        setState(State::Running);
        if (m_needs.onReady)
            m_needs.onReady();
        return;
    }
    const auto pending = m_pending.find(number);
    if (pending == m_pending.end())
        return; // cancelled, or from before a restart
    Reply reply = std::move(pending->second);
    m_pending.erase(pending);
    if (error != message.end())
        reply(base::fail(errors::kServerError, error->value("message", std::string())));
    else
        reply(message.value("result", Json()));
}

void Client::onEnded(unsigned generation, base::Error error)
{
    if (generation != m_generation || m_stopping)
        return;
    base::log::warning("Language server ended: {}", error.detail);
    const bool neverRan = m_state == State::Starting && m_capabilities.is_null() && !m_lastError;
    if (!m_lastError)
        m_lastError = std::move(error);
    m_initializeId.reset();
    failPending("ended");

    const auto now = std::chrono::steady_clock::now();
    m_ends.push_back(now);
    while (!m_ends.empty() && now - m_ends.front() > m_needs.restart.window)
        m_ends.pop_front();
    // A program that cannot even be started is not tried again by itself.
    const bool missing = m_lastError->key != errors::kServerEnded && neverRan;
    if (missing || static_cast<int>(m_ends.size()) > m_needs.restart.maxRestarts)
    {
        setState(State::Failed);
        return;
    }
    auto delay = m_needs.restart.firstDelay;
    for (std::size_t i = 1; i < m_ends.size() && delay < m_needs.restart.longestDelay; ++i)
        delay *= 2;
    delay = std::min(delay, m_needs.restart.longestDelay);
    setState(State::Waiting);
    m_capabilities = Json();
    // Waiting → Starting happens when the program is up; until then requests fail at once.
    m_pump->request(++m_generation, delay);
}

} // namespace b2op::lsp
