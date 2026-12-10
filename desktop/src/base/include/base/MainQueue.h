#pragma once

#include <functional>
#include <mutex>
#include <vector>

namespace b2op::base
{

/// Work for the main thread, which owns all application state. Other threads hand over
/// functions with post(); the main loop runs them with run().
class MainQueue
{
  public:
    using Function = std::move_only_function<void()>;

    /// Called after a post() to an empty queue, from the posting thread, to wake a main loop
    /// that waits for events. Set it before other threads use the queue.
    void setWakeHook(std::function<void()> hook);

    /// From any thread. Functions run in the order in which they were posted.
    void post(Function function);

    /// On the main thread: runs what was posted before the call and returns how many that
    /// were. Functions posted meanwhile wait for the next call, so a function that posts
    /// itself again cannot freeze the main loop.
    std::size_t run();

  private:
    std::mutex m_mutex;
    std::vector<Function> m_functions;
    std::function<void()> m_wake;
};

} // namespace b2op::base
