#pragma once

#include "base/Json.h"

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The arrangement of the window as in VSCode: an activity bar, a primary sidebar beside it, a
// secondary sidebar on the other side, a panel and the editors. Knows nothing of ImGui, so it
// can be tested on its own.
namespace b2op::ui
{

/// The three places that hold views.
enum class ShellArea
{
    Primary,
    Secondary,
    Panel,
};
inline constexpr std::array kShellAreas{ShellArea::Primary, ShellArea::Secondary, ShellArea::Panel};
std::string_view areaName(ShellArea area);

enum class PanelPosition
{
    Bottom,
    Top,
    Left,
    Right,
};

/// How far a panel at the bottom or the top reaches to the sides.
enum class PanelAlignment
{
    /// Between the sidebars.
    Center,
    /// The whole width; the sidebars end above or below it.
    Justify,
    /// Under the left sidebar as well.
    Left,
    /// Under the right sidebar as well.
    Right,
};

struct ShellView
{
    std::string id;
    bool open = true;
    bool collapsed = false;
    /// Share of the space among the expanded views of its container.
    float weight = 1;
    /// In a window of its own over the editors. It stays listed in its container, where Dock
    /// puts it back.
    bool floating = false;
    /// Place and size of that window: unscaled pixels from the top left of the work area. A
    /// width of 0: not placed yet.
    float floatX = 0;
    float floatY = 0;
    float floatWidth = 0;
    float floatHeight = 0;

    /// Open in its container, not floating.
    bool docked() const { return open && !floating; }
};

/// What one activity bar icon or one tab stands for: views shown together.
struct ShellContainer
{
    std::string id;
    std::vector<ShellView> views;
    /// Left out of the activity bar or the tabs, though its views are open.
    bool hidden = false;

    /// A view open in it, not floating.
    bool hasOpenView() const;
    /// Shown in the activity bar or among the tabs.
    bool inBar() const { return !hidden && hasOpenView(); }
    const ShellView* firstOpen() const;
    /// Views open in it, not floating.
    std::size_t openCount() const;
};

struct ShellAreaState
{
    std::vector<ShellContainer> containers;
    std::string active;
    /// The user wants it; it is only there while it has a container in its bar.
    bool visible = true;
    /// Width of a sidebar, or height of the panel at the bottom or top. Unscaled pixels; 0: the
    /// default.
    float size = 0;
    /// Only the panel: its width while it is left or right.
    float sideSize = 0;
    /// Only the panel: it covers the editors.
    bool maximised = false;
};

/// A view that exists in the program, in the order they were added.
struct KnownView
{
    std::string id;
    ShellArea area = ShellArea::Primary;
    /// The view whose container it joins by default; empty: a container of its own.
    std::string joins;
};

struct ShellBox
{
    float x0 = 0;
    float y0 = 0;
    float x1 = 0;
    float y1 = 0;

    float width() const { return x1 - x0; }
    float height() const { return y1 - y0; }
    bool empty() const { return width() <= 0 || height() <= 0; }
    bool operator==(const ShellBox&) const = default;
};

/// Settings and sizes the rectangles depend on, all in screen pixels.
struct ShellMetrics
{
    bool primaryLeft = true;
    PanelPosition position = PanelPosition::Bottom;
    PanelAlignment alignment = PanelAlignment::Center;
    float scale = 1;
    float activityBar = 42;
    float minSidebar = 160;
    float minPanel = 90;
    float minEditors = 200;
    float defaultSidebar = 270;
    float defaultPanel = 190;
    float defaultPanelSide = 360;
};

/// Where everything goes in one frame. An area that is not shown has an empty box.
struct ShellRects
{
    ShellBox activity;
    ShellBox primary;
    ShellBox secondary;
    ShellBox panel;
    ShellBox editors;

