#pragma once

#include <chrono>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace b2op::device
{

/// Decides which hubs are connected again without asking, and when. Ported from
/// src/run/autoConnect.ts, simpler because a desktop program may look for devices at any time.
///
/// Wanted are hubs whose link broke, and those that other parts of the program ask for. A hub
/// that the user disconnected stays away until the user connects it again. Only knows keys and
/// times; DeviceManager does the work.
class ReconnectPolicy
{
  public:
    using Clock = std::chrono::steady_clock;

    void linkLost(const std::string& key, Clock::time_point now);
    void connected(const std::string& key);
    /// The user disconnected it.
    void hold(const std::string& key);
    /// The user wants to connect it, or has forgotten it.
    void release(const std::string& key);
    /// It answers, but cannot be used.
    void refused(const std::string& key) { m_refused.insert(key); }
    /// The device behind this hub's serial port was plugged in. Hubs need a moment to start.
    void pluggedIn(const std::string& key, Clock::time_point now);

    bool isLost(const std::string& key) const { return m_lost.contains(key); }
    bool isHeld(const std::string& key) const { return m_held.contains(key); }

    /// Hubs to bring back. `others` are wanted besides the lost ones.
    std::vector<std::string> wanted(std::span<const std::string> others, const std::set<std::string>& connected) const;

    struct Candidate
    {
        std::string key;
        /// Its serial port is there.
        bool serial = false;
        /// Its Bluetooth address is known.
        bool bluetooth = false;
    };
    struct Attempt
    {
        std::string key;
        bool serial = false;
    };
    /// What to try now: USB first, then the hub over Bluetooth that has waited longest.
    std::optional<Attempt> next(std::span<const Candidate> candidates, Clock::time_point now) const;
    /// When next() has an answer, if it has none now.
    std::optional<Clock::time_point> nextTime(std::span<const Candidate> candidates) const;
    void failed(const Attempt& attempt, Clock::time_point now);

    static constexpr std::chrono::milliseconds kPlugDelay{1500};
    static constexpr std::chrono::seconds kSerialRetry{3};
    static constexpr int kSerialTries = 3;
    static constexpr std::chrono::seconds kFirstPause{5};
    static constexpr std::chrono::seconds kLongestPause{60};

  private:
    struct Progress
    {
        Clock::time_point serialAt{};
        int serialTries = 0;
        Clock::time_point bluetoothAt{};
        std::chrono::seconds pause{0};
    };
    const Progress& progress(const std::string& key) const;

    std::set<std::string> m_lost;
    std::set<std::string> m_held;
    std::set<std::string> m_refused;
    std::map<std::string, Progress> m_progress;
};

} // namespace b2op::device
