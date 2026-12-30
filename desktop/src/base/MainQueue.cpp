#include "base/MainQueue.h"

#include "base/Log.h"

#include <exception>
#include <utility>

namespace b2op::base
{

void MainQueue::setWakeHook(std::function<void()> hook)
{
    const std::lock_guard lock(m_mutex);
    m_wake = std::move(hook);
}

void MainQueue::post(Function function)
{
    std::function<void()> wake;
    {
        const std::lock_guard lock(m_mutex);
        if (m_functions.empty())
            wake = m_wake;
        m_functions.push_back(std::move(function));
    }
    if (wake)
        wake();
}

std::size_t MainQueue::run()
{
    std::vector<Function> functions;
    {
        const std::lock_guard lock(m_mutex);
        functions.swap(m_functions);
    }
    for (Function& function : functions)
    {
        try
        {
            function();
        }
        catch (const std::exception& exception)
        {
            // One failed function must not take the others or the program with it.
            log::error("Unhandled error on the main thread: {}", exception.what());
        }
    }
    return functions.size();
}

} // namespace b2op::base
