#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>

namespace b2op::device
{

/// A thread that does jobs one after another.
class Worker
{
  public:
    using Clock = std::chrono::steady_clock;
    using Job = std::move_only_function<void(const std::stop_token& stop)>;
    /// Called when there is no job. Returns when it wants to be called again.
    using Idle = std::function<std::optional<Clock::time_point>(const std::stop_token& stop)>;

    explicit Worker(Idle idle = {})
        : m_idle(std::move(idle)), m_thread([this](const std::stop_token& stop) { loop(stop); })
    {
    }

    /// Asks the current job to stop and waits for it. The jobs that are left are called too,
    /// with a stop already requested, so that every one can report its end.
    void finish()
    {
        m_thread.request_stop();
        if (m_thread.joinable())
            m_thread.join();
    }

    void post(Job job)
    {
        {
            const std::lock_guard lock(m_mutex);
            m_jobs.push_back(std::move(job));
        }
        m_changed.notify_all();
    }

    /// Calls the idle function soon.
    void wake()
    {
        {
            const std::lock_guard lock(m_mutex);
            m_woken = true;
        }
        m_changed.notify_all();
    }

  private:
    void loop(const std::stop_token& stop)
    {
        std::optional<Clock::time_point> next = Clock::now();
        std::unique_lock lock(m_mutex);
        while (true)
        {
            if (!m_jobs.empty())
            {
                Job job = std::move(m_jobs.front());
                m_jobs.pop_front();
                lock.unlock();
                job(stop);
                job = nullptr; // what it holds must not live longer
                lock.lock();
                continue;
            }
            if (stop.stop_requested())
                return;
            if (m_idle && (m_woken || (next && *next <= Clock::now())))
            {
                m_woken = false;
                lock.unlock();
                next = m_idle(stop);
                lock.lock();
                continue;
            }
            const auto ready = [&] { return !m_jobs.empty() || (m_idle && m_woken); };
            if (m_idle && next)
                m_changed.wait_until(lock, stop, *next, ready);
            else
                m_changed.wait(lock, stop, ready);
        }
    }

    Idle m_idle;
    std::mutex m_mutex;
    std::condition_variable_any m_changed;
    std::deque<Job> m_jobs;
    bool m_woken = false;
    std::jthread m_thread; // last: it uses the others
};

} // namespace b2op::device
