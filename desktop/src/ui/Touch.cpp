#include "ui/Touch.h"

#include <algorithm>

namespace b2op::ui
{

namespace
{

struct Event
{
    std::uint64_t id;
    TouchPhase phase;
    ImVec2 pos;
};

std::vector<Event> g_pending;
std::vector<Finger> g_fingers;

} // namespace

void addTouch(std::uint64_t id, TouchPhase phase, ImVec2 pos)
{
    g_pending.push_back({id, phase, pos});
}

void beginTouchFrame()
{
    std::erase_if(g_fingers, [](const Finger& f) { return f.ended; });
    for (Finger& f : g_fingers)
        f.began = false;
    for (const Event& e : g_pending)
    {
        auto it = std::ranges::find_if(g_fingers, [&](const Finger& f) { return f.id == e.id && !f.ended; });
        if (e.phase == TouchPhase::Down)
        {
            // A finger that went down again before its end was seen: a new one.
            if (it != g_fingers.end())
                it->ended = true;
            g_fingers.push_back({e.id, e.pos, true, false, false});
            continue;
        }
        if (it == g_fingers.end())
            continue;
        it->pos = e.pos;
        if (e.phase == TouchPhase::Up || e.phase == TouchPhase::Cancel)
        {
            it->ended = true;
            it->cancelled = e.phase == TouchPhase::Cancel;
        }
    }
    g_pending.clear();
}

const std::vector<Finger>& fingers()
{
    return g_fingers;
}

} // namespace b2op::ui
