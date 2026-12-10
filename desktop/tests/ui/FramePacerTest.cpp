#include "ui/FramePacer.h"

#include <doctest/doctest.h>

using b2op::ui::FramePacer;
using namespace std::chrono_literals;
using Time = FramePacer::Clock::time_point;

namespace
{

/// Draws whenever the pacer wants it, until `end`; returns how often.
int framesUntil(FramePacer& pacer, Time& now, Time end)
{
    int frames = 0;
    while (const auto next = pacer.nextFrame())
    {
        if (*next > end)
            break;
        now = std::max(now, *next);
        CHECK(pacer.isDue(now));
        pacer.beginFrame(now);
        ++frames;
    }
    now = end;
    return frames;
}

} // namespace

TEST_CASE("Nothing is drawn while nothing happens")
{
    FramePacer pacer;
    Time now{1h};
    pacer.activity(now);
    CHECK(framesUntil(pacer, now, now + 2s) == 7); // four to settle, three for things with a delay
    CHECK_FALSE(pacer.nextFrame().has_value());
    CHECK(framesUntil(pacer, now, now + 24h) == 0);
    CHECK_FALSE(pacer.isDue(now));

    pacer.activity(now);
    CHECK(pacer.isDue(now));
}

TEST_CASE("Many events do not mean many frames")
{
    FramePacer pacer;
    pacer.setInterval(10ms);
    Time now{1h};
    int frames = 0;
    for (int i = 0; i < 1000; ++i) // a fast mouse for a second
    {
        now += 1ms;
        pacer.activity(now);
        if (pacer.isDue(now))
        {
            pacer.beginFrame(now);
            ++frames;
        }
    }
    CHECK(frames >= 95);
    CHECK(frames <= 101);
}

TEST_CASE("Widgets ask for frames, the earliest counts")
{
    FramePacer pacer;
    Time now{1h};
    framesUntil(pacer, now, now + 10s);
    pacer.beginFrame(now);
    pacer.wantFrameIn(0.5);
    pacer.wantFrameIn(0.1);
    pacer.wantFrameIn(3);
    CHECK(pacer.nextFrame() == now + 100ms);
    pacer.beginFrame(now + 100ms);
    CHECK_FALSE(pacer.nextFrame().has_value());
}
