#pragma once

#include "device/Remote.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace b2op::device
{

class Connection;

/// Sends the values of a remote controller to one hub from a thread of its own, so that neither
/// drawing nor a busy main thread delays them (the streaming half of src/remote/session.ts):
///
///   - changes of sliders and joysticks are merged: the newest values go out together about 60
///     times a second;
///   - other changes (buttons, switches, texts) go out at once, each on its own and in order, so
///     that a press and a release between two merged sends both reach the hub;
///   - every value is sent again every 250 ms: that repairs a lost one and tells the program
///     the controller is still there (remote.age_ms()).
///
/// Nothing waits for an answer, and nothing old is queued. One per session (Session).
class RemoteSender
{
  public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::chrono::milliseconds kMerge{16};
    static constexpr std::chrono::milliseconds kRefresh{250};

    explicit RemoteSender(std::shared_ptr<Connection> connection);
    ~RemoteSender();
    RemoteSender(const RemoteSender&) = delete;
    RemoteSender& operator=(const RemoteSender&) = delete;

    /// Starts sending these values: all of them now, then changes and the repetitions.
    void start(std::vector<RemoteEntry> values);
    /// A value changed. `merge`: with the others of the next kMerge, else at once on its own.
    void change(const RemoteEntry& entry, bool merge);
    /// A value the hub already has (the program set it): repeated, not sent now.
    void remember(const RemoteEntry& entry);
    /// Stops sending; returns when nothing is on its way any more.
    void stop();
    bool isStarted() const;

    /// For tests.
    void setTiming(std::chrono::milliseconds merge, std::chrono::milliseconds refresh);

  private:
    void loop(const std::stop_token& stop);

    const std::shared_ptr<Connection> m_connection;
    mutable std::mutex m_mutex;
    std::condition_variable_any m_changed;
    /// Held while values are on their way, so stop() can wait for them.
    std::mutex m_sending;
    bool m_started = false;
    /// Changes with every start and stop.
    unsigned m_epoch = 0;
    std::map<std::uint8_t, RemoteEntry> m_values;
    std::set<std::uint8_t> m_merged;
    std::deque<RemoteEntry> m_urgent;
    Clock::time_point m_mergeDue;
    Clock::time_point m_refreshDue;
    std::chrono::milliseconds m_merge = kMerge;
    std::chrono::milliseconds m_refresh = kRefresh;
    std::jthread m_thread;
};

} // namespace b2op::device
