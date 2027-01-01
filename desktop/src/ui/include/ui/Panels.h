#pragma once

#include "ui/ShellModel.h"
#include "undo/Store.h"

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace b2op::settings
{
class Settings;
}

namespace b2op::ui
{

/// What the tab of a panel's container shows besides its icon, in the secondary sidebar and
/// the panel.
enum class PanelLabel
{
    /// The names, while all tabs fit.
    Auto,
    IconOnly,
    Name,
};

/// A view with one task: files, devices, console, …. It lives in a container of the shell.
class Panel
{
  public:
    virtual ~Panel() = default;
    Panel() = default;
    Panel(const Panel&) = delete;
    Panel& operator=(const Panel&) = delete;

    /// Stable: names the panel in the saved layout.
    virtual std::string id() const = 0;
    virtual std::string title() const = 0;
    virtual const char* icon() const = 0;
    /// Its area in the default layout.
    virtual ShellArea place() const = 0;
    /// The panel whose container it shares in the default layout; empty: one of its own.
    virtual std::string joins() const { return {}; }
    virtual bool canClose() const { return true; }
    /// Draws the content; the window is already there.
    virtual void draw() = 0;
    /// It is not drawn any more: closed, or behind another tab. Stop what only serves to be
    /// looked at.
    virtual void hidden() {}
    /// What the undo command acts on while this has the focus; null: nothing.
    virtual std::shared_ptr<undo::Scope> undoScope() { return nullptr; }
};

/// All panels, and the shell that shows them: activity bar, sidebars, panel. They are added at
/// the start, and from then on the user decides which are open and where they are.
class PanelRegistry
{
  public:
    /// The labels of the panels are settings, as are the side of the primary sidebar and the
    /// place of the panel.
    PanelRegistry(settings::Settings& settings, undo::Store& undo) : m_settings(settings), m_undo(undo) {}

    struct Entry
    {
        std::unique_ptr<Panel> panel;
        bool focus = false;
        bool visible = false;
        /// Drawn as a floating window in the last frame.
        bool floating = false;
    };

    void add(std::unique_ptr<Panel> panel);
    const std::vector<Entry>& all() const { return m_entries; }
    const Panel* find(std::string_view id) const;

    /// Open, in a container that is in its bar. It may still be behind another container.
    bool isOpen(std::string_view id) const;
    void setOpen(std::string_view id, bool open);
    /// Opens a panel if needed, brings it to the front and gives it the focus.
    void show(std::string_view id);

    ShellModel& model() { return m_model; }
    const ShellModel& model() const { return m_model; }
    /// The views as added, for ShellModel::defaults() and normalise().
    std::vector<KnownView> knownViews() const;
    /// Back to the default arrangement, with all panels open.
    void reset();
    /// Shows or hides an area. Shown only if it has a container to show.
    void toggleArea(ShellArea area);
    bool isAreaShown(ShellArea area) const { return m_model.isAreaShown(area); }
    void toggleMaximised();
    /// Gives the focus to the first panel of the area's container in front, opening it if needed.
    void focusArea(ShellArea area);
    /// In a window of its own over the editors, where it was last, or in the middle.
    void floatView(std::string_view id);
    void dockView(std::string_view id);
    /// The primary sidebar to the other side.
    void switchSide();

    PanelLabel label(std::string_view id) const;
    void setLabel(std::string_view id, PanelLabel label);

    /// Once per frame before anything is drawn: where everything goes.
    void layout();
    const ShellRects& rects() const { return m_rects; }
    /// The shell and the panels in it.
    void draw();
    /// Nothing is drawn for a while, because the window is minimised.
    void hideAll();
    /// A container or a panel is being dragged to another place.
    bool isDragging() const { return m_drag.active; }

    /// The gear at the bottom of the activity bar.
    std::function<void()> openSettings;

    /// Name of the panel's ImGui window. Only the id counts for ImGui, so a translated title
    /// does not lose anything.
    static std::string windowName(const Panel& panel);

  private:
    Entry* entry(std::string_view id);
    ShellMetrics metrics() const;
    /// Title and icon of a container: those of its first view.
    std::string containerTitle(const ShellContainer& container) const;
    const char* containerIcon(const ShellContainer& container) const;
    /// The views of a container can all be hidden: it is not the last of the primary sidebar.
    bool canEmpty(const ShellContainer& container) const;

