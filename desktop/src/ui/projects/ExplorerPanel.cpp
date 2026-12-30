#include "ProjectPanels.h"
#include "ModeSwitch.h"

#include "base/Strings.h"
#include "i18n/Translations.h"
#include "project/Paths.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/RichText.h"

#include <fmt/format.h>

#include <algorithm>
#include <map>

namespace b2op::ui
{

using i18n::tr;
using project::OpenProject;
using project::ProjectFile;

namespace
{

bool menuItem(const char* icon, const std::string& label, bool enabled = true, const char* shortcut = nullptr)
{
    return ImGui::MenuItem((std::string(icon) + "  " + label).c_str(), shortcut, false, enabled);
}

std::string rowId(char kind, int project, const std::string& path = {})
{
    return fmt::format("{}:{}:{}", kind, project, path);
}

} // namespace

ExplorerPanel::ExplorerPanel(ProjectUi& ui) : m_ui(ui)
{
    // Files dropped onto the window go into the folder selected here.
    m_ui.dropTarget = [this] {
        const Entry entry = parse(m_tree.selection());
        if (entry.project == 0)
            return std::pair(0, std::string());
        return std::pair(entry.project, entry.folder || entry.root ? entry.path : project::relDirname(entry.path));
    };
}

std::string ExplorerPanel::title() const
{
    return tr("sidebar.tabs.explorer");
}

const char* ExplorerPanel::icon() const
{
    return icons::kFolder;
}

ExplorerPanel::Entry ExplorerPanel::parse(const std::string& rowId)
{
    Entry entry;
    if (rowId.size() < 4 || rowId[1] != ':')
        return entry;
    const std::size_t colon = rowId.find(':', 2);
    if (colon == std::string::npos)
        return entry;
    entry.project = std::atoi(rowId.substr(2, colon - 2).c_str());
    entry.path = rowId.substr(colon + 1);
    entry.root = rowId[0] == 'p';
    entry.folder = rowId[0] == 'd';
    return entry;
}

void ExplorerPanel::draw()
{
    project::Workbench& bench = m_ui.bench();
    run::Runner& runner = m_ui.runner();
    if (bench.projects().empty())
    {
        emptyNote(tr("desktop.panels.explorerEmpty"), icons::kFolder);
        ImGui::SetCursorPosX(px(12));
        if (button(tr("projects.new") + "##new", {.icon = icons::kFilePlus, .small = true}))
            m_ui.newProject(bench.defaultWorkspace());
        ImGui::SetCursorPosX(px(12));
        if (button(tr("projects.openFolder") + "##open", {.icon = icons::kFolderOpen, .small = true}))
            m_ui.pickProjectFolder();
        return;
    }

    std::vector<TreeView::Row> rows;
    for (const std::unique_ptr<OpenProject>& open : bench.projects())
    {
        const project::Project& p = open->project();
        const int id = open->id();
        const std::string root = rowId('p', id);
        const bool rootOpen = !m_closed.contains(root);
        std::string hint;
        if (open->saveError())
            hint = tr("desktop.project.notSaved");
        else if (open->isReadOnly())
            hint = tr("image.readOnly");
        rows.push_back({.id = root,
                        .label = p.title,
                        .icon = rootOpen ? icons::kFolderOpen : icons::kFolder,
                        .depth = 0,
                        .folder = true,
                        .open = rootOpen,
                        .draggable = false,
                        .hint = hint,
                        .iconColour = id == m_ui.activeProject() ? palette().accent : 0,
                        .tooltip = base::pathToUtf8(open->folder())});
        if (!rootOpen)
            continue;

        const std::vector<std::string> targets = runner.uploadTargets(id);
        // Who runs which file: badges with the hubs' names.
        std::map<std::string, std::string> boundTo;
        for (const project::HubBinding& binding : p.hubs)
        {
            const std::string name = binding.name.empty() ? binding.chipId.substr(binding.chipId.size() > 4 ? binding.chipId.size() - 4 : 0) : binding.name;
            std::string& badge = boundTo[binding.entry];
            badge += (badge.empty() ? "" : ", ") + name;
        }

        // Folders first, then files, each sorted; children below their folder.
        std::function<void(const std::string&, int)> add = [&](const std::string& folder, int depth) {
            for (const std::string& sub : p.folders)
            {
                if (project::relDirname(sub) != folder)
                    continue;
                const std::string row = rowId('d', id, sub);
                const bool isOpen = !m_closed.contains(row);
                rows.push_back({.id = row,
                                .label = project::relBaseName(sub),
                                .icon = isOpen ? icons::kFolderOpen : icons::kFolder,
                                .depth = depth,
                                .folder = true,
                                .open = isOpen,
                                .iconColour = kindColour(project::FileKind::Folder)});
                if (isOpen)
                    add(sub, depth + 1);
            }
            for (const ProjectFile& file : p.files)
            {
                if (project::relDirname(file.path) != folder)
                    continue;
                const project::FileKind kind = project::fileKindOf(p, file);
                const auto bound = boundTo.find(file.path);
                const bool unsynced = runner.isFileUnsynced(id, file.path, targets);
                rows.push_back({.id = rowId('f', id, file.path),
                                .label = project::relBaseName(file.path),
                                .icon = kindIcon(kind),
                                .depth = depth,
                                .hint = bound == boundTo.end() ? std::string() : std::string(icons::kCpu) + " " + bound->second,
                                .iconColour = kindColour(kind),
                                .mark = unsynced ? palette().accent : 0,
                                .tooltip = unsynced ? file.path + "\n" + tr("explorer.changedSinceUpload") : file.path});
            }
        };
        add("", 1);
    }

    ImGui::BeginChild("tree", {0, 0}, ImGuiChildFlags_NavFlattened);
    ImGui::Dummy({0, px(3)});
    const TreeView::Events events = m_tree.draw("b2op-project-file", rows);
    if (!events.selected.empty())
    {
        const Entry entry = parse(events.selected);
        m_ui.setActiveProject(entry.project);
        // One click opens a file, as in the web app. The keyboard stays here, for Delete, F2 and
        // undo; a double click or Enter goes to the editor.
        if (!entry.folder && !entry.root)
            m_ui.openFile(entry.project, entry.path, false);
    }
    if (!events.activated.empty())
    {
        const Entry entry = parse(events.activated);
        m_ui.openFile(entry.project, entry.path);
    }
    if (!events.removed.empty())
    {
        const Entry entry = parse(events.removed);
        const OpenProject* open = bench.find(entry.project);
        if (open && !entry.root && !open->isReadOnly())
            m_ui.deleteEntry(entry.project, entry.path, entry.folder, events.removedForGood);
    }
    if (!events.toggled.empty())
    {
        if (!m_closed.erase(events.toggled))
            m_closed.insert(events.toggled);
    }
    if (!events.renamed.empty())
    {
        const Entry entry = parse(events.renamed);
        const std::string name(base::trim(events.newName));
        if (entry.root)
        {
            if (const OpenProject* open = bench.find(entry.project))
            {
                if (base::Result<std::filesystem::path> renamed = bench.renameProject(open->folder(), name, bench.fileActions()); !renamed)
                    m_ui.dialogs().message(tr("projects.renameFailed"), tr(renamed.error()));
            }
        }
        else
        {
            m_ui.renameEntry(entry.project, entry.path, project::relJoin(project::relDirname(entry.path), name),
                             entry.folder);
        }
    }
    if (!events.dropped.empty())
    {
        const Entry from = parse(events.dropped);
        const Entry to = parse(events.dropTarget);
        if (from.project == to.project && !from.root && from.path != to.path)
            m_ui.renameEntry(from.project, from.path, project::relJoin(to.path, project::relBaseName(from.path)),
                             from.folder);
    }
    if (!events.menu.empty())
    {
        m_menuRow = events.menu;
        m_openMenu = true;
    }
    // The empty space below the rows: the menu of the active project.
    const float rest = ImGui::GetContentRegionAvail().y;
    if (rest > 0)
    {
        ImGui::InvisibleButton("below", {std::max(1.0f, ImGui::GetContentRegionAvail().x), std::max(rest, px(24))});
        if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && m_ui.activeProject() != 0)
        {
            m_menuRow = rowId('p', m_ui.activeProject());
            m_openMenu = true;
        }
    }
    if (m_openMenu)
    {
        ImGui::OpenPopup("menu");
        m_openMenu = false;
    }
    if (ImGui::BeginPopup("menu"))
    {
        const Entry entry = parse(m_menuRow);
        if (!bench.find(entry.project))
            ImGui::CloseCurrentPopup();
        else if (entry.root)
            drawProjectMenu(entry.project);
        else if (entry.folder)
        {
            drawFolderItems(entry.project, entry.path);
            ImGui::Separator();
            const bool writable = !bench.find(entry.project)->isReadOnly();
            if (menuItem(icons::kPencil, tr("common.rename"), writable, "F2"))
                m_tree.startRename(m_menuRow, project::relBaseName(entry.path));
            drawDeleteItems(entry.project, entry.path, true);
        }
        else
            drawFileMenu(entry.project, entry.path);
        ImGui::EndPopup();
    }
    ImGui::EndChild();
}

