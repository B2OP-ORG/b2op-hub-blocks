#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <optional>
#include <vector>

namespace b2op::ui
{

/// Zoom and scroll position of a canvas, without any drawing. Content units are pixels at
/// 100 %. Rules of useCanvasView.ts in the web app.
struct CanvasTransform
{
    static constexpr float kMinZoom = 0.25f;
    static constexpr float kMaxZoom = 3;
    static constexpr float kZoomStep = 1.2f;

    float zoom = 1;
    /// Scroll position in view pixels.
    ImVec2 scroll;
    /// Display scale: one content unit is zoom × base pixels.
    float base = 1;

    float factor() const { return zoom * base; }
    ImVec2 toContent(ImVec2 view) const;
    ImVec2 toView(ImVec2 content) const;

    /// Zooms and keeps the content under a point of the view where it is.
    void zoomAt(float newZoom, ImVec2 view);
    /// Shows a part of the content as large as possible.
    void fit(ImVec2 position, ImVec2 size, ImVec2 viewSize);
    /// Keeps the scroll position inside the content.
    void limit(ImVec2 contentSize, ImVec2 viewSize);
    static float clampZoom(float zoom);
};

/// Scrollable area with pan and zoom for the visual editors.
///
///   pan:  middle button, Space with the left button, two fingers on a touchpad, scrollbars
///   zoom: Ctrl with the wheel, Ctrl with + − 0
///
/// The plain wheel of a mouse does what setWheel() says: nothing by default, as in the web
/// app's visual editors.
class CanvasView
{
  public:
    /// What the plain wheel of a mouse does. A touchpad always scrolls.
    enum class Wheel
    {
        Nothing,
        /// Up and down; with Shift sideways.
        Scrolls,
        /// Around the mouse, like Ctrl with the wheel; with Shift it scrolls sideways.
        Zooms,
    };

    /// Begins the area; draw between this and end(), which must always be called. `size` as in
    /// ImGui::BeginChild().
    void begin(const char* id, ImVec2 contentSize, ImVec2 size = {0, 0});
    void end();

    ImVec2 toScreen(ImVec2 content) const;
    ImVec2 toContent(ImVec2 screen) const;
    /// Pixels per content unit.
    float factor() const { return m_transform.factor(); }
    /// The visible part in pixels, as in the last begin() (none before).
    ImVec2 viewSize() const { return m_viewSize; }
    float zoom() const { return m_transform.zoom; }
    void setZoom(float zoom) { m_transform.zoom = CanvasTransform::clampZoom(zoom); }

    /// Around the middle of the view.
    void zoomBy(float ratio);
    void zoomTo(float zoom);
    /// In the next frame, when the size of the view is known.
    void fit(ImVec2 position, ImVec2 size);
    /// Scrolls by pixels (dragging the background, scrolling at the edge while dragging).
    void scrollBy(ImVec2 pixels) { m_transform.scroll = {m_transform.scroll.x + pixels.x, m_transform.scroll.y + pixels.y}; }
    /// Puts a point of the content at the view's top left.
    void scrollTo(ImVec2 content) { m_transform.scroll = {content.x * m_transform.factor(), content.y * m_transform.factor()}; }

    /// Areas on screen where the wheel is not the canvas's (flyouts drawn over it).
    void setWheelExcluded(std::vector<ImRect> areas) { m_wheelExcluded = std::move(areas); }
    void setWheel(Wheel wheel) { m_wheel = wheel; }
    Wheel wheel() const { return m_wheel; }
    /// Window flags added to the area's own (ImGuiWindowFlags_NoNavInputs when it uses the
    /// arrow keys itself).
    void setWindowFlags(ImGuiWindowFlags flags) { m_windowFlags = flags; }
    /// The mouse is moving the view: editors should ignore it.
    bool isPanning() const { return m_panning; }
    /// Mouse over the canvas and not used for panning.
    bool isHovered() const { return m_hovered && !m_panning; }

    /// Dots with this distance in content units. Left out when they would be too dense.
    void drawGrid(float distance, ImU32 colour) const;

  private:
    void handleInput();

    CanvasTransform m_transform;
    ImVec2 m_contentSize;
    ImVec2 m_origin;
    ImVec2 m_viewSize;
    bool m_hovered = false;
    bool m_panning = false;
    /// Scrolling is judged by its first event: a touchpad sends small steps, a mouse whole ones.
    double m_lastWheel = -1;
    bool m_touchpad = false;
    Wheel m_wheel = Wheel::Nothing;
    ImGuiWindowFlags m_windowFlags = 0;
    std::vector<ImRect> m_wheelExcluded;
    struct Area
    {
        ImVec2 position;
        ImVec2 size;
    };
    std::optional<Area> m_fit;
};

/// Zoom out, percentage (click: 100 %), zoom in, fit. For a toolbar.
/// Returns true when "fit" was pressed.
bool zoomControls(CanvasView& view, const char* fitTooltip);
float zoomControlsWidth();

} // namespace b2op::ui
