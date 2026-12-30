#include "HoverPopup.h"

#include "CodeTheme.h"
#include "Markdown.h"
#include "ui/FramePacer.h"
#include "ui/Look.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace b2op::ui
{

using namespace std::chrono_literals;

namespace
{

constexpr auto kGrace = 250ms;

} // namespace

ImRect placeBeside(const ImRect& anchor, ImVec2 size, bool below)
{
    const ImGuiViewport& viewport = *ImGui::GetMainViewport();
    const float edge = px(4);
    const ImVec2 min(viewport.WorkPos.x + edge, viewport.WorkPos.y + edge);
    const ImVec2 max(viewport.WorkPos.x + viewport.WorkSize.x - edge, viewport.WorkPos.y + viewport.WorkSize.y - edge);
    const float gap = px(2);
    const float roomAbove = anchor.Min.y - gap - min.y;
    const float roomBelow = max.y - anchor.Max.y - gap;
    if (size.y > (below ? roomBelow : roomAbove))
        below = size.y <= (below ? roomAbove : roomBelow) ? !below : roomBelow > roomAbove;
    size.x = std::min(size.x, max.x - min.x);
    size.y = std::min(size.y, std::max(below ? roomBelow : roomAbove, px(40)));
    const float x = std::floor(std::clamp(anchor.Min.x, min.x, max.x - size.x));
    const float y = std::floor(below ? anchor.Max.y + gap : anchor.Min.y - gap - size.y);
    return {{x, y}, {x + size.x, y + size.y}};
}

void HoverPopup::show(const std::string& markdown, const ImRect& name)
{
    if (!m_isOpen || markdown != m_markdown)
        m_view.show(docs::parseMarkdown(helpMarkdown(markdown)));
    if (!m_isOpen)
    {
        m_name = name;
        m_used = std::chrono::steady_clock::now();
        m_frame = ImGui::GetFrameCount();
    }
    m_markdown = markdown;
    m_isOpen = true;
}

DocView::Events HoverPopup::draw(bool onName)
{
    DocView::Events events;
    // Its tab may have been in the background.
    if (!m_isOpen || ImGui::GetFrameCount() - m_frame > 1 || ImGui::GetTopMostPopupModal())
    {
        m_isOpen = false;
        return events;
    }
    m_frame = ImGui::GetFrameCount();

    m_view.setCompact(true);
    const ImVec2 screen = ImGui::GetMainViewport()->WorkSize;
    const float border = 1;
    ImVec2 size = m_view.measure(std::floor(std::min(px(560), screen.x * 0.6f)));
    size = {size.x + 2 * border, size.y + 2 * border};
    const float height = std::min(size.y, px(420));
    m_area = placeBeside(m_name, {size.x, height});
    if (m_area.GetHeight() < size.y)
        m_area = placeBeside(m_name, {size.x + ImGui::GetStyle().ScrollbarSize, height});

    ImGui::SetNextWindowPos(m_area.Min);
    ImGui::SetNextWindowSize(m_area.GetSize());
    ImGui::PushStyleColor(ImGuiCol_WindowBg, codeTheme().widgetBackground);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {border, border});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, border);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1, 1});
    ImGui::Begin(std::format("##help{}", static_cast<const void*>(this)).c_str(), nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
                     ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor();
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (ImGui::IsWindowAppearing())
        ImGui::BringWindowToDisplayFront(window);
    events = m_view.draw();
    const ImGuiWindow* active = ImGui::GetCurrentContext()->ActiveIdWindow;
    const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem |
                                                ImGuiHoveredFlags_AllowWhenBlockedByPopup);
    // Also while its menu is open.
    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    const bool selecting = active && active->RootWindow == window;
    ImGui::End();

    const auto now = std::chrono::steady_clock::now();
    if (onName || hovered || focused || selecting)
        m_used = now;
    const bool clickedElsewhere = !hovered && !focused && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right));
    if (now - m_used >= kGrace || clickedElsewhere || ImGui::IsKeyPressed(ImGuiKey_Escape, false) || !events.link.empty())
        m_isOpen = false;
    else if (m_used != now)
        wantFrameIn(std::chrono::duration<double>(kGrace - (now - m_used)).count());
    return events;
}

} // namespace b2op::ui