void ExplorerPanel::drawDeleteItems(int project, const std::string& path, bool folder)
{
    const bool writable = !m_ui.bench().find(project)->isReadOnly();
    if (menuItem(icons::kTrash2, tr("common.delete"), writable, "Del"))
        m_ui.deleteEntry(project, path, folder, false);
    if (menuItem(icons::kX, tr("desktop.project.deleteForGood"), writable, "Shift+Del"))
        m_ui.deleteEntry(project, path, folder, true);
}

void ExplorerPanel::drawFolderItems(int project, const std::string& folder)
{
    const bool writable = !m_ui.bench().find(project)->isReadOnly();
    if (menuItem(icons::kFilePlus, tr("explorer.newPython"), writable))
        m_ui.newFile(project, folder, project::FileMode::Python);
    if (menuItem(icons::kBlocks, tr("explorer.newBlocks"), writable))
        m_ui.newFile(project, folder, project::FileMode::Blocks);
    if (menuItem(icons::kMonitor, tr("explorer.newScene"), writable))
        m_ui.newScene(project, folder, true);
    if (menuItem(icons::kFolderPlus, tr("explorer.newFolder"), writable))
        m_ui.newFolder(project, folder);
    if (menuItem(icons::kImport, tr("explorer.importFiles"), writable))
        m_ui.pickFilesToImport(project, folder);
}

