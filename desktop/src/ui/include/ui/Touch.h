#pragma once

#include <imgui.h>

#include <cstdint>
#include <vector>

// Fingers on a touchscreen, each on its own: ImGui knows one pointer, but a remote controller is
// steered with two thumbs. The window hands SDL's finger events over; each frame sees the
// fingers that are down, with the ones that began or ended since the last frame.
namespace b2op::ui
{

enum class TouchPhase
{
    Down,
    Move,
    Up,
    /// The system took the finger (a gesture): no click.
    Cancel,
};

struct Finger
{
    std::uint64_t id = 0;
    /// In window coordinates, as the mouse's.
    ImVec2 pos{};
    /// Since the last frame.
    bool began = false;
    bool ended = false;
    bool cancelled = false;
};

/// From the window's events; takes effect at the next beginTouchFrame().
void addTouch(std::uint64_t id, TouchPhase phase, ImVec2 pos);
/// Before each frame: fingers that ended in the last one go, then the new events are applied.
void beginTouchFrame();
/// The fingers of this frame.
const std::vector<Finger>& fingers();

} // namespace b2op::ui
