#include "ProjectUi.h"
#include "projects/remote/RemoteEditor.h"
#include "projects/remote/RemoteWidgets.h"
#include "remote/Edit.h"
#include "live/Trust.h"
#include "remote/Inputs.h"
#include "projects/scene/SceneEditorState.h"
#include "scene/Codegen.h"
#include "scene/Model.h"
#include "programs/Programs.h"
#include "editor/LanguageUi.h"

#include "FileDocument.h"
#include "ModeSwitch.h"
#include "base/BuildInfo.h"
#include "base/Files.h"
#include "base/Log.h"
#include "base/Strings.h"
#include "i18n/Translations.h"
#include "project/ErrorKeys.h"
#include "project/Folder.h"
#include "project/Paths.h"
#include "project/Zip.h"
#include "settings/Schema.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/RichText.h"
#include "ui/Widgets.h"

#include <fmt/format.h>

#include <algorithm>
#include <set>

namespace b2op::ui
{

namespace fs = std::filesystem;
using i18n::tr;
using project::Compat;
using project::FileKind;
using project::OpenProject;
using project::Workbench;

// ── Kinds of files ───────────────────────────────────────────────────────────────────────

const char* kindIcon(FileKind kind)
{
    switch (kind)
    {
    case FileKind::Python:
    case FileKind::Source:
        return icons::kFileCode;
    case FileKind::Blocks:
        return icons::kBlocks;
    case FileKind::Scene:
        return icons::kMonitor;
    case FileKind::Remote:
        return icons::kGamepad2;
    case FileKind::Image:
        return icons::kFileImage;
    case FileKind::Folder:
        return icons::kFolder;
    case FileKind::Mpy:
        return icons::kFileBox;
    case FileKind::Json:
        return icons::kFileBraces;
    case FileKind::Text:
        return icons::kFileText;
    case FileKind::Spreadsheet:
        return icons::kFileSpreadsheet;
    case FileKind::Config:
        return icons::kFileCog;
    case FileKind::Audio:
        return icons::kFileMusic;
    case FileKind::Video:
        return icons::kFilePlay;
    case FileKind::Archive:
        return icons::kFileArchive;
    case FileKind::Binary:
        return icons::kFileDigit;
    case FileKind::Font:
        return icons::kFileType;
    case FileKind::Script:
        return icons::kFileTerminal;
    case FileKind::Certificate:
        return icons::kFileLock;
    case FileKind::File:
        break;
    }
    return icons::kFile;
}

ImU32 kindColour(FileKind kind)
{
    const auto rgb = [](unsigned value) { return IM_COL32(value >> 16, (value >> 8) & 0xff, value & 0xff, 0xff); };
    switch (kind)
    {
    case FileKind::Python:
        return palette().accent;
    case FileKind::Blocks:
    case FileKind::Folder:
        return rgb(0xd97706);
    case FileKind::Scene:
        return rgb(0x7c3aed);
    case FileKind::Remote:
        return rgb(0xdb2777);
    case FileKind::Image:
        return rgb(0x0d9488);
    case FileKind::Mpy:
        return rgb(0x0891b2);
    case FileKind::Json:
        return rgb(0xca8a04);
    case FileKind::Spreadsheet:
        return rgb(0x16a34a);
    case FileKind::Config:
    case FileKind::Source:
        return rgb(0x64748b);
    case FileKind::Audio:
        return rgb(0xe11d48);
    case FileKind::Video:
        return rgb(0x9333ea);
    case FileKind::Archive:
        return rgb(0xa16207);
    case FileKind::Binary:
        return rgb(0x475569);
    case FileKind::Font:
        return rgb(0x2563eb);
    case FileKind::Script:
        return rgb(0x15803d);
    case FileKind::Certificate:
        return rgb(0xb45309);
    case FileKind::Text:
    case FileKind::File:
        break;
    }
    return palette().dimText;
}

// ── ProjectUi ────────────────────────────────────────────────────────────────────────────

ProjectUi::ProjectUi(Needs needs) : m_needs(needs)
{
    m_needs.bench.onConflict = [this](const Workbench::Conflict& conflict) { askConflict(conflict); };
    m_needs.bench.onNote = [this](int, const std::string& text) { m_needs.notices.show(NoticeKind::Warning, text); };
    m_needs.bench.onFilesMoved = [this](int project, const auto& move) { moveDocuments(project, move); };
    m_needs.bench.onFolderMoved = [this](const fs::path& from, const fs::path& to) { m_needs.trust.moved(from, to); };
    // Brought back from the trash, live mode asks again.
    m_needs.bench.onFolderDeleted = [this](const fs::path& folder) { m_needs.trust.forget(folder); };
    // The next upload goes to a folder of the new name.
    m_needs.bench.onTitleChanged = [this](const std::string& id) {
        if (!id.empty())
            m_needs.records.forgetProject(id);
    };
    wireRunner();
}

SceneEditorState& ProjectUi::sceneState()
{
    if (!m_sceneState)
        m_sceneState = std::make_unique<SceneEditorState>(m_needs.sceneState);
    return *m_sceneState;
}

SceneEditorState& ProjectUi::remoteState()
{
    if (!m_remoteState)
        m_remoteState = std::make_unique<SceneEditorState>(m_needs.remoteState, RemoteEditor::parts(), RemoteEditor::defaultLayout());
    return *m_remoteState;
}

remote::InputStore& ProjectUi::remoteInputs()
{
    if (!m_remoteInputs)
        m_remoteInputs = std::make_unique<remote::InputStore>(m_needs.remoteInputs);
    return *m_remoteInputs;
}

ProjectUi::~ProjectUi()
{
    *m_self = nullptr;
    m_needs.bench.onConflict = {};
    m_needs.bench.onNote = {};
    m_needs.bench.onFilesMoved = {};
    m_needs.bench.onFolderMoved = {};
    m_needs.bench.onFolderDeleted = {};
    m_needs.bench.onTitleChanged = {};
    m_needs.runner.ask = {};
}

std::string ProjectUi::explain(const project::Problem& problem)
{
    return tr(problem.key, {{"path", problem.path}});
}

void ProjectUi::error(const std::string& title, const base::Error& error)
{
    base::log::warning("{}: {}", title, error.detail);
    m_needs.dialogs.message(title, tr(error));
}

int ProjectUi::activeProject() const
{
    if (const auto* document = dynamic_cast<const FileDocument*>(m_needs.editors.active()))
    {
        if (m_needs.bench.find(document->project()))
            return document->project();
    }
    if (m_needs.bench.find(m_activeProject))
        return m_activeProject;
    const OpenProject* active = m_needs.bench.active();
    return active ? active->id() : 0;
}

void ProjectUi::setActiveProject(int id)
{
    m_activeProject = id;
    m_needs.bench.setActive(id);
}

void ProjectUi::wireRunner()
{
    run::Runner& runner = m_needs.runner;
    runner.ask.message = [this](const std::string& title, const std::string& body) {
        m_needs.dialogs.message(title, body);
    };
    runner.ask.pickDevice = [this](const std::string& title, const std::string& body,
                                   const std::vector<std::string>& keys,
                                   std::function<void(std::optional<std::string>)> answer) {
        std::vector<Dialogs::ListItem> items;
        for (const std::string& key : keys)
        {
            const device::Session* s = m_needs.devices.find(key);
            items.push_back({key, m_needs.devices.label(key), s ? s->hello().boardName : std::string(), false});
        }
        m_needs.dialogs.list(title, body, std::move(items), std::move(answer));
    };
    runner.ask.replaceRoot = [this](const std::string& key, const std::string& projectTitle,
                                    const run::RootClaim& claim, std::function<void(bool)> answer) {
        std::string body = claim.existing.empty()
                               ? tr("deviceFiles.replaceHoldsOther", {{"project", projectTitle}})
                               : tr("deviceFiles.replaceHoldsProject", {{"project", claim.existing}});
        body += "\n";
        const std::size_t shown = std::min<std::size_t>(claim.entries.size(), 12);
        for (std::size_t i = 0; i < shown; ++i)
            body += "\n• <code>/" + claim.entries[i] + "</code>";
        if (claim.entries.size() > shown)
            body += "\n• " + tr("deviceFiles.andMore", {{"count", static_cast<int>(claim.entries.size() - shown)}});
        body += "\n\n" + tr("deviceFiles.replaceWarning", {{"project", projectTitle}});
        m_needs.dialogs.confirm({.title = tr("deviceFiles.replaceTitle", {{"device", m_needs.devices.label(key)}}),
                                 .body = body,
                                 .confirm = tr("deviceFiles.deleteAndUpload"),
                                 .danger = true},
                                std::move(answer));
    };
}

// ── Opening projects ─────────────────────────────────────────────────────────────────────

void ProjectUi::openFolder(const fs::path& folder, std::function<void(int id)> opened)
{
    if (OpenProject* open = m_needs.bench.findByFolder(folder))
    {
        setActiveProject(open->id());
        m_needs.panels.show("explorer");
        if (opened)
            opened(open->id());
        return;
    }
    m_needs.bench.read(folder, [this, self = m_self, folder,
                                opened = std::move(opened)](base::Result<std::shared_ptr<Workbench::Opening>> read) {
        if (!*self)
            return;
        if (!read)
        {
            error(tr("projects.openFailed"), read.error());
            return;
        }
        std::shared_ptr<Workbench::Opening> opening = *read;
        const project::Project& p = opening->read.imported.project;
        const std::string current(base::appVersion());
        // Then: somebody else's?
        auto afterVersion = [this, self, opening, opened](bool readOnly, bool migrate) {
            if (!*self)
                return;
            if (opening->lock || readOnly)
            {
                adopt(opening, readOnly, migrate, opened);
                return;
            }
            m_needs.dialogs.choose(
                tr("desktop.project.lockedTitle", {{"title", opening->read.imported.project.title}}),
                tr("desktop.project.lockedBody"),
                {{"cancel", tr("common.cancel")}, {"read", tr("desktop.project.openReadOnly"), ButtonKind::Primary}},
                "cancel", [this, self, opening, opened, migrate](const std::string& answer) {
                    if (*self && answer == "read")
                        adopt(opening, true, migrate, opened);
                });
        };
        if (opening->compat == Compat::Newer)
        {
            m_needs.dialogs.choose(
                tr("desktop.project.newerTitle", {{"title", p.title}}),
                tr("desktop.project.newerBody",
                   {{"version", p.version}, {"current", current}, {"minor", project::majorMinor(p.version)}}),
                {{"cancel", tr("common.cancel")}, {"read", tr("desktop.project.openReadOnly"), ButtonKind::Primary}},
                "cancel", [afterVersion](const std::string& answer) {
                    if (answer == "read")
                        afterVersion(true, false);
                });
            return;
        }
        if (opening->compat == Compat::Older)
        {
            m_needs.dialogs.choose(tr("desktop.project.olderTitle", {{"title", p.title}}),
                                   tr("desktop.project.olderBody", {{"version", p.version}, {"current", current}}),
                                   {{"cancel", tr("common.cancel")},
                                    {"read", tr("desktop.project.openReadOnly")},
                                    {"migrate", tr("desktop.project.migrate"), ButtonKind::Primary}},
                                   "cancel", [afterVersion](const std::string& answer) {
                                       if (answer == "read")
                                           afterVersion(true, false);
                                       else if (answer == "migrate")
                                           afterVersion(false, true);
                                   });
            return;
        }
        afterVersion(false, false);
    });
}

void ProjectUi::adopt(const std::shared_ptr<Workbench::Opening>& opening, bool readOnly, bool migrate,
                      const std::function<void(int)>& opened)
{
    OpenProject& open = m_needs.bench.adopt(*opening, readOnly, migrate);
    setActiveProject(open.id());
    for (const std::string& note : open.notes())
        m_needs.notices.show(NoticeKind::Warning, note);
    const project::Project& p = open.project();
    const project::ProjectFile* first = p.file("main.py");
    if (!first && !p.files.empty())
        first = &p.files.front();
    if (first)
        openFile(open.id(), first->path);
    m_needs.panels.show("explorer");
    if (opened)
        opened(open.id());
}

void ProjectUi::reopenLast()
{
    for (const fs::path& folder : m_needs.bench.lastOpen())
    {
        std::error_code error;
        if (fs::is_directory(folder, error))
            openFolder(folder);
    }
}

void ProjectUi::closeProject(int id)
{
    for (Document* document : m_needs.editors.documents())
    {
        if (const auto* file = dynamic_cast<const FileDocument*>(document); file && file->project() == id)
            m_needs.editors.discard(file->id());
    }
    std::erase_if(m_documents, [&](const auto& entry) { return entry.first.first == id; });
    m_needs.bench.close(id);
}

void ProjectUi::pickWorkspaceFor(const std::string& title, std::function<void(fs::path)> chosen)
{
    const std::vector<fs::path>& workspaces = m_needs.bench.workspaces();
    if (workspaces.size() <= 1)
    {
        chosen(workspaces.empty() ? m_needs.bench.defaultWorkspace() : workspaces.front());
        return;
    }
    std::vector<Dialogs::ListItem> items;
    for (const fs::path& workspace : workspaces)
        items.push_back({base::pathToUtf8(workspace), base::pathToUtf8(workspace.filename()), base::pathToUtf8(workspace),
                         workspace == workspaces.front()});
    m_needs.dialogs.list(title, {}, std::move(items), [chosen = std::move(chosen)](std::optional<std::string> value) {
        if (value)
            chosen(base::pathFromUtf8(*value));
    });
}

void ProjectUi::newProject(const fs::path& workspace, project::FileMode kind)
{
    struct State
    {
        std::string title;
        project::FileMode kind = project::FileMode::Blocks;
        bool first = true;
    };
    auto state = std::make_shared<State>();
    state->kind = kind;
    state->title = tr("projects.newDefaultName");
    m_needs.dialogs.custom(tr("projects.newTitle"), 440, [this, self = m_self, state, workspace] {
        richText(tr("projects.newBody"));
        ImGui::Dummy({0, px(4)});
        ImGui::SetNextItemWidth(-1);
        textField("##title", state->title, {.focus = state->first});
        state->first = false;
        ImGui::Dummy({0, px(4)});
        for (const auto& [mode, key, icon] : {std::tuple{project::FileMode::Blocks, "files.kinds.blocks", icons::kBlocks},
                                              std::tuple{project::FileMode::Python, "files.kinds.python", icons::kFileCode}})
        {
            if (button(tr(key) + "##" + key, {.kind = state->kind == mode ? ButtonKind::Primary : ButtonKind::Default,
                                              .icon = icon}))
                state->kind = mode;
            ImGui::SameLine();
        }
        ImGui::NewLine();
        ImGui::Dummy({0, px(6)});
        const std::string cancel = tr("common.cancel");
        const std::string create = tr("desktop.project.create");
        const bool valid = !base::trim(state->title).empty();
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - buttonWidth(cancel) -
                             buttonWidth(create) - ImGui::GetStyle().ItemSpacing.x);
        if (button(cancel))
            return false;
        ImGui::SameLine();
        if (button(create, {.kind = ButtonKind::Primary, .enabled = valid}) ||
            (valid && ImGui::IsKeyPressed(ImGuiKey_Enter)))
        {
            if (!*self)
                return false;
            base::Result<fs::path> folder =
                m_needs.bench.createProject(workspace, std::string(base::trim(state->title)), state->kind);
            if (!folder)
                error(tr("projects.createFailed"), folder.error());
            else
            {
                // Made here: it may run live without asking.
                m_needs.trust.trust(*folder);
                openFolder(*folder);
            }
            return false;
        }
        return true;
    });
}

