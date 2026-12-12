#include "ui/Panels.h"

#include "base/Strings.h"
#include "ui/Look.h"

#include <imgui_internal.h>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace b2op::ui
{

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

std::string PanelRegistry::windowName(const Panel& panel)
{
    return std::string(panel.icon()) + "  " + panel.title() + "###panel:" + panel.id();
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
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
        const bool visible = ImGui::Begin(windowName(*entry.panel).c_str(), entry.panel->canClose() ? &open : nullptr,
                                          ImGuiWindowFlags_NoCollapse);
        ImGui::PopStyleVar();
        setVisible(entry, visible);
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

void useTabCloseButtonsOnly()
{
    // ImGui would add a second button at the right edge that closes the visible tab.
    ImGuiWindowClass look;
    look.DockNodeFlagsOverrideSet = ImGuiDockNodeFlags_NoCloseButton | ImGuiDockNodeFlags_NoWindowMenuButton;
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
    ImGui::LoadIniSettingsFromMemory(text.data(), text.size());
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
    ImGuiID rightBottom = 0;
    ImGuiID left = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Left, side, nullptr, &centre);
    ImGuiID right = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Right, side / (1 - side), nullptr, &centre);
    const ImGuiID bottom = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Down, share(px(190), size.y), nullptr, &centre);
    leftBottom = ImGui::DockBuilderSplitNode(left, ImGuiDir_Down, 0.4f, nullptr, &left);
    rightBottom = ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, 0.45f, nullptr, &right);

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
        case PanelPlace::RightBottom:
            node = rightBottom;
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