    void drawActivityBar();
    void drawArea(ShellArea area);
    /// Title of the primary sidebar, or the tabs of the others. Returns its height.
    float drawHeader(ShellArea area, const ShellBox& box);
    void drawTabs(ShellArea area, const ShellBox& box);
    /// `dropBox`: where a drop goes among its views.
    void drawSections(ShellArea area, const ShellContainer& container, const ShellBox& box, const ShellBox& dropBox);
    void drawEdge(ShellArea area, const ShellBox& box);
    void drawViews();
    void drawMenu();

    struct Drag
    {
        enum class What
        {
            None,
            Container,
            View,
        };
        What what = What::None;
        std::string id;
        /// The mouse moved far enough with the button down.
        bool active = false;
        /// A floating panel's window, moved by its title bar: ImGui moves it, a drop docks it.
        bool window = false;
    };
    /// Where a drag may end, collected while the frame is drawn.
    struct DropZone
    {
        enum class Kind
        {
            /// Activity bar or tabs: containers, before or after one of them.
            Bar,
            /// The views of a container.
            Views,
            /// A hidden or empty area, at the edge of the window.
            Area,
            /// The editors: the panel floats there.
            Float,
        };
        struct Item
        {
            std::string id;
            float from = 0;
            float to = 0;
        };
        Kind kind = Kind::Bar;
        ShellArea area = ShellArea::Primary;
        ShellBox box;
        /// Views: the container they belong to.
        std::string container;
        /// The items go from left to right; else from top to bottom.
        bool horizontal = false;
        /// Containers or views along the zone, in their order.
        std::vector<Item> items;
    };
    /// Right after an item that can be dragged: the drag begins once the mouse moved far enough.
    void dragSource(Drag::What what, const std::string& id);
    void addEdgeZones();
    /// The work area: the window without the menu bar.
    ShellBox workBox() const;
    /// Where a panel floats when it is dropped with the mouse at `mouse`, in screen pixels.
    ShellBox floatBoxAt(std::string_view id, float mouseX, float mouseY) const;
    /// The panel a drag would float, if it can.
    std::string floatable() const;
    void drawFloating();
    /// Drop indicator, the label at the mouse, and the drop itself.
    void drawDrag();
    /// Before which item the drop goes, for the mouse at `along`.
    static std::size_t dropSlot(const DropZone& zone, float along);
    /// The slot as an index among all containers of the area, or all views of the container.
    std::size_t dropIndex(const DropZone& zone, std::size_t slot) const;
    void drop(const DropZone& zone, std::size_t index);

    struct Menu
    {
        enum class Kind
        {
            None,
            Activity,
            Area,
            Container,
            View,
        };
        Kind kind = Kind::None;
        ShellArea area = ShellArea::Primary;
        std::string id;
    };
    void openMenu(Menu menu);
    void containerItems(const std::string& id, bool inActivityBar);
    void areaItems(ShellArea area);
    void viewItems(const std::string& id);

    settings::Settings& m_settings;
    undo::Store& m_undo;
    std::vector<Entry> m_entries;
    ShellModel m_model;
    ShellRects m_rects;
    /// The views to draw in this frame and their places.
    std::vector<std::pair<std::string, ShellBox>> m_frameViews;
    /// Panels drawn in this frame, docked or floating.
    std::set<std::string, std::less<>> m_drawn;
    Menu m_menu;
    Drag m_drag;
    std::vector<DropZone> m_zones;
    /// Edge being dragged: the size the mouse asks for, before the minimum.
    float m_edgeWanted = 0;
    /// Its stored size when the drag began.
    float m_edgeStart = 0;
};

/// For the next window: docked, it has one button to close it, on its tab. With scrollingTabs,
/// the tabs where it is docked keep their full width and scroll; drawTabScrollbar() shows how far.
void useTabCloseButtonsOnly(bool scrollingTabs = false);

/// The arrangement of panels and editors, kept between sessions.
class DockLayout
{
  public:
    explicit DockLayout(PanelRegistry& panels) : m_panels(panels) {}

    /// Call before the first frame. False if the text is not a layout of this version; then
    /// the default one is used.
    bool load(std::string_view text);
    std::string save() const;
    /// Back to the default, with all panels open.
    void reset();

    /// The area that the editors are docked in. Once per frame, after PanelRegistry::layout().
    void draw();
    /// Where editors go.
    unsigned centralNode() const;

  private:
    void buildDefault(unsigned dockspace);

    PanelRegistry& m_panels;
    bool m_build = true;
};

} // namespace b2op::ui