void ProjectUi::pickProjectFolder()
{
    m_needs.picker.pick({.mode = PickRequest::Mode::OpenFolder, .title = tr("projects.openFolder"),
                         .folder = m_needs.bench.defaultWorkspace()},
                        [this, self = m_self](std::optional<fs::path> folder) {
                            if (!*self || !folder)
                                return;
                            if (!project::looksLikeProject(*folder))
                            {
                                const auto projects = project::listWorkspace(*folder);
                                if (projects && !projects->empty())
                                {
                                    const std::string name = base::pathToUtf8(folder->filename());
                                    m_needs.dialogs.choose(
                                        tr("storage.isWorkspaceTitle", {{"name", name}}), tr("storage.isWorkspaceBody"),
                                        {{"cancel", tr("common.cancel")},
                                         {"project", tr("storage.openAsOneProject")},
                                         {"workspace", tr("storage.openAsWorkspace"), ButtonKind::Primary}},
                                        "cancel", [this, self, folder = *folder](const std::string& answer) {
                                            if (!*self)
                                                return;
                                            if (answer == "workspace")
                                            {
                                                m_needs.bench.addWorkspace(folder);
                                                m_needs.panels.show("projects");
                                            }
                                            else if (answer == "project")
                                                openFolder(folder);
                                        });
                                    return;
                                }
                            }
                            openFolder(*folder);
                        });
}

