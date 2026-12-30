#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace b2op::base
{

/// One thread for slow work, such as reading and writing files, done in the order it was
/// handed over. Results go back to the main thread through the MainQueue.
class BackgroundThread
{
  public:
    using Job = std::move_only_function<void()>;

    BackgroundThread();
    /// Does what was handed over before it returns.
    ~BackgroundThread();
    BackgroundThread(const BackgroundThread&) = delete;
    BackgroundThread& operator=(const BackgroundThread&) = delete;

    void post(Job job);
    /// Until everything handed over before is done.
    void waitIdle();
    bool isIdle() const;

  private:
    void loop(const std::stop_token& stop);

    mutable std::mutex m_mutex;
    std::condition_variable_any m_changed;
    std::deque<Job> m_jobs;
    bool m_busy = false;
    std::jthread m_thread;
};

} // namespace b2op::base
