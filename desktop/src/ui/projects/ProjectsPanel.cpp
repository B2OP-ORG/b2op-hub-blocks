#include "ProjectPanels.h"

#include "base/Strings.h"
#include "i18n/Translations.h"
#include "project/Versions.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/RichText.h"

#include <imgui_internal.h>

#include <fmt/format.h>

#include <ctime>

namespace b2op::ui
{

namespace fs = std::filesystem;
using i18n::tr;

namespace
{

bool menuItem(const char* icon, const std::string& label, bool enabled = true, const char* shortcut = nullptr)
{
    return ImGui::MenuItem((std::string(icon) + "  " + label).c_str(), shortcut, false, enabled);
}

std::string formatDate(long long seconds)
{
    if (seconds <= 0)
        return {};
    const auto time = static_cast<std::time_t>(seconds);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &time);
#else
    localtime_r(&time, &local);
#endif
    return fmt::format("{:04}-{:02}-{:02} {:02}:{:02}", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
                       local.tm_hour, local.tm_min);
}

} // namespace

std::string ProjectsPanel::title() const
{
    return tr("sidebar.tabs.projects");
}

const char* ProjectsPanel::icon() const
{
    return icons::kLayoutDashboard;
}

void ProjectsPanel::draw()
{
    project::Workbench& bench = m_ui.bench();
    // Other programs change workspaces too: look again now and then while this is shown.
    if (++m_refresh % 300 == 0 || ImGui::IsWindowAppearing())
        bench.refreshListings();

    beginToolbar("projects");
    if (iconButton("new", icons::kFilePlus, tr("projects.new")))
        m_ui.newProject(bench.defaultWorkspace());
    ImGui::SameLine();
    if (iconButton("open", icons::kFolderOpen, tr("projects.openFolder")))
        m_ui.pickProjectFolder();
    ImGui::SameLine();
    if (iconButton("workspace", icons::kFolderPlus, tr("projects.openWorkspace")))
        m_ui.pickWorkspace();
    ImGui::SameLine();
    if (iconButton("zip", icons::kFileArchive, tr("projects.importZip")))
        m_ui.importZip(bench.defaultWorkspace());
    ImGui::SameLine();
    if (iconButton("hub", icons::kCpu, tr("projects.openFromHub")))
        m_ui.openFromHub();
    ImGui::SameLine();
    if (iconButton("refresh", icons::kRefreshCw, tr("common.refresh")))
        bench.refreshListings();
    endToolbar();

    ImGui::BeginChild("list", {0, 0}, ImGuiChildFlags_NavFlattened);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    // A copy: answers to menus change the list.
    const std::vector<fs::path> workspaces = bench.workspaces();
    for (const fs::path& workspace : workspaces)
        drawWorkspace(workspace);
    if (workspaces.empty())
    {
        ImGui::Dummy({0, px(6)});
        ImGui::SetCursorPosX(px(8));
        richText(
            tr("desktop.project.noWorkspaces", {{"folder", base::pathToUtf8(bench.defaultWorkspace())}}),
            {.colour = palette().dimText, .size = kSmallTextSize, .width = ImGui::GetContentRegionAvail().x - px(16)});
    }

    // Projects opened from elsewhere, newest first.
    std::vector<project::RecentProject> elsewhere;
    for (const project::RecentProject& recent : bench.recent())
    {
        if (!bench.workspaceOf(recent.folder))
            elsewhere.push_back(recent);
    }
    if (!elsewhere.empty())
    {
        ImGui::Dummy({0, px(8)});
        ImGui::SetCursorPosX(px(8));
        sectionTitle(tr("desktop.project.recent"));
        ImGui::Dummy({0, px(3)});
        for (const project::RecentProject& recent : elsewhere)
            drawProject(recent.folder, recent.title, {}, formatDate(recent.opened));
    }
    ImGui::PopStyleVar();

    if (m_openMenu == 1)
        ImGui::OpenPopup("project");
    else if (m_openMenu == 2)
        ImGui::OpenPopup("workspace");
    m_openMenu = 0;
    if (ImGui::BeginPopup("project"))
    {
        drawProjectMenu(base::pathFromUtf8(m_menuFolder));
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopup("workspace"))
    {
        const fs::path workspace = base::pathFromUtf8(m_menuWorkspace);
        if (menuItem(icons::kFilePlus, tr("projects.newHere")))
            m_ui.newProject(workspace);
        if (menuItem(icons::kFileArchive, tr("projects.importZip")))
            m_ui.importZip(workspace);
        ImGui::Separator();
        if (menuItem(icons::kStar, tr("desktop.project.makeDefault"), !bench.isDefaultWorkspace(workspace)))
            m_ui.makeDefaultWorkspace(workspace);
        if (menuItem(icons::kX, tr("projects.removeFromList")))
            bench.removeWorkspace(workspace);
        ImGui::EndPopup();
    }
    ImGui::EndChild();
}