void ProjectUi::makeDefaultWorkspace(const fs::path& workspace)
{
    m_needs.settings.set(settings::kProjectsFolder, base::pathToUtf8(workspace));
    m_needs.bench.setDefaultWorkspace(workspace);
}

void ProjectUi::pickWorkspace()
{
    m_needs.picker.pick({.mode = PickRequest::Mode::OpenFolder, .title = tr("projects.openWorkspace"),
                         .folder = m_needs.bench.defaultWorkspace().parent_path()},
                        [this, self = m_self](std::optional<fs::path> folder) {
                            if (!*self || !folder)
                                return;
                            if (project::looksLikeProject(*folder))
                            {
                                const std::string name = base::pathToUtf8(folder->filename());
                                m_needs.dialogs.choose(tr("storage.isProjectTitle", {{"name", name}}),
                                                       tr("storage.isProjectBody"),
                                                       {{"cancel", tr("common.cancel")},
                                                        {"workspace", tr("storage.openAsWorkspace")},
                                                        {"project", tr("storage.openAsProject"), ButtonKind::Primary}},
                                                       "cancel", [this, self, folder = *folder](const std::string& answer) {
                                                           if (!*self)
                                                               return;
                                                           if (answer == "project")
                                                               openFolder(folder);
                                                           else if (answer == "workspace")
                                                               m_needs.bench.addWorkspace(folder);
                                                       });
                                return;
                            }
                            m_needs.bench.addWorkspace(*folder);
                            m_needs.panels.show("projects");
                        });
}

void ProjectUi::importZip(const fs::path& workspace)
{
    m_needs.picker.pick(
        {.mode = PickRequest::Mode::OpenFile,
         .title = tr("projects.importZip"),
         .filters = {{tr("desktop.project.zipFiles"), {"zip"}}}},
        [this, self = m_self, workspace](std::optional<fs::path> file) {
            if (!*self || !file)
                return;
            base::Result<std::string> bytes = base::readFile(*file);
            if (!bytes)
            {
                error(tr("projects.importFailed"), bytes.error());
                return;
            }
            base::Result<project::Imported> imported = project::zipToProject(*bytes, base::pathToUtf8(file->stem()));
            if (!imported)
            {
                error(tr("projects.importFailed"), imported.error());
                return;
            }
            if (imported->project.files.empty())
            {
                m_needs.dialogs.message(tr("projects.nothingToImport"), tr("projects.zipNoText"));
                return;
            }
            if (!imported->skipped.empty())
            {
                std::string list;
                for (const std::string& path : imported->skipped)
                    list += "\n• " + path;
                m_needs.dialogs.message(tr("projects.filesSkipped"), tr("projects.filesSkippedBody") + list);
            }
            base::Result<fs::path> folder = m_needs.bench.importProject(workspace, std::move(*imported));
            if (!folder)
                error(tr("projects.importFailed"), folder.error());
            else
            {
                // Code from elsewhere: live mode asks before it runs on this computer.
                m_needs.trust.forget(*folder);
                openFolder(*folder);
            }
        });
}

void ProjectUi::createFrom(const std::string& title, std::vector<project::NewFile> files)
{
    pickWorkspaceFor(tr("examples.openAsProject"), [this, title, files = std::move(files)](const fs::path& workspace) {
        project::Imported made{.project = project::newProject(title, project::FileMode::Python)};
        made.project.files.clear();
        project::mergeFiles(made.project, files, true);
        base::Result<fs::path> folder = m_needs.bench.importProject(workspace, std::move(made));
        if (!folder)
        {
            error(tr("projects.createFailed"), folder.error());
            return;
        }
        // Code from elsewhere: live mode asks before it runs on this computer.
        m_needs.trust.forget(*folder);
        openFolder(*folder);
    });
}

void ProjectUi::exportZip(int id)
{
    const OpenProject* open = m_needs.bench.find(id);
    if (!open)
        return;
    m_needs.picker.pick({.mode = PickRequest::Mode::SaveFile,
                         .title = tr("desktop.project.exportZip"),
                         .filters = {{tr("desktop.project.zipFiles"), {"zip"}}},
                         .folder = open->folder().parent_path(),
                         .fileName = project::sanitizeFilename(open->project().title) + ".zip"},
                        [this, self = m_self, id](std::optional<fs::path> file) {
                            const OpenProject* still = *self ? m_needs.bench.find(id) : nullptr;
                            if (!still || !file)
                                return;
                            const base::Result<std::string> zip = project::projectToZip(
                                still->project(), project::readOriginals(still->folder(), still->project()));
                            base::Result<> written = zip ? base::writeFile(*file, *zip) : base::fail(zip.error());
                            if (!written)
                                error(tr("desktop.project.exportFailed"), written.error());
                            else
                                m_needs.notices.show(NoticeKind::Success,
                                                     tr("desktop.project.exported", {{"file", base::pathToUtf8(*file)}}));
                        });
}

