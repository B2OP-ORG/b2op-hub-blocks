#include "ui/CanvasView.h"

#include "i18n/Translations.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/Widgets.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace b2op::ui
{

// ── CanvasTransform ──────────────────────────────────────────────────────────────────────

float CanvasTransform::clampZoom(float value)
{
    return std::clamp(std::round(value * 1000) / 1000, kMinZoom, kMaxZoom);
}

ImVec2 CanvasTransform::toContent(ImVec2 view) const
{
    return {(view.x + scroll.x) / factor(), (view.y + scroll.y) / factor()};
}

ImVec2 CanvasTransform::toView(ImVec2 content) const
{
    return {content.x * factor() - scroll.x, content.y * factor() - scroll.y};
}

void CanvasTransform::zoomAt(float newZoom, ImVec2 view)
{
    const ImVec2 point = toContent(view);
    zoom = clampZoom(newZoom);
    scroll = {point.x * factor() - view.x, point.y * factor() - view.y};
}

void CanvasTransform::fit(ImVec2 position, ImVec2 size, ImVec2 viewSize)
{
    if (size.x <= 0 || size.y <= 0)
        return;
    const float best = std::min(viewSize.x / size.x, viewSize.y / size.y) / base;
    // Rounded down, so that the area is never a fraction too big for the view.
    zoom = std::clamp(std::floor(best * 1000) / 1000, kMinZoom, kMaxZoom);
    scroll = {position.x * factor(), position.y * factor()};
}

void CanvasTransform::limit(ImVec2 contentSize, ImVec2 viewSize)
{
    scroll.x = std::clamp(scroll.x, 0.0f, std::max(0.0f, contentSize.x * factor() - viewSize.x));
    scroll.y = std::clamp(scroll.y, 0.0f, std::max(0.0f, contentSize.y * factor() - viewSize.y));
}

// ── CanvasView ───────────────────────────────────────────────────────────────────────────

void CanvasView::begin(const char* id, ImVec2 contentSize, ImVec2 size)
{
    m_contentSize = contentSize;
    if (m_transform.base != scale())
    {
        m_transform.scroll.x *= scale() / m_transform.base;
        m_transform.scroll.y *= scale() / m_transform.base;
        m_transform.base = scale();
    }
    if (m_fit && m_viewSize.x > 0)
    {
        m_transform.fit(m_fit->position, m_fit->size, m_viewSize);
        m_fit.reset();
    }
    const float factor = m_transform.factor();
    ImGui::SetNextWindowContentSize({contentSize.x * factor, contentSize.y * factor});
    ImGui::SetNextWindowScroll(m_transform.scroll);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::BeginChild(id, size, ImGuiChildFlags_None,
                      ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                          ImGuiWindowFlags_NoMove | m_windowFlags);
    ImGui::PopStyleVar();
    const ImGuiWindow& window = *ImGui::GetCurrentWindow();
    m_origin = window.InnerRect.Min;
    m_viewSize = window.InnerRect.GetSize();
    // The scrollbars may have moved it.
    m_transform.scroll = {ImGui::GetScrollX(), ImGui::GetScrollY()};
    handleInput();
}

void CanvasView::end()
{
    ImGui::EndChild();
}

void CanvasView::handleInput()
{
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse(io.MousePos.x - m_origin.x, io.MousePos.y - m_origin.y);
    m_hovered =
        ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
        mouse.x >= 0 && mouse.y >= 0 && mouse.x < m_viewSize.x && mouse.y < m_viewSize.y;

    const bool space = !io.WantTextInput && ImGui::IsKeyDown(ImGuiKey_Space);
    if (m_hovered &&
        (ImGui::IsMouseClicked(ImGuiMouseButton_Middle) || (space && ImGui::IsMouseClicked(ImGuiMouseButton_Left))))
        m_panning = true;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle) && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
        m_panning = false;
    if (m_panning)
    {
        m_transform.scroll.x -= io.MouseDelta.x;
        m_transform.scroll.y -= io.MouseDelta.y;
    }
    if (m_panning || (m_hovered && space))
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);

    const bool excluded = std::ranges::any_of(m_wheelExcluded, [&](const ImRect& r) { return r.Contains(io.MousePos); });
    if (m_hovered && !excluded && (io.MouseWheel != 0 || io.MouseWheelH != 0))
    {
        const auto zoom = [&] {
            m_transform.zoomAt(m_transform.zoom * std::exp(0.2f * std::clamp(io.MouseWheel, -1.0f, 1.0f)), mouse);
        };
        if (io.KeyCtrl)
        {
            zoom();
        }
        else
        {
            const double now = ImGui::GetTime();
            if (now - m_lastWheel > 0.2)
                m_touchpad = io.MouseWheelH != 0 || std::abs(io.MouseWheel) < 0.4f;
            m_lastWheel = now;
            // A mouse wheel: with Shift (or tilted) sideways.
            const float steps = io.MouseWheel != 0 ? io.MouseWheel : io.MouseWheelH;
            const bool sideways = io.KeyShift || io.MouseWheel == 0;
            if (m_touchpad)
            {
                m_transform.scroll.x -= io.MouseWheelH * px(60);
                m_transform.scroll.y -= io.MouseWheel * px(60);
            }
            else if (m_wheel == Wheel::Zooms && !sideways)
            {
                zoom();
            }
            else if (m_wheel != Wheel::Nothing)
            {
                if (sideways)
                    m_transform.scroll.x -= steps * px(60);
                else
                    m_transform.scroll.y -= steps * px(60);
            }
        }
    }

    // These win over the commands that zoom the whole window while the canvas has the focus.
    const auto pressed = [](ImGuiKey key) { return ImGui::Shortcut(ImGuiMod_Ctrl | key, ImGuiInputFlags_Repeat); };
    if (pressed(ImGuiKey_Equal) || pressed(ImGuiKey_KeypadAdd))
        zoomBy(CanvasTransform::kZoomStep);
    if (pressed(ImGuiKey_Minus) || pressed(ImGuiKey_KeypadSubtract))
        zoomBy(1 / CanvasTransform::kZoomStep);
    if (pressed(ImGuiKey_0) || pressed(ImGuiKey_Keypad0))
        zoomTo(1);
    m_transform.limit(m_contentSize, m_viewSize);
}

