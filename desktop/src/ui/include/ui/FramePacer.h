#pragma once

#include <chrono>
#include <optional>

namespace b2op::ui
{

/// Decides when the next frame is drawn. Without a reason there is none: an idle window costs
/// no processor time.
class FramePacer
{
  public:
    using Clock = std::chrono::steady_clock;
    using Duration = std::chrono::duration<double>;

    /// Something happened: input, a change of the window, a result from another thread.
    void activity(Clock::time_point now);
    /// A widget that moves wants a frame after this time.
    void wantFrameIn(double seconds);

    /// When the next frame is due, at most one per `interval`. Nothing: wait for events.
    std::optional<Clock::time_point> nextFrame() const;
    bool isDue(Clock::time_point now) const;
    /// Call before building a frame; wantFrameIn() during it counts for the one after.
    void beginFrame(Clock::time_point now);

    /// Shortest time between frames, from the display's refresh rate.
    void setInterval(Duration interval) { m_interval = interval; }

  private:
    /// ImGui does some things one frame after the other: create a window, give it the focus,
    /// start to edit its text.
    static constexpr int kSettleFrames = 4;
    /// Seconds after the last event when tooltips and hover effects with a delay are due.
    static constexpr double kLateFrames[] = {0.2, 0.45, 0.8};

    Duration m_interval{1.0 / 60};
    Clock::time_point m_lastFrame{};
    Clock::time_point m_lastActivity{};
    int m_settle = kSettleFrames;
    int m_late = 0;
    std::optional<Clock::time_point> m_wanted;
};

/// The pacer of the window. Widgets that move call this while they are visible.
void wantFrameIn(double seconds);
void setFramePacer(FramePacer* pacer);

/// What ImGui itself is waiting for after a frame: a blinking cursor, a fading background.
void requestImGuiAnimations(FramePacer& pacer);

} // namespace b2op::ui