void ExplorerPanel::drawProjectMenu(int project)
{
    project::Workbench& bench = m_ui.bench();
    run::Runner& runner = m_ui.runner();
    const OpenProject& open = *bench.find(project);
    drawFolderItems(project, "");
    ImGui::Separator();
    const bool canDevice = !runner.uploadTargets(project).empty();
    if (menuItem(icons::kPlay, tr("common.run"), !runner.runnable().empty()))
        runner.run(project);
    if (menuItem(icons::kUpload, tr("explorer.uploadChanged"), canDevice))
        runner.upload(project, false);
    if (menuItem(icons::kUpload, tr("explorer.uploadAll"), canDevice))
        runner.upload(project, true);
    if (menuItem(icons::kCpu, tr("explorer.hubsBoard")))
        showHubsDialog(m_ui, project);
    ImGui::Separator();
    if (menuItem(icons::kPencil, tr("common.renameEllipsis"), !open.isReadOnly()))
        m_ui.renameProject(open.folder());
    if (menuItem(icons::kDownload, tr("desktop.project.exportZip")))
        m_ui.exportZip(project);
    ImGui::Separator();
    if (menuItem(icons::kX, tr("desktop.project.close")))
        m_ui.closeProject(project);
}

void ExplorerPanel::drawFileMenu(int project, const std::string& path)
{
    project::Workbench& bench = m_ui.bench();
    run::Runner& runner = m_ui.runner();
    const OpenProject& open = *bench.find(project);
    const ProjectFile* file = open.project().file(path);
    if (!file)
    {
        ImGui::CloseCurrentPopup();
        return;
    }
    const bool writable = !open.isReadOnly();
    const bool canDevice = !runner.uploadTargets(project).empty() || !runner.runnable().empty();
    const bool python = !file->binary && project::foldCase(path).ends_with(".py") && !project::isSceneFile(*file);
    if (menuItem(icons::kFileText, tr("common.open")))
        m_ui.openFile(project, path);
    if (ModeSwitch::canSwitch(*file) && writable)
    {
        const bool blocks = open.project().mode(*file) == project::FileMode::Blocks;
        if (menuItem(blocks ? icons::kFileCode : icons::kBlocks, tr(blocks ? "modeSwitch.toPython" : "modeSwitch.toBlocks"), !m_ui.switchingMode()))
            m_ui.switchFileMode(project, path);
    }
    ImGui::Separator();
    if (python && menuItem(icons::kPlay, tr("explorer.runFile"), canDevice))
        runner.runFile(project, path);
    if (python && menuItem(icons::kCpu, tr("explorer.runOnHub"), writable))
        bindFile(project, path);
    if (menuItem(icons::kUpload, tr("explorer.uploadFile"), canDevice))
        runner.uploadFile(project, path);
    ImGui::Separator();
    if (menuItem(icons::kPencil, tr("common.rename"), writable, "F2"))
        m_tree.startRename(rowId('f', project, path), project::relBaseName(path));
    if (menuItem(icons::kCopy, tr("common.duplicate"), writable))
        m_ui.duplicateFile(project, path);
    ImGui::Separator();
    drawDeleteItems(project, path, false);
}