void ProjectsPanel::drawWorkspace(const fs::path& workspace)
{
    project::Workbench& bench = m_ui.bench();
    const std::string key = base::pathToUtf8(workspace);
    const bool open = !m_closed.contains(key);
    const RowAction actions[] = {{icons::kFilePlus, tr("projects.newHere")}, {icons::kEllipsis, tr("projects.folderActions")}};
    const RowEvents events =
        listRow(("ws:" + key).c_str(), base::pathToUtf8(workspace.filename()),
                {.icon = open ? icons::kFolderOpen : icons::kFolder,
                 .iconColour = kindColour(project::FileKind::Folder),
                 .detail = key,
                 .hint = bench.isDefaultWorkspace(workspace) ? tr("desktop.project.isDefault") : std::string(),
                 .actions = actions});
    if (events.clicked && events.action < 0)
    {
        if (!m_closed.erase(key))
            m_closed.insert(key);
    }
    if (events.action == 0)
        m_ui.newProject(workspace);
    if (events.action == 1 || events.menu)
    {
        m_menuWorkspace = key;
        m_openMenu = 2;
    }
    if (!open)
        return;
    const std::vector<project::WorkspaceEntry> projects = bench.listing(workspace);
    if (projects.empty())
    {
        ImGui::Indent(px(22));
        helpText(tr("desktop.project.workspaceEmpty"));
        ImGui::Unindent(px(22));
        ImGui::Dummy({0, px(4)});
        return;
    }
    for (const project::WorkspaceEntry& entry : projects)
        drawProject(entry.folder, entry.title, entry.version, formatDate(entry.updated));
}

void ProjectsPanel::drawProject(const fs::path& folder, const std::string& title, const std::string& version,
                                const std::string& detail)
{
    project::Workbench& bench = m_ui.bench();
    const project::OpenProject* open = bench.findByFolder(folder);
    std::string hint;
    if (!version.empty() && project::projectCompat(version) == project::Compat::Newer)
        hint = tr("projects.needsVersion", {{"version", project::majorMinor(version)}});
    else if (open)
        hint = tr("desktop.project.isOpen");
    const RowEvents events = listRow(("pr:" + base::pathToUtf8(folder)).c_str(), open ? open->project().title : title,
                                     {.icon = icons::kBox,
                                      .iconColour = open ? palette().accent : 0,
                                      .detail = detail,
                                      .hint = hint,
                                      .selected = open && open->id() == m_ui.activeProject(),
                                      .depth = 1});
    if (ImGui::IsItemHovered())
        tooltip(base::pathToUtf8(folder));
    if (events.doubleClicked || (events.clicked && open))
        m_ui.openFolder(folder);
    if (events.removed)
        m_ui.deleteProject(folder, events.removedForGood);
    if (events.menu)
    {
        m_menuFolder = base::pathToUtf8(folder);
        m_openMenu = 1;
    }
}

void ProjectsPanel::drawProjectMenu(const fs::path& folder)
{
    project::Workbench& bench = m_ui.bench();
    const project::OpenProject* open = bench.findByFolder(folder);
    const bool inWorkspace = bench.workspaceOf(folder).has_value();
    if (menuItem(icons::kFolderOpen, tr("common.open")))
        m_ui.openFolder(folder);
    if (open && menuItem(icons::kX, tr("desktop.project.close")))
        m_ui.closeProject(open->id());
    ImGui::Separator();
    if (menuItem(icons::kPencil, tr("common.renameEllipsis"), !open || !open->isReadOnly()))
        m_ui.renameProject(folder);
    if (menuItem(icons::kCopy, tr("common.duplicate")))
        m_ui.duplicateProject(folder);
    for (const fs::path& workspace : bench.workspaces())
    {
        if (bench.workspaceOf(folder) == workspace)
            continue;
        const std::string name = base::pathToUtf8(workspace.filename());
        if (menuItem(icons::kCopy, tr("projects.copyToWorkspace", {{"name", name}})))
            m_ui.copyOrMove(folder, workspace, true);
        if (menuItem(icons::kMove, tr("projects.moveToWorkspace", {{"name", name}})))
            m_ui.copyOrMove(folder, workspace, false);
    }
    ImGui::Separator();
    if (!inWorkspace && menuItem(icons::kX, tr("projects.removeFromList")))
    {
        if (open)
            m_ui.closeProject(open->id());
        bench.forgetRecent(folder);
    }
    if (menuItem(icons::kTrash2, tr("common.delete"), true, "Del"))
        m_ui.deleteProject(folder, false);
    if (menuItem(icons::kX, tr("desktop.project.deleteForGood"), true, "Shift+Del"))
        m_ui.deleteProject(folder, true);
}