void ProjectUi::openFromHub()
{
    std::vector<Dialogs::ListItem> hubs;
    for (const std::unique_ptr<device::Session>& s : m_needs.devices.sessions())
    {
        if (s->has(device::Part::Files))
            hubs.push_back({s->key(), m_needs.devices.label(s->key()), s->hello().boardName,
                            m_needs.devices.active() == s.get()});
    }
    if (hubs.empty())
    {
        m_needs.dialogs.message(tr("storage.noHubTitle"), tr("storage.noHubBody"));
        return;
    }
    auto fromHub = [this, self = m_self](const std::string& key) {
        m_needs.runner.listHubProjects(key, [this, self, key](base::Result<std::vector<run::HubProject>> found) {
            if (!*self)
                return;
            if (!found)
            {
                error(tr("storage.readHubFailed"), found.error());
                return;
            }
            if (found->empty())
            {
                m_needs.dialogs.message(tr("storage.noProjectsTitle"), tr("storage.noProjectsBody"));
                return;
            }
            std::vector<Dialogs::ListItem> items;
            for (const run::HubProject& hubProject : *found)
                items.push_back({hubProject.folder, hubProject.title, hubProject.folder, false});
            m_needs.dialogs.list(
                tr("storage.projectsOn", {{"device", m_needs.devices.label(key)}}), {}, std::move(items),
                [this, self, key](std::optional<std::string> folder) {
                    if (!*self || !folder)
                        return;
                    pickWorkspaceFor(tr("storage.saveCopyIn"), [this, self, key, folder = *folder](fs::path workspace) {
                        if (!*self)
                            return;
                        m_needs.runner.downloadProject(
                            key, folder, [this, self, folder, workspace](base::Result<project::Entries> entries) {
                                if (!*self)
                                    return;
                                if (!entries)
                                {
                                    error(tr("deviceFiles.failed.loadFolder"), entries.error());
                                    return;
                                }
                                std::string fallback = project::devBaseName(folder);
                                if (fallback.empty())
                                    fallback = tr("projects.importedName");
                                base::Result<fs::path> created = m_needs.bench.importProject(
                                    workspace, project::projectFromEntries(*entries, fallback));
                                if (!created)
                                    error(tr("projects.importFailed"), created.error());
                                else
                                {
                                    m_needs.trust.forget(*created);
                                    openFolder(*created);
                                }
                            });
                    });
                });
        });
    };
    if (hubs.size() == 1)
    {
        fromHub(hubs.front().value);
        return;
    }
    m_needs.dialogs.list(tr("storage.pickHub"), {}, std::move(hubs), [fromHub](std::optional<std::string> key) {
        if (key)
            fromHub(*key);
    });
}

void ProjectUi::renameProject(const fs::path& folder)
{
    const project::WorkspaceEntry entry = project::describeProject(folder);
    const OpenProject* open = m_needs.bench.findByFolder(folder);
    const std::string title = open ? open->project().title : entry.title;
    m_needs.dialogs.prompt(
        {.title = tr("projects.renameTitle"),
         .body = tr("projects.renameBody"),
         .text = title,
         .confirm = tr("common.rename"),
         .validate = [](const std::string& text) { return base::trim(text).empty() ? tr("files.nameEmpty") : std::string(); }},
        [this, self = m_self, folder](std::optional<std::string> text) {
            if (!*self || !text)
                return;
            if (const base::Result<fs::path> renamed = m_needs.bench.renameProject(folder, *text); !renamed)
                error(tr("projects.renameFailed"), renamed.error());
        });
}

void ProjectUi::duplicateProject(const fs::path& folder)
{
    const fs::path workspace = m_needs.bench.workspaceOf(folder).value_or(folder.parent_path());
    if (base::Result<fs::path> copy = m_needs.bench.copyProject(folder, workspace, false); !copy)
        error(tr("storage.copyFailed"), copy.error());
    else
        m_needs.trust.copied(folder, *copy);
}

void ProjectUi::copyOrMove(const fs::path& folder, const fs::path& workspace, bool copy)
{
    base::Result<fs::path> done =
        copy ? m_needs.bench.copyProject(folder, workspace, true) : m_needs.bench.moveProject(folder, workspace);
    if (!done)
    {
        error(tr(copy ? "storage.copyFailed" : "storage.moveFailed"), done.error());
        return;
    }
    if (copy)
        m_needs.trust.copied(folder, *done);
    const std::string title = project::describeProject(*done).title;
    m_needs.devices.console().note(tr(copy ? "storage.log.copied" : "storage.log.moved",
                                      {{"title", title}, {"workspace", base::pathToUtf8(workspace.filename())}}));
}

void ProjectUi::askNoTrash(const std::string& name, std::function<void()> deleteForGood)
{
    m_needs.dialogs.confirm({.title = tr("desktop.project.noTrashTitle"),
                             .body = tr("desktop.project.noTrashBody", {{"title", name}}),
                             .confirm = tr("desktop.project.deleteForGood"),
                             .danger = true},
                            [self = m_self, deleteForGood = std::move(deleteForGood)](bool yes) {
                                if (*self && yes)
                                    deleteForGood();
                            });
}

void ProjectUi::deleteProject(const fs::path& folder, bool forGood)
{
    const std::string title = project::describeProject(folder).title;
    const auto deleteForGood = [this, folder] {
        if (const base::Result<> deleted = m_needs.bench.deleteProject(folder, true); !deleted)
            error(tr("projects.deleteFailed"), deleted.error());
    };
    if (forGood)
    {
        m_needs.dialogs.confirm({.title = tr("projects.deleteTitle", {{"title", title}}),
                                 .body = tr("desktop.project.deleteBody", {{"folder", base::pathToUtf8(folder)}}),
                                 .confirm = tr("desktop.project.deleteForGood"),
                                 .danger = true},
                                [self = m_self, deleteForGood](bool yes) {
                                    if (*self && yes)
                                        deleteForGood();
                                });
        return;
    }
    const base::Result<> trashed = m_needs.bench.deleteProject(folder, false);
    if (trashed)
        return;
    base::log::warning("Not moved to the trash: {}", trashed.error().detail);
    askNoTrash(title, deleteForGood);
}

// ── Files ────────────────────────────────────────────────────────────────────────────────

std::string ProjectUi::documentOf(int project, const std::string& path) const
{
    const auto found = m_documents.find({project, path});
    return found != m_documents.end() && m_needs.editors.has(found->second) ? found->second : std::string();
}

void ProjectUi::forgetDocument(const std::string& documentId)
{
    std::erase_if(m_documents, [&](const auto& entry) { return entry.second == documentId; });
}

void ProjectUi::openFile(int project, const std::string& path, bool takeFocus)
{
    setActiveProject(project);
    if (const std::string id = documentOf(project, path); !id.empty())
    {
        m_needs.editors.activate(id, takeFocus);
        return;
    }
    const std::string id = fmt::format("file:{}", m_nextDocument++);
    m_documents[{project, path}] = id;
    m_needs.editors.open(std::make_unique<FileDocument>(*this, id, project, path), takeFocus);
}