    const ShellBox& of(ShellArea area) const;
};

/// One view's part of its container: header, then body.
struct ShellSection
{
    std::string view;
    /// Header; empty when the container shows a single view without one.
    ShellBox header;
    /// Empty when collapsed.
    ShellBox body;
};

class ShellModel
{
  public:
    /// Containers as the program sets them up: each view in its area, with the one it joins.
    static ShellModel defaults(std::span<const KnownView> views);
    /// Null when the JSON is not a layout: then the defaults are used.
    static std::optional<ShellModel> fromJson(const base::Json& json);
    base::Json toJson() const;

    /// After loading: views that are not known go away, new ones go to their default place,
    /// empty containers disappear, each area gets a valid active container.
    void normalise(std::span<const KnownView> views);

    ShellAreaState& area(ShellArea area) { return m_areas.at(static_cast<std::size_t>(area)); }
    const ShellAreaState& area(ShellArea area) const { return m_areas.at(static_cast<std::size_t>(area)); }

    struct Place
    {
        ShellArea area;
        std::size_t container;
        std::size_t view;
    };
    std::optional<Place> find(std::string_view view) const;
    std::optional<std::pair<ShellArea, std::size_t>> findContainer(std::string_view id) const;
    ShellContainer* container(std::string_view id);
    const ShellContainer* container(std::string_view id) const;
    const ShellView* view(std::string_view id) const;

    /// The view is open, and floating or in a container that is in the bar.
    bool isShown(std::string_view view) const;
    void setOpen(std::string_view view, bool open);
    /// Opens the view and everything around it, so that it can be seen.
    void reveal(std::string_view view);
    /// The active container of the area, if it is in the bar.
    const ShellContainer* activeContainer(ShellArea area) const;
    /// The area has something to show and the user wants it.
    bool isAreaShown(ShellArea area) const;
    /// Only containers in the bar, in their order.
    std::vector<const ShellContainer*> barContainers(ShellArea area) const;

    /// Clicking an activity icon: makes it active, or collapses the sidebar when it already is.
    void clickContainer(std::string_view id);
    void activate(std::string_view id);
    /// Leaves it out of the bar. False when it is the last one of the primary sidebar.
    bool hideContainer(std::string_view id);
    /// Back in the bar; if none of its views is open, all of them open.
    void showContainer(std::string_view id);
    /// Before `index` among the containers of `to` (all of them, not only those in the bar).
    void moveContainer(std::string_view id, ShellArea to, std::size_t index);
    /// One step among the neighbours in the bar.
    void moveContainerBy(std::string_view id, int direction);
    /// Into another container, before `index` of its views.
    void moveView(std::string_view view, std::string_view container, std::size_t index);
    /// All views of container `id` into `target`, before `index` of its views; `id` goes away.
    void mergeContainer(std::string_view id, std::string_view target, std::size_t index);
    /// Into a container of its own in `to`, before container `index`. Returns its id.
    std::string newContainer(std::string_view view, ShellArea to, std::size_t index);
    void toggleCollapsed(std::string_view view);
    /// In a window of its own at `box` (unscaled, from the top left of the work area).
    void floatView(std::string_view view, const ShellBox& box);
    /// Back into its container, shown.
    void dockView(std::string_view view);
    /// Floating views that are open, in their order.
    std::vector<const ShellView*> floatingViews() const;
    /// Remembers where the user moved a floating view.
    void setFloatBox(std::string_view view, const ShellBox& box);

    /// Sizes of everything in the window. `work`: the window without the menu bar.
    ShellRects rects(const ShellBox& work, const ShellMetrics& metrics) const;
    /// Header and body of each open view of the container in `box`. Side by side when
    /// `horizontal` (a panel at the bottom or top); then views do not collapse.
    static std::vector<ShellSection> sections(const ShellContainer& container, const ShellBox& box, float header,
                                              float minBody, bool horizontal);
    /// Moves the border after the `index`th section by `delta` pixels, between it and the next
    /// expanded one. `sections` as sections() gave them.
    static void resizeSections(ShellContainer& container, std::span<const ShellSection> sections, std::size_t index,
                               float delta, float minBody, bool horizontal);

  private:
    std::array<ShellAreaState, 3> m_areas;
};

} // namespace b2op::ui