void ExplorerPanel::bindFile(int project, const std::string& path)
{
    const OpenProject* open = m_ui.bench().find(project);
    if (!open)
        return;
    device::DeviceManager& devices = m_ui.devices();
    std::vector<Dialogs::ListItem> items;
    std::set<std::string> listed;
    for (const run::Runnable& hub : m_ui.runner().runnable())
    {
        if (hub.chipId.empty())
            continue;
        const project::HubBinding* binding = open->project().binding(hub.chipId);
        items.push_back({hub.chipId, devices.label(hub.key),
                         binding ? tr("desktop.explorer.runsFile", {{"file", binding->entry}}) : std::string(),
                         binding && binding->entry == path});
        listed.insert(hub.chipId);
    }
    for (const project::HubBinding& binding : open->project().hubs)
    {
        if (listed.contains(binding.chipId))
            continue;
        items.push_back({binding.chipId, binding.name.empty() ? binding.chipId : binding.name,
                         tr("desktop.explorer.runsFile", {{"file", binding.entry}}) + " · " + tr("hubsDialog.notConnected"),
                         binding.entry == path});
    }
    if (items.empty())
    {
        m_ui.dialogs().message(tr("storage.noHubTitle"), tr("storage.noHubBody"));
        return;
    }
    m_ui.dialogs().list(tr("explorer.runOnHub"), tr("desktop.explorer.runOnHubBody", {{"file", path}}), std::move(items),
                        [this, project, path](std::optional<std::string> chip) {
                            if (!chip)
                                return;
                            const device::Session* session =
                                m_ui.devices().find(device::DeviceManager::keyOfChip(*chip));
                            m_ui.bench().change(project, [&](project::Project& p) {
                                p.bind(*chip, path, session ? session->name() : std::string());
                                return project::Outcome{};
                            });
                        });
}

} // namespace b2op::ui
