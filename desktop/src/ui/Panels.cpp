#include "ui/Panels.h"

#include "base/Strings.h"
#include "i18n/Translations.h"
#include "settings/Schema.h"
#include "ui/Look.h"
#include "ui/Widgets.h"

#include <imgui_internal.h>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace b2op::ui
{

using i18n::tr;

namespace
{

/// Raise this when the default layout or the panels change so much that an old layout makes no
/// sense any more.
constexpr std::string_view kLayoutHeader = "; b2op-layout 2";
constexpr std::string_view kClosedPrefix = "; closed ";

ImGuiID dockspaceId()
{
    return ImHashStr("b2op-dockspace");
}

std::string windowId(const Panel& panel)
{
    return "###panel:" + panel.id();
}

std::string labelPath(std::string_view id)
{
    return std::string(settings::kPanelLabels) + '.' + std::string(id);
}

settings::ChoiceSetting labelSetting(const std::string& path)
{
    return {path, settings::values::kPanelLabel[0], settings::values::kPanelLabel};
}

} // namespace

// ── PanelRegistry ────────────────────────────────────────────────────────────────────────

void PanelRegistry::add(std::unique_ptr<Panel> panel)
{
    if (find(panel->id()))
        throw std::logic_error("two panels are called " + panel->id());
    m_entries.push_back({std::move(panel)});
}

PanelRegistry::Entry* PanelRegistry::find(std::string_view id)
{
    const auto found = std::ranges::find_if(m_entries, [&](const Entry& e) { return e.panel->id() == id; });
    return found == m_entries.end() ? nullptr : &*found;
}

bool PanelRegistry::isOpen(std::string_view id) const
{
    return std::ranges::any_of(m_entries, [&](const Entry& e) { return e.open && e.panel->id() == id; });
}

void PanelRegistry::setOpen(std::string_view id, bool open)
{
    Entry* entry = find(id);
    if (!entry || entry->open == open || (!open && !entry->panel->canClose()))
        return;
    entry->open = open;
    entry->focus = open;
    ImGui::MarkIniSettingsDirty();
}

void PanelRegistry::show(std::string_view id)
{
    setOpen(id, true);
    if (Entry* entry = find(id))
        entry->focus = true;
}

void PanelRegistry::openAll()
{
    for (Entry& entry : m_entries)
        entry.open = true;
}

void PanelRegistry::placeNewPanels()
{
    const auto saved = [](const Entry& entry) { return ImGui::FindWindowSettingsByID(ImHashStr(windowId(*entry.panel).c_str())); };
    for (Entry& entry : m_entries)
    {
        entry.dock = 0;
        if (saved(entry))
            continue;
        for (const Entry& other : m_entries)
        {
            const ImGuiWindowSettings* settings = saved(other);
            if (settings && settings->DockId != 0 && other.panel->place() == entry.panel->place() && entry.dock == 0)
                entry.dock = settings->DockId;
        }
    }
}

PanelLabel PanelRegistry::label(std::string_view id) const
{
    const std::string path = labelPath(id);
    const std::string_view value = m_settings.get(labelSetting(path));
    if (value == "icon")
        return PanelLabel::IconOnly;
    if (value == "name")
        return PanelLabel::Name;
    return PanelLabel::Auto;
}

void PanelRegistry::setLabel(std::string_view id, PanelLabel label)
{
    const std::string path = labelPath(id);
    switch (label)
    {
    case PanelLabel::Auto:
        m_settings.reset(path);
        break;
    case PanelLabel::IconOnly:
        m_settings.set(labelSetting(path), "icon");
        break;
    case PanelLabel::Name:
        m_settings.set(labelSetting(path), "name");
        break;
    }
}

bool PanelRegistry::showsIconOnly(const Panel& panel) const
{
    switch (label(panel.id()))
    {
    case PanelLabel::IconOnly:
        return true;
    case PanelLabel::Name:
        return false;
    case PanelLabel::Auto:
        break;
    }
    // As the tab bar was in the last frame: ImGui takes windows that are gone out of it.
    const ImGuiWindow* window = ImGui::FindWindowByID(ImHashStr(windowId(panel).c_str()));
    return window && window->DockIsActive && window->DockNode && window->DockNode->Windows.Size > 1;
}

std::string PanelRegistry::windowName(const Panel& panel)
{
    return std::string(panel.icon()) + "  " + panel.title() + windowId(panel);
}

void PanelRegistry::drawTabExtras(const Panel& panel, bool iconOnly)
{
    if (iconOnly)
        tooltip(panel.title());
    // ImGui's own context menu helpers ignore the tab of a panel that is behind another.
    if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right))
        ImGui::OpenPopup("tab-menu");
    if (!ImGui::BeginPopup("tab-menu"))
        return;
    const PanelLabel current = label(panel.id());
    const auto choice = [&](PanelLabel value, std::string_view key) {
        if (ImGui::MenuItem(tr(key).c_str(), nullptr, current == value))
            setLabel(panel.id(), value);
    };
    ImGui::TextDisabled("%s", tr("desktop.panels.label").c_str());
    choice(PanelLabel::Auto, "desktop.panels.labelAuto");
    choice(PanelLabel::IconOnly, "desktop.panels.labelIcon");
    choice(PanelLabel::Name, "desktop.panels.labelName");
    if (panel.canClose())
    {
        ImGui::Separator();
        if (ImGui::MenuItem(tr("desktop.panels.close").c_str()))
            setOpen(panel.id(), false);
    }
    ImGui::EndPopup();
}

