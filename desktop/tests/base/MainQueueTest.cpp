#include "base/MainQueue.h"

#include <doctest/doctest.h>

#include <atomic>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>

using b2op::base::MainQueue;

TEST_CASE("Functions run in order, on the thread that calls run()")
{
    MainQueue queue;
    std::vector<int> order;
    const std::thread::id here = std::this_thread::get_id();
    for (int i = 0; i < 3; ++i)
        queue.post([&, i] {
            CHECK(std::this_thread::get_id() == here);
            order.push_back(i);
        });
    queue.post([&order, owned = std::make_unique<int>(3)] { order.push_back(*owned); }); // move-only
    CHECK(order.empty());
    CHECK(queue.run() == 4);
    CHECK(order == std::vector{0, 1, 2, 3});
    CHECK(queue.run() == 0);
}

TEST_CASE("Nothing is lost when many threads post")
{
    MainQueue queue;
    std::atomic<int> wakes = 0;
    queue.setWakeHook([&] { ++wakes; });
    constexpr int threadCount = 8;
    constexpr int perThread = 2000;
    std::vector<int> last(threadCount, -1);
    std::vector<std::thread> threads;
    for (int t = 0; t < threadCount; ++t)
        threads.emplace_back([&, t] {
            for (int i = 0; i < perThread; ++i)
                queue.post([&, t, i] {
                    CHECK(last[t] == i - 1); // in order for each thread
                    last[t] = i;
                });
        });
    std::size_t total = 0;
    while (total < threadCount * perThread)
        total += queue.run();
    for (std::thread& thread : threads)
        thread.join();
    CHECK(queue.run() == 0);
    CHECK(wakes > 0);
}

TEST_CASE("The wake hook is called once until the queue is emptied")
{
    MainQueue queue;
    int wakes = 0;
    queue.setWakeHook([&] { ++wakes; });
    queue.post([] {});
    queue.post([] {});
    CHECK(wakes == 1);
    queue.run();
    queue.post([] {});
    CHECK(wakes == 2);
}

TEST_CASE("Posting from inside a function waits for the next run and wakes")
{
    MainQueue queue;
    int wakes = 0;
    int calls = 0;
    queue.setWakeHook([&] { ++wakes; });
    queue.post([&] { queue.post([&] { ++calls; }); });
    CHECK(queue.run() == 1);
    CHECK(calls == 0);
    CHECK(wakes == 2);
    CHECK(queue.run() == 1);
    CHECK(calls == 1);
}

TEST_CASE("An exception does not stop the functions after it")
{
    MainQueue queue;
    bool reached = false;
    queue.post([] { throw std::runtime_error("expected in this test"); });
    queue.post([&] { reached = true; });
    queue.run();
    CHECK(reached);
}
