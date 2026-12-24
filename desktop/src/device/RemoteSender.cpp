#include "device/RemoteSender.h"

#include "Connection.h"

#include "base/Log.h"

namespace b2op::device
{

RemoteSender::RemoteSender(std::shared_ptr<Connection> connection)
    : m_connection(std::move(connection)), m_thread([this](const std::stop_token& stop) { loop(stop); })
{
}

RemoteSender::~RemoteSender()
{
    m_thread.request_stop();
    m_changed.notify_all();
    if (m_thread.joinable())
        m_thread.join();
}

void RemoteSender::start(std::vector<RemoteEntry> values)
{
    {
        const std::lock_guard lock(m_mutex);
        m_values.clear();
        for (RemoteEntry& entry : values)
            m_values[entry.id] = std::move(entry);
        m_merged.clear();
        m_urgent.clear();
        m_started = true;
        ++m_epoch;
        m_refreshDue = Clock::now();
    }
    m_changed.notify_all();
}

void RemoteSender::change(const RemoteEntry& entry, bool merge)
{
    {
        const std::lock_guard lock(m_mutex);
        if (!m_started)
            return;
        m_values[entry.id] = entry;
        if (merge)
        {
            if (m_merged.empty())
                m_mergeDue = Clock::now() + m_merge;
            m_merged.insert(entry.id);
        }
        else
        {
            // The newest value goes out now; an older merged one of it would only come later.
            m_merged.erase(entry.id);
            m_urgent.push_back(entry);
        }
    }
    m_changed.notify_all();
}

void RemoteSender::remember(const RemoteEntry& entry)
{
    const std::lock_guard lock(m_mutex);
    if (!m_started)
        return;
    m_values[entry.id] = entry;
    m_merged.erase(entry.id);
}

void RemoteSender::stop()
{
    {
        const std::lock_guard lock(m_mutex);
        m_started = false;
        ++m_epoch;
        m_values.clear();
        m_merged.clear();
        m_urgent.clear();
    }
    m_changed.notify_all();
    // Whatever is on its way arrives before what the caller sends next.
    const std::lock_guard sending(m_sending);
}

bool RemoteSender::isStarted() const
{
    const std::lock_guard lock(m_mutex);
    return m_started;
}

void RemoteSender::setTiming(std::chrono::milliseconds merge, std::chrono::milliseconds refresh)
{
    const std::lock_guard lock(m_mutex);
    m_merge = merge;
    m_refresh = refresh;
}

void RemoteSender::loop(const std::stop_token& stop)
{
    std::unique_lock lock(m_mutex);
    while (!stop.stop_requested())
    {
        const Clock::time_point now = Clock::now();
        if (!m_started)
        {
            m_changed.wait(lock, stop, [&] { return m_started; });
            continue;
        }
        // What is due: urgent changes one by one, then the merged ones or everything.
        std::vector<std::vector<RemoteEntry>> batches;
        while (!m_urgent.empty())
        {
            batches.push_back({std::move(m_urgent.front())});
            m_urgent.pop_front();
        }
        if (now >= m_refreshDue)
        {
            std::vector<RemoteEntry> all;
            for (const auto& [id, entry] : m_values)
                all.push_back(entry);
            if (!all.empty())
                batches.push_back(std::move(all));
            m_merged.clear();
            m_refreshDue = now + m_refresh;
        }
        else if (!m_merged.empty() && now >= m_mergeDue)
        {
            std::vector<RemoteEntry> changed;
            for (const std::uint8_t id : m_merged)
                if (const auto it = m_values.find(id); it != m_values.end())
                    changed.push_back(it->second);
            m_merged.clear();
            batches.push_back(std::move(changed));
        }
        if (!batches.empty())
        {
            const unsigned epoch = m_epoch;
            lock.unlock();
            {
                // stop() waits for this; values of a stopped start are not sent any more.
                const std::lock_guard sending(m_sending);
                bool current = false;
                {
                    const std::lock_guard check(m_mutex);
                    current = m_started && m_epoch == epoch;
                }
                for (const std::vector<RemoteEntry>& batch : batches)
                {
                    if (!current)
                        break;
                    if (const base::Result<> sent = m_connection->client.remoteStream(batch); !sent)
                    {
                        base::log::warning("remote values not sent: {}", sent.error().detail);
                        break;
                    }
                }
            }
            lock.lock();
            continue;
        }
        const Clock::time_point due = m_merged.empty() ? m_refreshDue : std::min(m_refreshDue, m_mergeDue);
        m_changed.wait_until(lock, stop, due, [&] { return !m_started || !m_urgent.empty() || (!m_merged.empty() && Clock::now() >= m_mergeDue); });
    }
}

} // namespace b2op::device
