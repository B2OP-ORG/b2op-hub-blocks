#include "base/Background.h"

namespace b2op::base
{

BackgroundThread::BackgroundThread() : m_thread([this](const std::stop_token& stop) { loop(stop); }) {}

BackgroundThread::~BackgroundThread()
{
    waitIdle();
    m_thread.request_stop();
    m_changed.notify_all();
}

void BackgroundThread::post(Job job)
{
    {
        const std::lock_guard lock(m_mutex);
        m_jobs.push_back(std::move(job));
    }
    m_changed.notify_all();
}

void BackgroundThread::waitIdle()
{
    std::unique_lock lock(m_mutex);
    m_changed.wait(lock, [this] { return m_jobs.empty() && !m_busy; });
}

bool BackgroundThread::isIdle() const
{
    const std::lock_guard lock(m_mutex);
    return m_jobs.empty() && !m_busy;
}

void BackgroundThread::loop(const std::stop_token& stop)
{
    std::unique_lock lock(m_mutex);
    while (true)
    {
        if (!m_changed.wait(lock, stop, [this] { return !m_jobs.empty(); }))
            return;
        Job job = std::move(m_jobs.front());
        m_jobs.pop_front();
        m_busy = true;
        lock.unlock();
        job();
        job = nullptr;
        lock.lock();
        m_busy = false;
        m_changed.notify_all();
    }
}

} // namespace b2op::base
