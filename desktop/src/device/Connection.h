#pragma once

#include "base/MainQueue.h"
#include "device/HubClient.h"
#include "device/Session.h"

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace b2op::device
{

/// A hub client together with what the hub has reported and the main thread has not seen yet.
/// Shared by the main thread and the threads that talk to the hub.
class Connection final : public HubListener, public std::enable_shared_from_this<Connection>
{
  public:
    Connection(std::unique_ptr<Transport> transport, base::MainQueue& queue)
        : client(std::move(transport), *this), m_queue(queue)
    {
    }

    HubClient client;

    /// On the main thread. The first call brings everything since the connection was opened,
    /// so nothing that a hub says while connecting is lost. No function: nobody listens.
    void listen(std::function<void(HubNews news)> listener);

    /// Reports a state that was asked for, on hubs that do not send it by themselves.
    void report(const LiveFrame& frame) { onLive(frame); }
    /// Live messages so far, to see whether the hub still sends them.
    unsigned liveMessages() const { return m_liveMessages; }
    /// Takes a hub that does not answer any more for lost.
    void giveUp() { onLost(); }

  private:
    void onOutput(OutputStream stream, std::string_view text) override;
    void onProgramStart(const std::string& path) override { add(ProgramStarted{path}); }
    void onProgramEnd(bool ok, const std::string& message) override { add(ProgramEnded{ok, message}); }
    void onRemote(const RemoteEvent& event) override { add(event); }
    void onNet(const NetEvent& event) override { add(event); }
    void onLive(const LiveFrame& frame) override;
    void onEcho(const Frame& frame) override;
    void onRestart() override { add(HubRestarted{}); }
    void onLost() override;

    void add(HubEvent event);
    void addText(HubOutput::Kind kind, std::string_view text);
    /// Tells the main thread, once for everything that comes until it has time.
    void announce(std::unique_lock<std::mutex> lock);
    void deliver();

    /// Output that waits for the main thread. A program can print faster than anybody reads.
    static constexpr std::size_t kMaxText = 256 * 1024;

    base::MainQueue& m_queue;
    std::function<void(HubNews)> m_listener; // main thread only

    std::mutex m_mutex;
    HubNews m_news;
    std::size_t m_text = 0;
    std::atomic<unsigned> m_liveMessages = 0;
    bool m_announced = false;
};

} // namespace b2op::device
