#include "ui/Panels.h"

#include "base/Strings.h"
#include "settings/Schema.h"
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
constexpr std::string_view kLayoutHeader = "; b2op-layout 3";
constexpr std::string_view kShellPrefix = "; shell ";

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
    m_model.normalise(knownViews());
}

PanelRegistry::Entry* PanelRegistry::entry(std::string_view id)
{
    const auto found = std::ranges::find_if(m_entries, [&](const Entry& e) { return e.panel->id() == id; });
    return found == m_entries.end() ? nullptr : &*found;
}

const Panel* PanelRegistry::find(std::string_view id) const
{
    const auto found = std::ranges::find_if(m_entries, [&](const Entry& e) { return e.panel->id() == id; });
    return found == m_entries.end() ? nullptr : found->panel.get();
}

std::vector<KnownView> PanelRegistry::knownViews() const
{
    std::vector<KnownView> views;
    for (const Entry& e : m_entries)
        views.push_back({.id = e.panel->id(), .area = e.panel->place(), .joins = e.panel->joins()});
    return views;
}

bool PanelRegistry::isOpen(std::string_view id) const
{
    return m_model.isShown(id);
}

void PanelRegistry::setOpen(std::string_view id, bool open)
{
    const Panel* panel = find(id);
    if (!panel || isOpen(id) == open || (!open && !panel->canClose()))
        return;
    if (open)
        show(id);
    else
        m_model.setOpen(id, false);
    ImGui::MarkIniSettingsDirty();
}

void PanelRegistry::show(std::string_view id)
{
    Entry* e = entry(id);
    if (!e)
        return;
    m_model.reveal(id);
    e->focus = true;
    ImGui::MarkIniSettingsDirty();
}

void PanelRegistry::reset()
{
    m_model = ShellModel::defaults(knownViews());
    ImGui::MarkIniSettingsDirty();
}

void PanelRegistry::toggleArea(ShellArea area)
{
    ShellAreaState& state = m_model.area(area);
    state.visible = !m_model.isAreaShown(area);
    if (state.visible && !m_model.activeContainer(area))
    {
        const std::vector<const ShellContainer*> bar = m_model.barContainers(area);
        if (!bar.empty())
            state.active = bar.front()->id;
    }
    ImGui::MarkIniSettingsDirty();
}

void PanelRegistry::toggleMaximised()
{
    ShellAreaState& panel = m_model.area(ShellArea::Panel);
    panel.maximised = !panel.maximised;
    if (panel.maximised && !m_model.isAreaShown(ShellArea::Panel))
        toggleArea(ShellArea::Panel);
    ImGui::MarkIniSettingsDirty();
}

void PanelRegistry::switchSide()
{
    const bool left = m_settings.get(settings::kSidebarSide) == "left";
    m_settings.set(settings::kSidebarSide, left ? "right" : "left");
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

std::string PanelRegistry::windowName(const Panel& panel)
{
    return std::string(panel.icon()) + "  " + panel.title() + windowId(panel);
}

void PanelRegistry::hideAll()
{
    for (Entry& e : m_entries)
    {
        if (std::exchange(e.visible, false))
            e.panel->hidden();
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
    std::optional<ShellModel> model;
    for (const std::string_view line : lines)
    {
        if (!line.starts_with(kShellPrefix))
            continue;
        const base::Json json = base::Json::parse(line.substr(kShellPrefix.size()), nullptr, false);
        model = ShellModel::fromJson(json);
    }
    if (model)
    {
        model->normalise(m_panels.knownViews());
        m_panels.model() = std::move(*model);
    }
    else
        m_panels.reset();
    // Otherwise a window that the text does not know keeps its place from before.
    ImGui::ClearIniSettings();
    ImGui::LoadIniSettingsFromMemory(text.data(), text.size());
    m_build = false;
    return true;
}

std::string DockLayout::save() const
{
    std::string text(kLayoutHeader);
    text += '\n';
    text.append(kShellPrefix).append(m_panels.model().toJson().dump()) += '\n';
    return text + '\n' + ImGui::SaveIniSettingsToMemory();
}

void DockLayout::reset()
{
    m_panels.reset();
    m_build = true;
    ImGui::MarkIniSettingsDirty();
}

void DockLayout::draw()
{
    const ImGuiID dockspace = dockspaceId();
    const ShellBox& box = m_panels.rects().editors;
    // A maximised panel covers the editors: they stay docked, but nothing of them is drawn.
    const bool covered = box.width() < 1 || box.height() < 1;
    ImGui::SetNextWindowPos({box.x0, box.y0});
    ImGui::SetNextWindowSize({std::max(box.width(), 1.0f), std::max(box.height(), 1.0f)});
    ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::Begin("###shell:editors", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleVar(3);
    // A layout file without our dockspace is as good as none.
    if (m_build || !ImGui::DockBuilderGetNode(dockspace))
        buildDefault(dockspace);
    m_build = false;
    // Where nothing is docked, the window's background shows.
    ImGui::DockSpace(dockspace, {0, 0},
                     ImGuiDockNodeFlags_PassthruCentralNode | (covered ? ImGuiDockNodeFlags_KeepAliveOnly : 0));
    ImGui::End();
}

unsigned DockLayout::centralNode() const
{
    const ImGuiDockNode* node = ImGui::DockBuilderGetCentralNode(dockspaceId());
    return node ? node->ID : dockspaceId();
}

void DockLayout::buildDefault(unsigned dockspace)
{
    const ShellBox& box = m_panels.rects().editors;
    ImGui::DockBuilderRemoveNode(dockspace);
    ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspace, {std::max(box.width(), 1.0f), std::max(box.height(), 1.0f)});
    ImGui::DockBuilderFinish(dockspace);
}

} // namespace b2op::ui