void PanelRegistry::draw()
{
    const auto setVisible = [](Entry& entry, bool visible) {
        if (entry.visible && !visible)
            entry.panel->hidden();
        entry.visible = visible;
    };
    for (Entry& entry : m_entries)
    {
        if (!entry.open)
        {
            setVisible(entry, false);
            continue;
        }
        if (entry.focus)
            ImGui::SetNextWindowFocus();
        entry.focus = false;
        ImGui::SetNextWindowSizeConstraints({px(140), px(90)}, {FLT_MAX, FLT_MAX});
        useTabCloseButtonsOnly();
        bool open = true;
        const Panel& panel = *entry.panel;
        const bool iconOnly = showsIconOnly(panel);
        const std::string name = iconOnly ? panel.icon() + windowId(panel) : windowName(panel);
        const bool closeButton = panel.canClose() && m_settings.get(settings::kPanelCloseButtons);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
        if (entry.dock)
            ImGui::SetNextWindowDockID(std::exchange(entry.dock, 0), ImGuiCond_Always);
        // Focus would bring the last panel to the front of its tab bar; show() focuses on purpose.
        const bool visible = ImGui::Begin(name.c_str(), closeButton ? &open : nullptr,
                                          ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoFocusOnAppearing);
        ImGui::PopStyleVar();
        drawTabExtras(panel, iconOnly);
        setVisible(entry, visible);
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows))
            m_undo.focus(entry.panel->undoScope());
        if (visible)
            entry.panel->draw();
        ImGui::End();
        if (!open)
        {
            entry.open = false;
            ImGui::MarkIniSettingsDirty();
        }
    }
}

void PanelRegistry::hideAll()
{
    for (Entry& entry : m_entries)
    {
        if (std::exchange(entry.visible, false))
            entry.panel->hidden();
    }
}

void useTabCloseButtonsOnly(bool scrollingTabs)
{
    // ImGui would add a second button at the right edge that closes the visible tab.
    ImGuiWindowClass look;
    look.DockNodeFlagsOverrideSet = ImGuiDockNodeFlags_NoCloseButton | ImGuiDockNodeFlags_NoWindowMenuButton;
    // Our own flag, see third_party/CMakeLists.txt.
    if (scrollingTabs)
        look.DockNodeFlagsOverrideSet |= ImGuiDockNodeFlags_TabBarScrollNoButtons_;
    ImGui::SetNextWindowClass(&look);
}