void ProjectUi::moveDocuments(int project, const std::function<std::string(const std::string&)>& move)
{
    std::map<std::pair<int, std::string>, std::string> moved;
    for (auto& [key, id] : m_documents)
    {
        if (key.first != project)
        {
            moved[key] = id;
            continue;
        }
        const std::string path = move(key.second);
        if (auto* document = dynamic_cast<FileDocument*>(m_needs.editors.document(id)))
            document->setPath(path);
        moved[{project, path}] = id;
    }
    m_documents = std::move(moved);
}

void ProjectUi::newFile(int project, const std::string& folder, project::FileMode kind)
{
    const OpenProject* open = m_needs.bench.find(project);
    if (!open)
        return;
    const std::string suggestion = project::uniqueName(project::relJoin(folder, "untitled.py"), [&](const std::string& c) {
        return open->project().pathTaken(c);
    });
    m_needs.dialogs.prompt(
        {.title = tr(kind == project::FileMode::Blocks ? "files.newBlocksTitle" : "files.newPythonTitle"),
         .text = project::relBaseName(suggestion),
         .confirm = tr("desktop.project.create"),
         .validate =
             [this, project, folder](const std::string& name) {
                 const OpenProject* o = m_needs.bench.find(project);
                 const std::optional<std::string> path = project::normalizeRelPath(project::relJoin(folder, name));
                 if (!path)
                     return tr("files.nameInvalid");
                 if (const std::optional<std::string> problem = project::checkRelPath(*path))
                     return tr(*problem, {{"path", *path}});
                 if (o && o->project().pathTaken(*path))
                     return tr("files.exists", {{"path", *path}});
                 return std::string();
             },
         .selectStem = true},
        [this, self = m_self, project, folder, kind](std::optional<std::string> name) {
            if (!*self || !name)
                return;
            std::string created;
            m_needs.bench.add(project, [&](project::Project& p) {
                created = project::createFile(p, folder, *name,
                                              kind == project::FileMode::Blocks ? project::newBlocksContent() : "", kind);
                return project::Outcome{};
            });
            if (!created.empty())
                openFile(project, created);
        });
}

bool ProjectUi::newFileWith(int project, const std::string& name, std::string content)
{
    const OpenProject* open = m_needs.bench.find(project);
    if (!open || open->isReadOnly())
        return false;
    const std::string free = project::uniqueName(name, [&](const std::string& c) { return open->project().pathTaken(c); });
    std::string created;
    m_needs.bench.add(project, [&](project::Project& p) {
        created = project::createFile(p, "", free, std::move(content), project::FileMode::Python);
        return project::Outcome{};
    });
    if (created.empty())
        return false;
    openFile(project, created);
    return true;
}

void ProjectUi::newScene(int project, const std::string& folder, bool openIt)
{
    const OpenProject* open = m_needs.bench.find(project);
    if (!open)
        return;
    const auto taken = [this, project, folder](const std::string& name) {
        const OpenProject* o = m_needs.bench.find(project);
        return o && o->project().pathTaken(project::relJoin(folder, name + ".py"));
    };
    std::string suggestion = "scene";
    for (int i = 2; taken(suggestion); ++i)
        suggestion = "scene" + std::to_string(i);
    m_needs.dialogs.prompt({.title = tr("sceneEditor.newTitle"),
                            .body = tr("sceneEditor.newBody"),
                            .text = suggestion,
                            .hint = "menu",
                            .confirm = tr("sceneEditor.create"),
                            .validate =
                                [taken](const std::string& name) {
                                    if (std::string problem = scene::moduleNameProblem(name); !problem.empty())
                                        return problem;
                                    if (taken(name))
                                        return tr("sceneEditor.exists", {{"name", name + ".py"}});
                                    return std::string();
                                }},
                           [this, self = m_self, project, folder, openIt](std::optional<std::string> name) {
                               if (!*self || !name)
                                   return;
                               const std::string path = project::relJoin(folder, *name + ".py");
                               const std::string module = scene::moduleOfPath(path);
                               const scene::SceneDoc doc = scene::emptyScene();
                               std::string created;
                               m_needs.bench.add(project, [&](project::Project& p) {
                                   created = project::createFile(p, folder, *name + ".py", scene::withSceneHeader(doc, scene::sceneToPython(doc, module)),
                                                                 project::FileMode::Python);
                                   return project::Outcome{};
                               });
                               if (created.empty())
                                   m_needs.dialogs.message(tr("sceneEditor.createFailed"), tr("sceneEditor.notAdded", {{"path", path}}));
                               else if (openIt)
                                   openFile(project, created);
                           });
}

void ProjectUi::createRemoteName(int project)
{
    std::vector<Dialogs::ListItem> kinds;
    for (const bool indicators : {false, true})
        for (const std::string& kind : remote::widgetKinds())
            if (remote::isIndicator(kind) == indicators)
                kinds.push_back({kind, remoteKindLabel(kind), tr("remote.hints." + kind)});
    m_needs.dialogs.list(tr("remote.newNameTitle"), tr("remote.newNameBody"), std::move(kinds), [this, self = m_self, project](std::optional<std::string> kind) {
        if (!*self || !kind)
            return;
        const OpenProject* open = m_needs.bench.find(project);
        if (!open)
            return;
        // Controls and indicators share one set of names.
        const auto taken = [this, project](const std::string& name) {
            const OpenProject* o = m_needs.bench.find(project);
            if (!o)
                return false;
            const std::vector<remote::Symbol> symbols = remote::projectSymbols(o->project().files);
            return std::ranges::any_of(symbols, [&](const remote::Symbol& s) { return s.name == name; });
        };
        m_needs.dialogs.prompt(
            {.title = tr("remote.newWidgetTitle", {{"kind", remoteKindLabel(*kind)}}),
             .hint = "name",
             .confirm = tr("sceneEditor.create"),
             .validate =
                 [kind = *kind, taken](const std::string& name) {
                     if (std::string problem = remote::nameProblem(name, kind); !problem.empty())
                         return problem;
                     return taken(name) ? tr("remote.nameTaken", {{"name", name}}) : std::string();
                 }},
            [this, self, project, kind = *kind](std::optional<std::string> name) {
                if (!*self || !name)
                    return;
                const OpenProject* o = m_needs.bench.find(project);
                if (!o)
                    return;
                // The project's first layout, else a new one.
                std::string path;
                std::string content;
                for (const project::ProjectFile& f : o->project().files)
                    if (!f.binary && remote::isRemoteFile(f.path))
                    {
                        path = f.path;
                        content = f.content;
                        break;
                    }
                const std::vector<remote::Symbol> symbols = remote::projectSymbols(o->project().files);
                if (path.empty())
                {
                    m_needs.bench.add(project, [&](project::Project& p) {
                        path = project::createFile(p, "", remote::kDefaultFile, remote::serializeLayout(remote::emptyLayout()), std::nullopt);
                        return project::Outcome{};
                    });
                    if (path.empty())
                        return;
                    content = remote::serializeLayout(remote::emptyLayout());
                }
                base::Result<remote::Layout> layout = remote::parseLayout(content);
                if (!layout)
                {
                    m_needs.dialogs.message(tr("remote.changeFailed", {{"name", path}}), tr(layout.error()));
                    return;
                }
                const auto [x, y] = remote::freeSpot(*layout);
                layout->widgets.push_back(remote::makeWidget(kind, x, y, symbols, *name));
                m_needs.bench.setContent(project, path, remote::serializeLayout(*layout));
            });
    });
}