// ── Start page ───────────────────────────────────────────────────────────────────────────

void drawStartPage(ProjectUi& ui, unsigned dockNode, const StartActions& actions)
{
    const ImGuiDockNode* node = ImGui::DockBuilderGetNode(dockNode);
    if (!node || node->Size.x < px(200) || node->Size.y < px(200))
        return;
    const float width = std::min(node->Size.x - px(40), px(480));
    ImGui::SetNextWindowPos({node->Pos.x + (node->Size.x - width) / 2, node->Pos.y + px(40)});
    ImGui::SetNextWindowSize({width, node->Size.y - px(80)});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, 0);
    const bool visible = ImGui::Begin("##start", nullptr,
                                      ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                          ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
                                          ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::PopStyleColor();
    if (visible)
    {
        project::Workbench& bench = ui.bench();
        ImGui::PushFont(fonts().bold, ImGui::GetFontSize() * 1.4f);
        ImGui::TextUnformatted(tr("desktop.project.startTitle").c_str());
        ImGui::PopFont();
        // Buttons in a row, as many as fit.
        const float right = ImGui::GetContentRegionAvail().x;
        float used = 0;
        const auto section = [&](const char* key) {
            ImGui::Dummy({0, px(10)});
            sectionTitle(tr(key));
            ImGui::Dummy({0, px(3)});
            used = 0;
        };
        const auto action = [&](const char* id, const std::string& label, const ButtonLook& look) {
            const float needed = buttonWidth(label, look);
            const float gap = ImGui::GetStyle().ItemSpacing.x;
            if (used > 0 && used + gap + needed <= right)
            {
                ImGui::SameLine();
                used += gap + needed;
            }
            else
                used = needed;
            return button(label + "##start-" + id, look);
        };
        section("desktop.project.startLearn");
        if (action("guide", tr("docs.guideGroups.startHere"), {.kind = ButtonKind::Primary, .icon = icons::kBookOpen}))
            actions.gettingStarted();
        if (action("connect", tr("desktop.commands.connect"), {.icon = icons::kPlug}))
            actions.connect();
        if (action("examples", tr("sidebar.tabs.examples"), {.icon = icons::kLightbulb}))
            actions.examples();
        if (action("setup", tr("desktop.setup.command"), {.kind = ButtonKind::Muted, .icon = icons::kWrench}))
            actions.checkSetup();
        section("desktop.project.startNew");
        if (action("blocks", tr("desktop.project.startBlocks"), {.icon = icons::kBlocks}))
            ui.newProject(bench.defaultWorkspace(), project::FileMode::Blocks);
        if (action("python", tr("desktop.project.startPython"), {.icon = icons::kFileCode}))
            ui.newProject(bench.defaultWorkspace(), project::FileMode::Python);
        section("desktop.project.startOpen");
        if (action("open", tr("projects.openFolder"), {.icon = icons::kFolderOpen}))
            ui.pickProjectFolder();
        if (action("zip", tr("projects.importZip"), {.kind = ButtonKind::Muted, .icon = icons::kFileArchive}))
            ui.importZip(bench.defaultWorkspace());
        if (action("hub", tr("projects.openFromHub"), {.kind = ButtonKind::Muted, .icon = icons::kCpu}))
            ui.openFromHub();
        ImGui::Dummy({0, px(2)});
        helpText(tr("desktop.project.startBody"));
        if (!bench.recent().empty())
        {
            ImGui::Dummy({0, px(14)});
            sectionTitle(tr("desktop.project.recent"));
            ImGui::Dummy({0, px(4)});
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
            const std::vector<project::RecentProject> recent = bench.recent();
            for (const project::RecentProject& entry : recent)
            {
                const RowEvents events =
                    listRow(("recent:" + base::pathToUtf8(entry.folder)).c_str(), entry.title,
                            {.icon = icons::kBox, .detail = base::pathToUtf8(entry.folder), .hint = formatDate(entry.opened)});
                if (events.clicked)
                    ui.openFolder(entry.folder);
            }
            ImGui::PopStyleVar();
        }
    }
    ImGui::End();
}

} // namespace b2op::ui
