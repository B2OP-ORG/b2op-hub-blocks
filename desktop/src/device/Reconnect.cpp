#include "device/Reconnect.h"

#include <algorithm>

namespace b2op::device
{

void ReconnectPolicy::linkLost(const std::string& key, Clock::time_point now)
{
    m_lost.insert(key);
    // Look for it right away: no pause is left over from an earlier time.
    m_progress[key] = {.serialAt = now + kPlugDelay, .bluetoothAt = now};
}

void ReconnectPolicy::connected(const std::string& key)
{
    release(key);
}

void ReconnectPolicy::hold(const std::string& key)
{
    m_lost.erase(key);
    m_held.insert(key);
}

void ReconnectPolicy::release(const std::string& key)
{
    m_lost.erase(key);
    m_held.erase(key);
    m_refused.erase(key);
    m_progress.erase(key);
}

void ReconnectPolicy::pluggedIn(const std::string& key, Clock::time_point now)
{
    m_progress[key].serialAt = now + kPlugDelay;
    m_progress[key].serialTries = 0;
}

std::vector<std::string> ReconnectPolicy::wanted(std::span<const std::string> others,
                                                 const std::set<std::string>& connected) const
{
    std::set<std::string> keys = m_lost;
    keys.insert(others.begin(), others.end());
    std::vector<std::string> result;
    std::ranges::copy_if(keys, std::back_inserter(result), [&](const std::string& key) {
        return !connected.contains(key) && !m_held.contains(key) && !m_refused.contains(key);
    });
    return result;
}

const ReconnectPolicy::Progress& ReconnectPolicy::progress(const std::string& key) const
{
    static const Progress none;
    const auto found = m_progress.find(key);
    return found == m_progress.end() ? none : found->second;
}

std::optional<ReconnectPolicy::Attempt> ReconnectPolicy::next(std::span<const Candidate> candidates,
                                                              Clock::time_point now) const
{
    const Candidate* longest = nullptr;
    for (const Candidate& candidate : candidates)
    {
        const Progress& state = progress(candidate.key);
        if (candidate.serial && state.serialTries < kSerialTries && state.serialAt <= now)
            return Attempt{candidate.key, true};
        if (candidate.bluetooth && state.bluetoothAt <= now &&
            (!longest || state.bluetoothAt < progress(longest->key).bluetoothAt))
            longest = &candidate;
    }
    if (!longest)
        return std::nullopt;
    return Attempt{longest->key, false};
}

std::optional<ReconnectPolicy::Clock::time_point> ReconnectPolicy::nextTime(std::span<const Candidate> candidates) const
{
    std::optional<Clock::time_point> earliest;
    const auto consider = [&](Clock::time_point time) { earliest = earliest ? std::min(*earliest, time) : time; };
    for (const Candidate& candidate : candidates)
    {
        const Progress& state = progress(candidate.key);
        if (candidate.serial && state.serialTries < kSerialTries)
            consider(state.serialAt);
        if (candidate.bluetooth)
            consider(state.bluetoothAt);
    }
    return earliest;
}

void ReconnectPolicy::failed(const Attempt& attempt, Clock::time_point now)
{
    Progress& state = m_progress[attempt.key];
    if (attempt.serial)
    {
        ++state.serialTries;
        state.serialAt = now + kSerialRetry;
        return;
    }
    state.pause = std::clamp(state.pause * 2, kFirstPause, kLongestPause);
    state.bluetoothAt = now + state.pause;
}

} // namespace b2op::device
