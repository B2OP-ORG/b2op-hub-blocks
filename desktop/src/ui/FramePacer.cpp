#include "ui/FramePacer.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace b2op::ui
{

namespace
{

FramePacer* g_pacer = nullptr;

FramePacer::Clock::duration toClock(double seconds)
{
    return std::chrono::duration_cast<FramePacer::Clock::duration>(FramePacer::Duration(seconds));
}

} // namespace

void FramePacer::activity(Clock::time_point now)
{
    m_lastActivity = now;
    m_settle = kSettleFrames;
    m_late = 0;
}

void FramePacer::wantFrameIn(double seconds)
{
    const Clock::time_point when = m_lastFrame + toClock(std::max(seconds, 0.0));
    m_wanted = m_wanted ? std::min(*m_wanted, when) : when;
}

std::optional<FramePacer::Clock::time_point> FramePacer::nextFrame() const
{
    std::optional<Clock::time_point> next = m_wanted;
    const auto consider = [&](Clock::time_point when) { next = next ? std::min(*next, when) : when; };
    if (m_settle > 0)
        consider(m_lastFrame);
    else if (m_late < static_cast<int>(std::size(kLateFrames)))
        consider(m_lastActivity + toClock(kLateFrames[m_late]));
    if (next)
        next = std::max(*next, m_lastFrame + toClock(m_interval.count()));
    return next;
}

bool FramePacer::isDue(Clock::time_point now) const
{
    const std::optional<Clock::time_point> next = nextFrame();
    return next && *next <= now;
}

void FramePacer::beginFrame(Clock::time_point now)
{
    m_lastFrame = now;
    m_wanted.reset();
    if (m_settle > 0)
        --m_settle;
    while (m_late < static_cast<int>(std::size(kLateFrames)) && m_lastActivity + toClock(kLateFrames[m_late]) <= now)
        ++m_late;
}

void wantFrameIn(double seconds)
{
    if (g_pacer)
        g_pacer->wantFrameIn(seconds);
}

void setFramePacer(FramePacer* pacer)
{
    g_pacer = pacer;
}

void requestImGuiAnimations(FramePacer& pacer)
{
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    if ((g.DimBgRatio > 0 && g.DimBgRatio < 1) || g.NavWindowingTarget || g.MovingWindow)
        pacer.wantFrameIn(0);
    if (g.ActiveId != 0 && g.ActiveId == g.InputTextState.ID && g.IO.ConfigInputTextCursorBlink)
    {
        // InputText() shows the cursor for 0.8 s of every 1.2 s.
        const float time = g.InputTextState.CursorAnim;
        const float phase = time < 0 ? time : std::fmod(time, 1.2f);
        pacer.wantFrameIn(static_cast<double>(phase < 0.8f ? 0.8f - phase : 1.2f - phase) + 0.01);
    }
    if (g.SettingsDirtyTimer > 0)
        pacer.wantFrameIn(static_cast<double>(g.SettingsDirtyTimer) + 0.01);
}

} // namespace b2op::ui
