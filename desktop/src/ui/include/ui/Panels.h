#pragma once

#include "undo/Store.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace b2op::settings
{
class Settings;
}

namespace b2op::ui
{

/// Where a panel is in the default layout.
enum class PanelPlace
{
    Left,
    LeftBottom,
    Bottom,
    Right,
};

/// What the tab or title bar of a panel shows besides its icon.
enum class PanelLabel
{
    /// The name, unless the panel shares its tab bar with other windows.
    Auto,
    IconOnly,
    Name,
};

/// A dockable window with one task: files, devices, console, ….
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
    virtual PanelPlace place() const = 0;
    virtual bool canClose() const { return true; }
    /// Draws the content; the window is already there.
    virtual void draw() = 0;
    /// It is not drawn any more: closed, or behind another tab. Stop what only serves to be
    /// looked at.
    virtual void hidden() {}
    /// What the undo command acts on while this has the focus; null: nothing.
    virtual std::shared_ptr<undo::Scope> undoScope() { return nullptr; }
};

/// All panels. They are added at the start, and from then on the user decides which are open.
class PanelRegistry
{
  public:
    /// The labels of the panels are settings.
    PanelRegistry(settings::Settings& settings, undo::Store& undo) : m_settings(settings), m_undo(undo) {}

    struct Entry
    {
        std::unique_ptr<Panel> panel;
        bool open = true;
        bool focus = false;
        bool visible = false;
        /// Dock node for its first appearance in a layout saved before it existed; 0: none.
        unsigned dock = 0;
    };

    void add(std::unique_ptr<Panel> panel);
    const std::vector<Entry>& all() const { return m_entries; }

    bool isOpen(std::string_view id) const;
    void setOpen(std::string_view id, bool open);
    /// Opens a panel if needed and brings it to the front.
    void show(std::string_view id);
    void openAll();
    /// After a layout was loaded: panels it does not know go beside others of their place.
    void placeNewPanels();

    PanelLabel label(std::string_view id) const;
    void setLabel(std::string_view id, PanelLabel label);

    void draw();
    /// Nothing is drawn for a while, because the window is minimised.
    void hideAll();

    /// Name of the panel's ImGui window. Only the id counts for ImGui, so a translated title
    /// does not lose the layout.
    static std::string windowName(const Panel& panel);

  private:
    Entry* find(std::string_view id);
    /// Only the icon on its tab or title bar, now.
    bool showsIconOnly(const Panel& panel) const;
    /// Right after Begin(): the menu of the panel's tab or title bar, and its name as a tooltip
    /// where it is not shown.
    void drawTabExtras(const Panel& panel, bool iconOnly);

    settings::Settings& m_settings;
    undo::Store& m_undo;
    std::vector<Entry> m_entries;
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

    /// The area that everything is docked in. Once per frame, before the panels.
    void draw();
    /// Where editors go.
    unsigned centralNode() const;

  private:
    void buildDefault(unsigned dockspace);

    PanelRegistry& m_panels;
    bool m_build = true;
};

} // namespace b2op::ui
