#pragma once

#include "base/Json.h"
#include "base/MainQueue.h"
#include "base/Result.h"

#include <chrono>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// A language server, started as a program and spoken to over its stdin and stdout.
namespace b2op::lsp
{

using Json = base::Json;

/// How to start a server.
struct ServerCommand
{
    std::filesystem::path program;
    std::vector<std::string> arguments;
    std::filesystem::path workingDirectory;
};

/// When a server that ended by itself is started again.
struct RestartPolicy
{
    /// Before the first new start; doubled for each further one.
    std::chrono::milliseconds firstDelay = std::chrono::seconds(1);
    std::chrono::milliseconds longestDelay = std::chrono::seconds(30);
    /// More ends than this within `window`, and the client gives up.
    int maxRestarts = 5;
    std::chrono::milliseconds window = std::chrono::minutes(10);
};

/// One language server. Protocol work happens on the main thread; a thread of its own moves the
/// bytes and reads the messages. Not usable from other threads.
class Client
{
  public:
    enum class State
    {
        Stopped,  ///< not started, or stopped on purpose
        Starting, ///< started, the initialize request is on its way
        Running,
        Waiting,  ///< it ended by itself; it is started again soon
        Failed,   ///< it could not be started, or ended too often; restart() tries again
    };

    struct Needs
    {
        base::MainQueue& queue;
        ServerCommand command;
        /// Params of "initialize"; processId and capabilities are as given.
        Json initializeParams;
        RestartPolicy restart;
        /// A server-to-client notification.
        std::function<void(const std::string& method, const Json& params)> onNotification;
        /// A server-to-client request; the result goes back. Unknown requests get null.
        std::function<Json(const std::string& method, const Json& params)> onRequest;
        /// After "initialized" was sent: documents must be opened (again).
        std::function<void()> onReady;
        std::function<void(State)> onState;
        /// What the server wrote to stderr, line by line.
        std::function<void(std::string_view line)> onLog;
    };
    using Reply = std::function<void(base::Result<Json>)>;

    explicit Client(Needs needs);
    /// Asks the server to end, then ends it.
    ~Client();
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    void start();
    /// After it failed: starts again with a fresh count of restarts.
    void restart();
    /// Asks the server to end and waits a moment for it.
    void stop();

    State state() const { return m_state; }
    /// Why it failed or ended last, for the user.
    const std::optional<base::Error>& lastError() const { return m_lastError; }
    /// From the initialize result. Null before.
    const Json& capabilities() const { return m_capabilities; }
    const Json& serverInfo() const { return m_serverInfo; }

    /// Returns the request's id. `reply` comes later on the main thread, unless the request is
    /// cancelled first. Without a running server it comes with an error.
    int request(const std::string& method, Json params, Reply reply);
    /// The reply is not wanted any more; it is never called.
    void cancel(int id);
    /// Dropped when the server is not running.
    void notify(const std::string& method, Json params);
    /// Requests that wait for a reply.
    std::size_t pending() const { return m_pending.size(); }

  private:
    struct Pump;
    void onStarted(unsigned generation);
    void onMessage(unsigned generation, Json message);
    void onEnded(unsigned generation, base::Error error);
    void send(Json message);
    void setState(State state);
    void failPending(const std::string& detail);

    Needs m_needs;
    /// Work posted by the pump runs only while this exists.
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
    std::unique_ptr<Pump> m_pump;
    State m_state = State::Stopped;
    unsigned m_generation = 0;
    int m_nextId = 1;
    std::map<int, Reply> m_pending;
    std::optional<int> m_initializeId;
    Json m_capabilities;
    Json m_serverInfo;
    std::optional<base::Error> m_lastError;
    std::deque<std::chrono::steady_clock::time_point> m_ends;
    bool m_stopping = false;
};

} // namespace b2op::lsp