void ProjectUi::newFolder(int project, const std::string& folder)
{
    m_needs.dialogs.prompt({.title = tr("explorer.newFolder"),
                            .text = "",
                            .confirm = tr("desktop.project.create"),
                            .validate =
                                [this, project, folder](const std::string& name) {
                                    const OpenProject* o = m_needs.bench.find(project);
                                    const std::optional<std::string> path =
                                        project::normalizeRelPath(project::relJoin(folder, name));
                                    if (!path)
                                        return tr("files.folderInvalid");
                                    if (const std::optional<std::string> problem = project::checkRelPath(*path))
                                        return tr(*problem, {{"path", *path}});
                                    if (o && o->project().pathTaken(*path))
                                        return tr("files.exists", {{"path", *path}});
                                    return std::string();
                                }},
                           [this, self = m_self, project, folder](std::optional<std::string> name) {
                               if (!*self || !name)
                                   return;
                               const project::Outcome problem = m_needs.bench.add(project, [&](project::Project& p) {
                                   return project::createFolder(p, project::relJoin(folder, *name));
                               });
                               if (problem)
                                   m_needs.dialogs.message(tr("files.createFolderFailed"), explain(*problem));
                           });
}

void ProjectUi::renameSceneWithUses(int project, const std::string& scenePath, SceneRename names, std::function<void()> rename)
{
    const OpenProject* open = m_needs.bench.find(project);
    if (!open)
        return;
    std::vector<programs::SceneUse> uses = programs::findSceneUses(open->project(), names.oldModule, names.oldWidget, scenePath);
    if (uses.empty())
    {
        rename();
        return;
    }
    // Block files are changed with the name unless unticked; Python files are only listed.
    auto ticked = std::make_shared<std::set<std::string>>();
    for (const programs::SceneUse& use : uses)
        if (use.blocks)
            ticked->insert(use.path);
    const std::string oldName = names.oldWidget ? names.oldModule + "." + *names.oldWidget : names.oldModule;
    const std::string newName = names.newWidget ? names.newModule + "." + *names.newWidget : names.newModule;
    const std::filesystem::path folder = open->folder();
    const std::string title = tr(names.oldWidget ? "desktop.scene.rename.widgetTitle" : "desktop.scene.rename.sceneTitle", {{"name", oldName}});
    m_needs.dialogs.custom(
        title, 560,
        [this, self = m_self, project, uses = std::move(uses), ticked, names, oldName, newName, folder, rename, scenePath]() {
            helpText(tr("desktop.scene.rename.body", {{"old", oldName}, {"new", newName}}));
            ImGui::Dummy({0, px(4)});
            bool blocks = false;
            bool python = false;
            for (const programs::SceneUse& use : uses)
                (use.blocks ? blocks : python) = true;
            ImGui::BeginChild("uses", {0, px(260)}, ImGuiChildFlags_Borders);
            if (blocks)
            {
                sectionTitle(tr("desktop.scene.rename.blocksFiles"));
                for (const programs::SceneUse& use : uses)
                {
                    if (!use.blocks)
                        continue;
                    bool on = ticked->contains(use.path);
                    if (ImGui::Checkbox((use.path + "  ·  " + tr("desktop.scene.rename.blocks", {{"count", use.count}}) + "##" + use.path).c_str(), &on))
                    {
                        if (on)
                            ticked->insert(use.path);
                        else
                            ticked->erase(use.path);
                    }
                }
            }
            if (python)
            {
                sectionTitle(tr("desktop.scene.rename.pythonFiles"));
                helpText(tr("desktop.scene.rename.pythonNote"));
                for (const programs::SceneUse& use : uses)
                {
                    if (use.blocks)
                        continue;
                    ImGui::TextUnformatted(use.path.c_str());
                    ImGui::Indent();
                    ImGui::PushFont(fonts().code, kSmallTextSize);
                    for (const auto& [line, text] : use.lines)
                    {
                        if (ImGui::Selectable((std::to_string(line) + ":  " + text + "##" + use.path + std::to_string(line)).c_str(), false,
                                              ImGuiSelectableFlags_AllowDoubleClick) &&
                            ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && *self)
                        {
                            const lsp::Position at{static_cast<std::size_t>(line - 1), 0};
                            m_language->reveal({folder / use.path, {at, at}});
                        }
                    }
                    ImGui::PopFont();
                    ImGui::Unindent();
                }
            }
            ImGui::EndChild();
            ImGui::Dummy({0, px(6)});
            const std::string update = tr("desktop.scene.rename.update");
            const std::string only = tr("desktop.scene.rename.only");
            const std::string cancel = tr("common.cancel");
            const float spacing = ImGui::GetStyle().ItemSpacing.x;
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - buttonWidth(update) - buttonWidth(only) - buttonWidth(cancel) -
                                 2 * spacing);
            if (button(cancel))
                return false;
            ImGui::SameLine();
            if (button(only))
            {
                if (*self)
                    rename();
                return false;
            }
            ImGui::SameLine();
            // Enter: the main button (with no block file ticked, renaming only).
            const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
            if (enter && ticked->empty())
            {
                if (*self)
                    rename();
                return false;
            }
            if (button(update, {.kind = ButtonKind::Primary, .enabled = !ticked->empty()}) || enter)
            {
                if (*self)
                {
                    rename();
                    const OpenProject* o = m_needs.bench.find(project);
                    // The scene keeps its name when the new one is not possible.
                    if (!o || (!names.oldWidget && o->project().file(scenePath)))
                        return false;
                    // The header's fields; the Python follows with the scenes.
                    for (const std::string& path : *ticked)
                    {
                        const auto change = [names](const std::string& content, undo::Direction direction) {
                            if (direction == undo::Direction::Forward)
                                return programs::renameSceneRefs(content, names.oldModule, names.oldWidget, names.newModule, names.newWidget);
                            return programs::renameSceneRefs(content, names.newModule, names.newWidget, names.oldModule, names.oldWidget);
                        };
                        const project::ProjectFile* f = o->project().file(path);
                        if (!f)
                            continue;
                        // A widget's name is an edit of the scene, a scene's name one of its file.
                        if (names.oldWidget)
                            m_needs.bench.setContent(project, path, change(f->content, undo::Direction::Forward));
                        else
                            m_needs.bench.changeWithRename(project, path, change);
                    }
                }
                return false;
            }
            return true;
        });
}

void ProjectUi::renameEntry(int project, const std::string& path, const std::string& newPath, bool folder)
{
    // A scene file's new name is a new module: its uses may follow.
    if (!folder)
        if (const OpenProject* open = m_needs.bench.find(project))
            if (const project::ProjectFile* file = open->project().file(path); file && project::isSceneFile(*file))
            {
                const std::string target = project::normalizeRelPath(newPath).value_or(newPath);
                const std::string from = scene::moduleOfPath(path);
                const std::string to = scene::moduleOfPath(target);
                if (from != to && target.ends_with(".py"))
                {
                    renameSceneWithUses(project, path, {from, std::nullopt, to, std::nullopt},
                                        [this, project, path, newPath] { renameEntryNow(project, path, newPath, false); });
                    return;
                }
            }
    renameEntryNow(project, path, newPath, folder);
}