ImVec2 CanvasView::toScreen(ImVec2 content) const
{
    const ImVec2 view = m_transform.toView(content);
    return {m_origin.x + view.x, m_origin.y + view.y};
}

ImVec2 CanvasView::toContent(ImVec2 screen) const
{
    return m_transform.toContent({screen.x - m_origin.x, screen.y - m_origin.y});
}

void CanvasView::zoomBy(float ratio)
{
    zoomTo(m_transform.zoom * ratio);
}

void CanvasView::zoomTo(float zoom)
{
    m_transform.zoomAt(zoom, {m_viewSize.x / 2, m_viewSize.y / 2});
    m_transform.limit(m_contentSize, m_viewSize);
}

void CanvasView::fit(ImVec2 position, ImVec2 size)
{
    m_fit = Area{position, size};
}

void CanvasView::drawGrid(float distance, ImU32 colour) const
{
    const float step = distance * factor();
    if (step < px(5))
        return;
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const float dot = std::max(1.0f, px(1));
    const ImVec2 first = toScreen({0, 0});
    const ImVec2 last = toScreen(m_contentSize);
    const float endX = std::min(m_origin.x + m_viewSize.x, last.x);
    const float endY = std::min(m_origin.y + m_viewSize.y, last.y);
    const auto start = [&](float origin, float edge) {
        return origin < edge ? origin + std::ceil((edge - origin) / step) * step : origin;
    };
    for (float y = start(first.y, m_origin.y); y < endY; y += step)
    {
        for (float x = start(first.x, m_origin.x); x < endX; x += step)
            draw.AddRectFilled({std::floor(x), std::floor(y)}, {std::floor(x) + dot, std::floor(y) + dot}, colour);
    }
}

// ── Controls ─────────────────────────────────────────────────────────────────────────────

namespace
{
float percentWidth()
{
    return px(48);
}
} // namespace

float zoomControlsWidth()
{
    return 3 * iconButtonWidth() + percentWidth() + 3 * ImGui::GetStyle().ItemSpacing.x;
}

bool zoomControls(CanvasView& view, const char* fitTooltip)
{
    ImGui::PushID("zoom");
    const float zoom = view.zoom();
    if (iconButton("out", icons::kZoomOut, i18n::tr("components.zoom.out"),
                   {.enabled = zoom > CanvasTransform::kMinZoom}))
        view.zoomBy(1 / CanvasTransform::kZoomStep);
    ImGui::SameLine();
    const std::string percent = std::to_string(std::lround(zoom * 100)) + "%";
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {0, px(3)});
    if (ImGui::Button((percent + "###percent").c_str(), {percentWidth(), px(24)}))
        view.zoomTo(1);
    ImGui::PopStyleVar(2);
    tooltip(i18n::tr("components.zoom.reset"));
    ImGui::SameLine();
    if (iconButton("in", icons::kZoomIn, i18n::tr("components.zoom.in"), {.enabled = zoom < CanvasTransform::kMaxZoom}))
        view.zoomBy(CanvasTransform::kZoomStep);
    ImGui::SameLine();
    const bool fit = iconButton("fit", icons::kMaximize2, fitTooltip);
    ImGui::PopID();
    return fit;
}

} // namespace b2op::ui