// ── DockLayout ───────────────────────────────────────────────────────────────────────────

bool DockLayout::load(std::string_view text)
{
    const std::vector<std::string_view> lines = base::splitLines(text);
    if (lines.empty() || lines.front() != kLayoutHeader)
        return false;
    for (const std::string_view line : lines)
    {
        if (!line.starts_with(kClosedPrefix))
            continue;
        for (const std::string_view id : base::split(line.substr(kClosedPrefix.size()), ' '))
            m_panels.setOpen(id, false);
    }
    // Otherwise a window that the text does not know keeps its place from before.
    ImGui::ClearIniSettings();
    ImGui::LoadIniSettingsFromMemory(text.data(), text.size());
    m_panels.placeNewPanels();
    m_build = false;
    return true;
}

std::string DockLayout::save() const
{
    std::string text(kLayoutHeader);
    text += '\n';
    std::string closed;
    for (const PanelRegistry::Entry& entry : m_panels.all())
    {
        if (!entry.open)
            closed += (closed.empty() ? "" : " ") + entry.panel->id();
    }
    if (!closed.empty())
        text.append(kClosedPrefix).append(closed) += '\n';
    return text + '\n' + ImGui::SaveIniSettingsToMemory();
}

void DockLayout::reset()
{
    m_panels.openAll();
    m_build = true;
    ImGui::MarkIniSettingsDirty();
}

void DockLayout::draw()
{
    const ImGuiID dockspace = dockspaceId();
    // A layout file without our dockspace is as good as none.
    if (m_build || !ImGui::DockBuilderGetNode(dockspace))
        buildDefault(dockspace);
    m_build = false;
    // Where nothing is docked, the window's background shows.
    ImGui::DockSpaceOverViewport(dockspace, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);
}

unsigned DockLayout::centralNode() const
{
    const ImGuiDockNode* node = ImGui::DockBuilderGetCentralNode(dockspaceId());
    return node ? node->ID : dockspaceId();
}

void DockLayout::buildDefault(unsigned dockspace)
{
    const ImVec2 size = ImGui::GetMainViewport()->WorkSize;
    ImGui::DockBuilderRemoveNode(dockspace);
    ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspace, size);

    // Fixed sizes in ordinary windows, and a share of it in small ones.
    const auto share = [](float wanted, float whole) { return std::clamp(wanted / std::max(whole, 1.0f), 0.1f, 0.3f); };
    const float side = share(px(270), size.x);
    ImGuiID centre = dockspace;
    ImGuiID leftBottom = 0;
    ImGuiID left = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Left, side, nullptr, &centre);
    ImGuiID right = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Right, side / (1 - side), nullptr, &centre);
    const ImGuiID bottom = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Down, share(px(190), size.y), nullptr, &centre);
    leftBottom = ImGui::DockBuilderSplitNode(left, ImGuiDir_Down, 0.31f, nullptr, &left);

    for (const PanelRegistry::Entry& entry : m_panels.all())
    {
        ImGuiID node = left;
        switch (entry.panel->place())
        {
        case PanelPlace::Left:
            break;
        case PanelPlace::LeftBottom:
            node = leftBottom;
            break;
        case PanelPlace::Bottom:
            node = bottom;
            break;
        case PanelPlace::Right:
            node = right;
            break;
        }
        const std::string name = PanelRegistry::windowName(*entry.panel);
        ImGui::DockBuilderDockWindow(name.c_str(), node);
        // The panel added first is in front, also when the others appear before it.
        if (ImGuiDockNode* dock = ImGui::DockBuilderGetNode(node); dock && dock->SelectedTabId == 0)
            dock->SelectedTabId = ImHashStr("#TAB", 0, ImHashStr(name.c_str()));
    }
    ImGui::DockBuilderFinish(dockspace);
}

} // namespace b2op::ui