void ProjectUi::renameEntryNow(int project, const std::string& path, const std::string& newPath, bool folder)
{
    const project::Outcome problem = folder ? m_needs.bench.renameFolder(project, path, newPath)
                                            : m_needs.bench.renameFile(project, path, newPath);
    if (problem)
        m_needs.dialogs.message(tr("explorer.renameFailed"), explain(*problem));
}

void ProjectUi::deleteEntry(int project, const std::string& path, bool folder, bool forGood)
{
    const OpenProject* open = m_needs.bench.find(project);
    if (!open)
        return;
    const auto deleteForGood = [this, project, path, folder] {
        if (!m_needs.bench.find(project))
            return;
        if (folder)
            m_needs.bench.deleteFolder(project, path);
        else
            m_needs.bench.deleteFile(project, path);
    };
    if (!forGood)
    {
        const base::Result<> trashed = m_needs.bench.trashEntry(project, path);
        if (trashed)
            return;
        base::log::warning("Not moved to the trash: {}", trashed.error().detail);
        if (trashed.error().key == project::errors::kTrash)
            askNoTrash(path, deleteForGood);
        else
            m_needs.notices.show(NoticeKind::Warning, tr(trashed.error()));
        return;
    }
    int count = 0;
    for (const project::ProjectFile& file : open->project().files)
        count += project::isWithin(file.path, path) ? 1 : 0;
    Dialogs::Confirm spec{.confirm = tr("desktop.project.deleteForGood"), .danger = true};
    if (folder)
    {
        spec.title = tr("files.deleteFolderTitle", {{"path", path}});
        spec.body = count > 0 ? tr("files.deleteFolderBody", {{"count", count}}) : tr("files.cantUndo");
    }
    else
    {
        spec.title = tr("files.deleteTitle", {{"name", project::relBaseName(path)}});
        spec.body = tr("files.deleteBody");
    }
    m_needs.dialogs.confirm(std::move(spec), [self = m_self, deleteForGood](bool yes) {
        if (*self && yes)
            deleteForGood();
    });
}

void ProjectUi::duplicateFile(int project, const std::string& path)
{
    std::string copy;
    m_needs.bench.add(project, [&](project::Project& p) {
        copy = project::duplicateFile(p, path);
        return project::Outcome{};
    });
    if (!copy.empty())
        openFile(project, copy);
}

void ProjectUi::pickFilesToImport(int project, const std::string& folder)
{
    m_needs.picker.pick({.mode = PickRequest::Mode::OpenFile, .title = tr("explorer.importFiles")},
                        [this, self = m_self, project, folder](std::optional<fs::path> file) {
                            if (*self && file)
                                importFiles(project, folder, {*file});
                        });
}

void ProjectUi::importFiles(int project, const std::string& folder, const std::vector<fs::path>& paths)
{
    const OpenProject* open = m_needs.bench.find(project);
    if (!open || open->isReadOnly())
        return;
    std::vector<project::NewFile> files;
    std::vector<std::string> skipped;
    const auto add = [&](const fs::path& file, const std::string& relative) {
        base::Result<std::string> bytes = base::readFile(file);
        const bool binary = !project::binaryTypeOf(relative).empty();
        std::error_code error;
        if (!bytes || fs::file_size(file, error) > project::kMaxFileBytes || (!binary && !project::isUtf8(*bytes)))
        {
            skipped.push_back(relative);
            return;
        }
        files.push_back({project::relJoin(folder, relative), std::move(*bytes), binary});
    };
    for (const fs::path& path : paths)
    {
        std::error_code error;
        if (fs::is_directory(path, error))
        {
            const std::string top = base::pathToUtf8(path.filename());
            for (auto it = fs::recursive_directory_iterator(path, error); it != fs::recursive_directory_iterator();
                 it.increment(error))
            {
                const std::string name = base::pathToUtf8(it->path().filename());
                if (it->is_directory(error) && project::skipFolderName(name))
                {
                    it.disable_recursion_pending();
                    continue;
                }
                if (it->is_regular_file(error) && !name.starts_with('.'))
                    add(it->path(), top + "/" + base::pathToUtf8(it->path().lexically_relative(path)));
            }
        }
        else
        {
            add(path, base::pathToUtf8(path.filename()));
        }
    }
    if (!skipped.empty())
    {
        std::string list;
        for (const std::string& name : skipped)
            list += (list.empty() ? "" : ", ") + name;
        m_needs.notices.show(NoticeKind::Warning, tr("files.notText", {{"files", list}}));
    }
    addFiles(project, files);
}

void ProjectUi::addFiles(int project, const std::vector<project::NewFile>& files)
{
    const OpenProject* open = m_needs.bench.find(project);
    if (!open || open->isReadOnly() || files.empty())
        return;
    std::vector<std::string> existing;
    for (const project::NewFile& file : files)
    {
        if (const std::optional<std::string> path = project::normalizeRelPath(file.path);
            path && open->project().pathTaken(*path))
            existing.push_back(*path);
    }
    auto merge = [this, self = m_self, project, files](bool overwrite) {
        if (!*self)
            return;
        std::vector<std::string> added;
        m_needs.bench.add(project, [&](project::Project& p) {
            added = project::mergeFiles(p, files, overwrite);
            return project::Outcome{};
        });
        if (added.size() == 1)
            openFile(project, added.front());
    };
    if (existing.empty())
    {
        merge(false);
        return;
    }
    std::string list;
    for (const std::string& path : existing)
        list += "\n• <code>" + path + "</code>";
    m_needs.dialogs.choose(tr("files.existsTitle", {{"count", static_cast<int>(existing.size())}}),
                           tr("files.existsBody", {{"project", open->project().title}}) + list,
                           {{"cancel", tr("common.cancel")},
                            {"both", tr("files.keepBoth")},
                            {"replace", tr("files.replace"), ButtonKind::Primary}},
                           "cancel", [merge](const std::string& answer) {
                               if (answer != "cancel")
                                   merge(answer == "replace");
                           });
}

bool ProjectUi::changeImages(int project, const std::function<base::Result<>(project::Project&, const scene::Originals&, scene::NewOriginals&)>& change,
                             const std::string& failedTitle)
{
    const OpenProject* open = m_needs.bench.find(project);
    if (!open || open->isReadOnly())
        return false;
    const scene::Originals originals = [this, project](const std::string& hash) { return m_needs.bench.original(project, hash); };
    scene::NewOriginals added;
    base::Result<> result;
    // Tried on a copy first: a failure changes nothing.
    project::Project copy = open->project();
    result = change(copy, originals, added);
    if (!result)
    {
        m_needs.dialogs.message(failedTitle, tr(result.error()));
        return false;
    }
    m_needs.bench.change(project, [&](project::Project& p) {
        p = std::move(copy);
        return project::Outcome{};
    });
    m_needs.bench.addOriginals(project, std::move(added));
    return true;
}

void ProjectUi::pickImage(std::function<void(const fs::path& file, std::string bytes)> picked)
{
    m_needs.picker.pick({.mode = PickRequest::Mode::OpenFile,
                         .title = tr("sceneEditor.uploadImage"),
                         .filters = {{tr("desktop.scene.images"), {"png", "jpg", "jpeg", "gif", "bmp", "webp"}}}},
                        [this, self = m_self, picked = std::move(picked)](std::optional<fs::path> file) {
                            if (!*self || !file)
                                return;
                            base::Result<std::string> bytes = base::readFile(*file);
                            if (!bytes)
                                m_needs.dialogs.message(tr("sceneEditor.createFailed"), tr(bytes.error()));
                            else
                                picked(*file, std::move(*bytes));
                        });
}

void ProjectUi::claimImageDrop(std::function<void(const std::vector<fs::path>&)> handler)
{
    m_imageDrop = std::move(handler);
    m_imageDropFrame = ImGui::GetFrameCount();
}

void ProjectUi::dropped(const std::vector<fs::path>& paths)
{
    // Pictures dropped onto a scene's stage go there.
    if (m_imageDrop && ImGui::GetFrameCount() - m_imageDropFrame <= 2 &&
        std::ranges::all_of(paths, [](const fs::path& p) { return project::binaryTypeOf(base::pathToUtf8(p.filename())).starts_with("image/"); }))
    {
        m_imageDrop(paths);
        return;
    }
    std::vector<fs::path> files;
    for (const fs::path& path : paths)
    {
        std::error_code failed;
        // A project folder opens; a zip becomes a project; anything else goes into a project.
        if (fs::is_directory(path, failed) && fs::exists(path / base::pathFromUtf8(project::kManifestName), failed))
            openFolder(path);
        else if (project::foldCase(base::pathToUtf8(path.extension())) == ".zip")
        {
            base::Result<std::string> bytes = base::readFile(path);
            base::Result<project::Imported> imported =
                bytes ? project::zipToProject(*bytes, base::pathToUtf8(path.stem())) : base::fail(bytes.error());
            base::Result<fs::path> folder = imported ? m_needs.bench.importProject(m_needs.bench.defaultWorkspace(),
                                                                                   std::move(*imported))
                                                     : base::fail(imported.error());
            if (!folder)
                error(tr("projects.importFailed"), folder.error());
            else
                openFolder(*folder);
        }
        else
            files.push_back(path);
    }
    if (files.empty())
        return;
    std::pair<int, std::string> target{activeProject(), ""};
    if (dropTarget)
    {
        const std::pair<int, std::string> chosen = dropTarget();
        if (m_needs.bench.find(chosen.first))
            target = chosen;
    }
    if (target.first == 0)
    {
        if (files.size() == 1 && fs::is_directory(files.front()))
            openFolder(files.front());
        return;
    }
    importFiles(target.first, target.second, files);
}

// ── Conflicts and transfers ──────────────────────────────────────────────────────────────

void ProjectUi::askConflict(const Workbench::Conflict& conflict)
{
    const OpenProject* open = m_needs.bench.find(conflict.project);
    if (!open)
        return;
    const std::string file = conflict.path.empty() ? std::string(project::kManifestName) : conflict.path;
    std::vector<Dialogs::Choice> buttons{{"mine", tr("desktop.project.keepMine")},
                                         {"disk", tr("desktop.project.takeDisk")}};
    if (!conflict.removed && !conflict.path.empty())
        buttons.push_back({"both", tr("desktop.project.keepBoth")});
    buttons.back().kind = ButtonKind::Primary;
    m_needs.dialogs.choose(
        tr("desktop.project.conflictTitle", {{"file", file}}),
        tr(conflict.removed ? "desktop.project.conflictRemoved" : "desktop.project.conflictBody",
           {{"file", file}, {"title", open->project().title}}),
        std::move(buttons), "mine", [this, self = m_self, conflict](const std::string& answer) {
            if (!*self)
                return;
            m_needs.bench.resolve(conflict, answer == "disk"   ? Workbench::Resolution::TakeDisk
                                            : answer == "both" ? Workbench::Resolution::KeepBoth
                                                               : Workbench::Resolution::KeepMine);
        });
}

void ProjectUi::showTransfers()
{
    for (const std::unique_ptr<device::Session>& s : m_needs.devices.sessions())
    {
        const std::string& key = s->key();
        const run::TransferStatus* status = m_needs.runner.transfer(key);
        if (!status)
        {
            m_transfers.erase(key);
            continue;
        }
        std::shared_ptr<Progress>& progress = m_transfers[key];
        if (!progress)
        {
            progress = m_needs.notices.startProgress(status->label);
            progress->setCancel([this, key] { m_needs.runner.cancel(key); });
        }
        std::string title = status->label;
        if (status->fileCount > 1)
            title += fmt::format(" ({}/{})", status->fileIndex, status->fileCount);
        progress->setTitle(std::move(title));
        progress->setDetail(m_needs.devices.label(key));
        progress->setFraction(status->total > 0 ? std::optional(static_cast<float>(status->done) /
                                                                 static_cast<float>(status->total))
                                                : std::nullopt);
    }
    std::erase_if(m_transfers, [&](const auto& entry) { return !m_needs.runner.transfer(entry.first); });
}

void ProjectUi::update()
{
    // Editors of files that are gone, and of projects that were closed.
    for (Document* document : m_needs.editors.documents())
    {
        const auto* file = dynamic_cast<const FileDocument*>(document);
        if (!file)
            continue;
        const OpenProject* open = m_needs.bench.find(file->project());
        if (!open || !open->project().file(file->path()))
            m_needs.editors.discard(file->id());
    }
    std::erase_if(m_documents, [&](const auto& entry) { return !m_needs.editors.has(entry.second); });
    showTransfers();
    regeneratePrograms();
}

void ProjectUi::switchFileMode(int project, const std::string& path)
{
    if (!m_modeSwitch)
        m_modeSwitch = std::make_unique<ModeSwitch>(*this);
    m_modeSwitch->start(project, path);
}

bool ProjectUi::switchingMode() const
{
    return m_modeSwitch && m_modeSwitch->busy();
}

const blocks::CodegenContext& ProjectUi::codegenContext(int project)
{
    Programs& p = m_programs[project];
    if (const OpenProject* open = m_needs.bench.find(project); open && open->revision() != p.revision)
    {
        p.revision = open->revision();
        p.context = programs::codegenContext(open->project());
    }
    return p.context;
}

void ProjectUi::regeneratePrograms()
{
    std::erase_if(m_programs, [&](const auto& entry) { return !m_needs.bench.find(entry.first); });
    for (const auto& open : m_needs.bench.projects())
    {
        const blocks::CodegenContext& context = codegenContext(open->id());
        Programs& p = m_programs[open->id()];
        // The first time a project shows up its files stay as they are (the web app makes a
        // file's Python again only when it is opened).
        if (!p.generated)
            p.generated = context;
        if (*p.generated == context || open->isReadOnly())
            continue;
        p.generated = context;
        std::string libraryError;
        const auto library = blockLibrary(&libraryError);
        if (!library)
            continue;
        std::vector<std::pair<std::string, std::string>> changed;
        for (const project::ProjectFile& file : open->project().files)
        {
            if (file.binary || open->project().mode(file) != project::FileMode::Blocks || project::splitBlocksHeader(file.content).header.empty())
                continue;
            auto content = programs::regenerate(file.content, context, library);
            if (!content)
                base::log::warning("blocks: {} not made again: {}", file.path, content.error().detail);
            else if (*content != file.content)
                changed.emplace_back(file.path, std::move(*content));
        }
        for (auto& [path, content] : changed)
            m_needs.bench.setContent(open->id(), path, std::move(content));
    }
}

} // namespace b2op::ui
