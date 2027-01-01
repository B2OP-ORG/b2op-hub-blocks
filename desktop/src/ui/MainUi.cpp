#include "ui/MainUi.h"
#include "ui/Touch.h"
#include "firmware/FirmwareUi.h"

#include <SDL3/SDL_misc.h>

#include "base/BuildInfo.h"
#include "base/ToolLocator.h"
#include "base/Strings.h"
#include "devices/DevicePanels.h"
#include "devices/HardwareTestDialog.h"
#include "docs/DocsUi.h"
#include "docs/ExamplesUi.h"
#include "docs/SetupPage.h"
#include "i18n/Translations.h"
#include "project/Paths.h"
#include "projects/FileDocument.h"
#include "projects/ProjectPanels.h"
#include "editor/LanguagePanels.h"
#include "editor/LanguageUi.h"
#include "projects/ProjectUi.h"
#include "settings/Schema.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/RichText.h"
#include "ui/Textures.h"
#include "ui/Widgets.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace b2op::ui
{

using i18n::tr;

struct MainUi::Devices
{
    DeviceUi ui;
    ConnectDialog connectDialog{ui};
    HardwareTestDialog testDialog{ui};
};

MainUi::MainUi(Needs needs)
    : m_needs(std::move(needs)), m_builtInPicker(m_dialogs, m_needs.paths.documents.parent_path()),
      m_tools(m_needs.queue, m_needs.paths.tools),
      m_settingsWindow({m_needs.settings.settings(), m_commands, m_picker, m_tools, m_panels,
                        [this] {
                            const std::string code = resolvedLanguage(i18n::kAutomatic);
                            for (const i18n::Language& language : i18n::translations().languages())
                            {
                                if (language.code == code)
                                    return language.name;
                            }
                            return code;
                        },
                        [this] { return tr(m_needs.rendererKey()); }, [this] { return projectsFolder(); }}),
      m_gallery(m_dialogs, m_notices),
      m_devices(std::make_unique<Devices>(DeviceUi{.manager = m_needs.devices,
                                                   .queue = m_needs.queue,
                                                   .settings = m_needs.settings.settings(),
                                                   .dialogs = m_dialogs,
                                                   .notices = m_notices,
                                                   .picker = m_picker,
                                                   .editors = m_editors,
                                                   .panels = m_panels,
                                                   .undo = m_undo,
                                                   .connect = [this] { m_devices->connectDialog.open(); }}))
{
    m_devices->ui.testHardware = [this](const std::string& key) { m_devices->testDialog.open(key); };
    const base::Paths& paths = m_needs.paths;
    m_workbench =
        std::make_unique<project::Workbench>(project::Workbench::Needs{.queue = m_needs.queue,
                                                                       .undo = &m_undo,
                                                                       .stateFile = paths.state / "projects.json",
                                                                       .locks = paths.state / "locks",
                                                                       .defaultWorkspace = projectsFolder()});
    m_records = std::make_unique<run::UploadRecords>(paths.data / "uploads.json");
    m_runner = std::make_unique<run::Runner>(run::Runner::Needs{m_needs.devices, *m_workbench, *m_records, m_needs.queue});
    m_remote = std::make_unique<remote::Sessions>(remote::Sessions::Needs{
        .devices = m_needs.devices, .runner = *m_runner, .bench = *m_workbench, .activeProject = [this] { return m_projects ? m_projects->activeProject() : 0; }});
    m_language = std::make_unique<LanguageUi>(LanguageUi::Needs{.bench = *m_workbench,
                                                                .queue = m_needs.queue,
                                                                .settings = m_needs.settings.settings(),
                                                                .paths = m_needs.paths,
                                                                .notices = m_notices,
                                                                .editors = m_editors,
                                                                .panels = m_panels,
                                                                .setup = m_needs.languageServer});
    m_trust = std::make_unique<live::TrustStore>(paths.state / "live-trust.json");
    m_firmware = std::make_unique<FirmwareUi>(FirmwareUi::Needs{
        .devices = m_needs.devices,
        .queue = m_needs.queue,
        .dialogs = m_dialogs,
        .picker = m_picker,
        .settings = m_needs.settings.settings(),
        .paths = m_needs.paths,
        .findPython =
            [this] {
                base::ToolLocator::Options options;
                options.settings = m_needs.settings.settings().tools();
                options.bundledTools = m_needs.paths.tools;
                return [options](std::stop_token stop) -> base::Result<std::filesystem::path> {
                    base::ToolLookup found = base::ToolLocator(options).locate(base::Tool::Python, stop);
                    if (!found.tool)
                        return base::fail(std::move(found.tool.error()));
                    return found.tool->program;
                };
            },
        .appVersion = std::string(base::appVersion()),
        .openUrl = [](const std::string& url) { SDL_OpenURL(url.c_str()); }});
    m_projects = std::make_unique<ProjectUi>(ProjectUi::Needs{.bench = *m_workbench,
                                                              .runner = *m_runner,
                                                              .records = *m_records,
                                                              .devices = m_needs.devices,
                                                              .remote = *m_remote,
                                                              .trust = *m_trust,
                                                              .queue = m_needs.queue,
                                                              .settings = m_needs.settings.settings(),
                                                              .dialogs = m_dialogs,
                                                              .notices = m_notices,
                                                              .picker = m_picker,
                                                              .editors = m_editors,
                                                              .panels = m_panels,
                                                              .sceneState = paths.state / "scene-editor.json",
                                                              .remoteState = paths.state / "remote-editor.json",
                                                              .remoteInputs = paths.data / "remote-inputs.json"});
    m_projects->setLanguage(m_language.get());
    m_live = std::make_unique<live::LiveRuns>(live::LiveRuns::Needs{
        .devices = m_needs.devices,
        .bench = *m_workbench,
        .queue = m_needs.queue,
        .shims = paths.resources ? *paths.resources / "generated" / "live" : std::filesystem::path(),
        .findPython =
            [this] {
                base::ToolLocator::Options options;
                options.settings = m_needs.settings.settings().tools();
                options.bundledTools = m_needs.paths.tools;
                return [options](std::stop_token stop) -> base::Result<std::filesystem::path> {
                    base::ToolLookup found = base::ToolLocator(options).locate(base::Tool::Python, stop);
                    if (!found.tool)
                        return base::fail(std::move(found.tool.error()));
                    return found.tool->program;
                };
            },
        .message = [this](const std::string& title, const std::string& body) { m_dialogs.message(title, body); },
        .remote = {.controls = [this](const std::string& key) { return m_remote->liveControls(key); },
                   .revision = [this] { return m_remote->revision(); },
                   .apply = [this](const std::string& key, const base::Json& event) { m_remote->programEvent(key, event); }}});
    m_runner->runLive = [this](const std::string& key, const run::RunTarget& target, std::function<void(bool)> done) {
        const project::OpenProject* open = m_workbench->find(target.project);
        if (!open)
        {
            done(false);
            return;
        }
        if (m_trust->isTrusted(open->folder()))
        {
            m_live->start(key, target.project, target.entry, target.path, std::move(done));
            return;
        }
        // Code from elsewhere gets the user's full rights here: once per project, ask first.
        const std::filesystem::path folder = open->folder();
        m_dialogs.confirm({.title = tr("desktop.live.trustTitle"),
                           .body = tr("desktop.live.trustBody", {{"title", open->project().title}}),
                           .confirm = tr("desktop.live.trustConfirm"),
                           .danger = true},
                          [this, key, target, folder, done = std::move(done)](bool yes) {
                              if (!yes)
                              {
                                  done(false);
                                  return;
                              }
                              m_trust->trust(folder);
                              m_live->start(key, target.project, target.entry, target.path, done);
                          });
    };
    m_language->setProjectUi(m_projects.get());
    DeviceUi& devices = m_devices->ui;
    devices.isLive = [this](const std::string& key) { return m_live && m_live->isLive(key); };
    devices.updateFirmware = [this](const std::string& key) { m_firmware->open(key); };
    devices.openSource = [this](const std::string& key, const std::string& file, int line) { return openSource(key, file, line); };
    devices.liveInput = [this](const std::string& key, const std::string& line) { m_live->input(key, line); };
    devices.runProject = [this](const std::string& key) {
        if (const int project = m_projects->activeProject())
            m_runner->runOn(project, key);
    };
    devices.reloadProject = [this](const std::string& key) { m_runner->reloadDevice(key); };
    devices.runsFile = [this](const std::string& key) {
        const int project = m_projects->activeProject();
        const project::OpenProject* open = m_workbench->find(project);
        const std::string entry = open ? m_runner->entryFor(project, key) : std::string();
        return open && open->project().file(entry) ? entry : std::string();
    };
    devices.chooseFile = [this](const std::string& key) {
        const int project = m_projects->activeProject();
        const project::OpenProject* open = m_workbench->find(project);
        const device::Session* session = m_needs.devices.find(key);
        if (!open || !session || session->hello().chipId.empty())
        {
            m_dialogs.message(tr("desktop.devices.chooseFile"), tr("desktop.panels.explorerEmpty"));
            return;
        }
        std::vector<Dialogs::ListItem> items{{"", tr("hubsDialog.notInProject"), {}, !open->project().binding(session->hello().chipId)}};
        for (const project::ProjectFile& file : open->project().files)
        {
            if (!file.binary && project::foldCase(file.path).ends_with(".py") && !project::isSceneFile(file))
            {
                const project::HubBinding* binding = open->project().binding(session->hello().chipId);
                items.push_back({file.path, file.path, {}, binding && binding->entry == file.path});
            }
        }
        m_dialogs.list(tr("desktop.devices.chooseFile"), tr("hubs.hubFileAria", {{"hub", m_needs.devices.label(key)}}),
                       std::move(items), [this, project, key](std::optional<std::string> entry) {
                           const device::Session* now = m_needs.devices.find(key);
                           if (!entry || !now || !m_workbench->find(project))
                               return;
                           m_workbench->change(project, [&](project::Project& p) {
                               p.bind(now->hello().chipId, entry->empty() ? std::nullopt : std::optional(*entry),
                                      now->name());
                               return project::Outcome{};
                           });
                       });
    };
    devices.transfer = [this](const std::string& key) -> std::optional<float> {
        const run::TransferStatus* status = m_runner->transfer(key);
        if (!status)
            return std::nullopt;
        return status->total > 0 ? static_cast<float>(status->done) / static_cast<float>(status->total) : -1.0f;
    };
    m_library = std::make_unique<docs::Library>(paths.resources.value_or(std::filesystem::path()), m_needs.queue);
    m_docs = std::make_unique<DocsUi>(DocsUi::Needs{
        .library = *m_library,
        .editors = m_editors,
        .dialogs = m_dialogs,
        .settings = m_needs.settings.settings(),
        .language = *m_language,
        .openUrl = [](const std::string& url) { SDL_OpenURL(url.c_str()); },
        .openCode =
            [this](const std::string& code) {
                if (!m_projects->newFileWith(m_projects->activeProject(), "example.py", code + "\n"))
                    m_editors.open(std::make_unique<TextDocument>(m_nextUntitled++, code + "\n"));
            },
        .showPanel = [this] { m_panels.show("docs"); }});
    m_projects->setDocs(m_docs.get());
    m_language->setDocs(m_docs.get());
    m_examples = std::make_unique<ExamplesUi>(ExamplesUi::Needs{.folder = paths.resources.value_or(std::filesystem::path()) / "examples",
                                                                .queue = m_needs.queue,
                                                                .devices = m_needs.devices,
                                                                .runner = *m_runner,
                                                                .projects = *m_projects,
                                                                .editors = m_editors,
                                                                .docs = *m_docs});
    devices.checkSetup = [this] { checkSetup(); };
    addPanels();
    addCommands();
    addProjectCommands();
    addDeviceCommands();
    m_projects->reopenLast();
}

MainUi::~MainUi()
{
    // Editors use the projects and the language server: they go first.
    for (Document* document : m_editors.documents())
        m_editors.discard(document->id());
}

void MainUi::addPanels()
{
    // In each area of the shell the containers and their panels keep the order they are added
    // in; a panel that joins another's container must come after it.
    DeviceUi& devices = m_devices->ui;
    m_panels.add(std::make_unique<ExplorerPanel>(*m_projects));
    m_panels.add(std::make_unique<ProjectsPanel>(*m_projects));
    auto search = std::make_unique<SearchPanel>(*m_language, m_dialogs);
    m_search = search.get();
    m_panels.add(std::move(search));
    m_panels.add(std::make_unique<DocsPanel>(*m_docs));
    m_panels.add(std::make_unique<ExamplesPanel>(*m_examples));
    m_panels.add(std::make_unique<DevicesPanel>(devices));
    m_panels.add(std::make_unique<OutlinePanel>(*m_language));
    m_panels.add(std::make_unique<ConsolePanel>(devices));
    m_panels.add(std::make_unique<ProblemsPanel>(*m_language));
    m_panels.add(std::make_unique<InspectorPanel>(devices));
    m_panels.add(std::make_unique<DeviceFilesPanel>(devices));
}

void MainUi::addProjectCommands()
{
    project::Workbench& bench = *m_workbench;
    ProjectUi& projects = *m_projects;
    run::Runner& runner = *m_runner;
    const auto active = [&projects] { return projects.activeProject(); };
    const auto hasProject = [active] { return active() != 0; };
    const auto hasHub = [&runner, active] { return active() != 0 && !runner.runnable().empty(); };
    m_commands.add({.id = "editor.restartLanguageServer",
                    .title = text("desktop.commands.restartLanguageServer"),
                    .icon = icons::kRefreshCw,
                    .run = [this] { m_language->restart(); }});
    m_commands.add({.id = "search.inProjects",
                    .title = text("desktop.commands.searchInProjects"),
                    .icon = icons::kSearch,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_F},
                    .run =
                        [this] {
                            m_search->start(false);
                            m_panels.show("search");
                        }});
    m_commands.add({.id = "search.replaceInProjects",
                    .title = text("desktop.commands.replaceInProjects"),
                    .icon = icons::kReplace,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_H},
                    .run =
                        [this] {
                            m_search->start(true);
                            m_panels.show("search");
                        }});
    m_commands.add({.id = "project.new",
                    .title = text("projects.new"),
                    .icon = icons::kFilePlus,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_N},
                    .run = [&projects, &bench] { projects.newProject(bench.defaultWorkspace()); }});
    m_commands.add({.id = "project.open",
                    .title = text("projects.openFolder"),
                    .icon = icons::kFolderOpen,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_O},
                    .run = [&projects] { projects.pickProjectFolder(); }});
    m_commands.add({.id = "project.openWorkspace",
                    .title = text("projects.openWorkspace"),
                    .icon = icons::kFolderPlus,
                    .run = [&projects] { projects.pickWorkspace(); }});
    m_commands.add({.id = "project.importZip",
                    .title = text("projects.importZip"),
                    .icon = icons::kFileArchive,
                    .run = [&projects, &bench] { projects.importZip(bench.defaultWorkspace()); }});
    m_commands.add({.id = "project.openFromHub",
                    .title = text("projects.openFromHub"),
                    .icon = icons::kCpu,
                    .run = [&projects] { projects.openFromHub(); }});
    m_commands.add({.id = "project.exportZip",
                    .title = text("desktop.project.exportZip"),
                    .icon = icons::kDownload,
                    .run = [&projects, active] { projects.exportZip(active()); },
                    .enabled = hasProject});
    m_commands.add({.id = "project.hubs",
                    .title = text("explorer.hubsBoard"),
                    .icon = icons::kCpu,
                    .run = [&projects, active] { showHubsDialog(projects, active()); },
                    .enabled = hasProject});
    m_commands.add({.id = "project.close",
                    .title = text("desktop.project.close"),
                    .icon = icons::kX,
                    .run = [&projects, active] { projects.closeProject(active()); },
                    .enabled = hasProject});
    m_commands.add({.id = "run.run",
                    .title = text("common.run"),
                    .icon = icons::kPlay,
                    .shortcuts = {ImGuiKey_F5},
                    .run = [&runner, active] { runner.run(active()); },
                    .enabled = hasProject});
    m_commands.add({.id = "run.runFile",
                    .title = text("desktop.commands.runFile"),
                    .icon = icons::kCirclePlay,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_F5},
                    .run =
                        [this, &runner] {
                            if (const auto* file = dynamic_cast<const FileDocument*>(m_editors.active()))
                                runner.runFile(file->project(), file->path());
                        },
                    .enabled = [this] { return dynamic_cast<const FileDocument*>(m_editors.active()) != nullptr; }});
    m_commands.add({.id = "file.switchMode",
                    .title = text("desktop.commands.switchMode"),
                    .icon = icons::kBlocks,
                    .run =
                        [this] {
                            if (const auto* file = dynamic_cast<const FileDocument*>(m_editors.active()))
                                m_projects->switchFileMode(file->project(), file->path());
                        },
                    .enabled =
                        [this] {
                            const auto* file = dynamic_cast<const FileDocument*>(m_editors.active());
                            return file && file->hasTabMenu() && !m_projects->switchingMode();
                        }});
    m_commands.add({.id = "run.reload",
                    .title = text("desktop.commands.reload"),
                    .icon = icons::kRotateCw,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_R},
                    .run = [&runner, active] { runner.reload(active()); },
                    .enabled = hasProject});
    m_commands.add({.id = "run.stop",
                    .title = text("desktop.commands.stopProject"),
                    .icon = icons::kSquare,
                    .run = [&runner, active] { runner.stop(active()); },
                    .enabled = [this, &runner, active] {
                        return std::ranges::any_of(runner.stopTargets(active()), [this](const std::string& key) {
                            const device::Session* s = m_needs.devices.find(key);
                            return s && s->isRunning();
                        });
                    }});
    m_commands.add({.id = "run.upload",
                    .title = text("explorer.uploadChanged"),
                    .icon = icons::kUpload,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_U},
                    .run = [&runner, active] { runner.upload(active(), false); },
                    .enabled = hasHub});
    m_commands.add({.id = "run.uploadAll",
                    .title = text("explorer.uploadAll"),
                    .icon = icons::kUpload,
                    .run = [&runner, active] { runner.upload(active(), true); },
                    .enabled = hasHub});
}

void MainUi::addDeviceCommands()
{
    device::DeviceManager& manager = m_needs.devices;
    const auto active = [&manager] { return manager.active(); };
    m_commands.add({.id = "hub.connect",
                    .title = text("desktop.commands.connect"),
                    .icon = icons::kPlug,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_D},
                    .run = [this] { m_devices->ui.connect(); }});
    m_commands.add({.id = "hub.stop",
                    .title = text("desktop.commands.stopProgram"),
                    .icon = icons::kSquare,
                    .shortcuts = {ImGuiMod_Shift | ImGuiKey_F5},
                    .run = [&manager, active] { manager.stopProgram(active()->key()); },
                    .enabled = [active] { return active() && active()->isRunning(); }});
    m_commands.add({.id = "hub.disconnect",
                    .title = text("desktop.commands.disconnect"),
                    .icon = icons::kPower,
                    .run = [&manager, active] { manager.disconnect(active()->key()); },
                    .enabled = [active] { return active() && !active()->isClosing(); }});
    m_commands.add({.id = "hub.updateFirmware",
                    .title = text("desktop.commands.updateFirmware"),
                    .icon = icons::kDownload,
                    .run = [this, active] { m_firmware->open(active() ? active()->key() : std::string()); },
                    .enabled = [this] { return !m_firmware->isOpen(); }});
    m_commands.add({.id = "view.clearConsole",
                    .title = text("desktop.commands.clearConsole"),
                    .icon = icons::kEraser,
                    .run = [&manager] { manager.console().clear(); },
                    .enabled = [&manager] { return !manager.console().lines().empty(); }});
}

void MainUi::addCommands()
{
    settings::Settings& s = m_needs.settings.settings();
    const auto hasEditor = [this] { return m_editors.active() != nullptr; };
    const auto severalEditors = [this] { return m_editors.count() > 1; };

    m_commands.add({.id = "file.newText",
                    .title = text("desktop.commands.newText"),
                    .icon = icons::kFilePlus,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_N},
                    .run = [this] { m_editors.open(std::make_unique<TextDocument>(m_nextUntitled++)); }});
    m_commands.add({.id = "edit.undo",
                    .title = text("desktop.commands.undo"),
                    .icon = icons::kUndo2,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_Z},
                    .run = [this] { m_undo.undo(); },
                    .enabled = [this] { return m_undo.canUndo(); },
                    .repeats = true});
    m_commands.add({.id = "edit.redo",
                    .title = text("desktop.commands.redo"),
                    .icon = icons::kRedo2,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_Y, ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z},
                    .run = [this] { m_undo.redo(); },
                    .enabled = [this] { return m_undo.canRedo(); },
                    .repeats = true});
    m_commands.add({.id = "editor.close",
                    .title = text("desktop.commands.closeEditor"),
                    .icon = icons::kX,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_W},
                    .run = [this] { m_editors.close(m_editors.active()->id()); },
                    .enabled = hasEditor});
    m_commands.add({.id = "editor.next",
                    .title = text("desktop.commands.nextEditor"),
                    .icon = icons::kArrowRight,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_PageDown},
                    .run = [this] { m_editors.activateNext(1); },
                    .enabled = severalEditors});
    m_commands.add({.id = "editor.previous",
                    .title = text("desktop.commands.previousEditor"),
                    .icon = icons::kArrowLeft,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_PageUp},
                    .run = [this] { m_editors.activateNext(-1); },
                    .enabled = severalEditors});
    m_commands.add({.id = "app.settings",
                    .title = text("desktop.commands.settings"),
                    .icon = icons::kSettings,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_Comma},
                    .run = [this] { m_settingsWindow.open(); }});
    m_panels.openSettings = [this] { m_settingsWindow.open(); };
    m_commands.add({.id = "app.quit",
                    .title = text("desktop.commands.quit"),
                    .icon = icons::kLogOut,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_Q},
                    .run = [this] { requestQuit(); }});

    m_commands.add({.id = "view.palette",
                    .title = text("desktop.commands.palette"),
                    .icon = icons::kCommand,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_P},
                    .run = [this] { m_palette.open(); }});
    for (const PanelRegistry::Entry& entry : m_panels.all())
    {
        const Panel& panel = *entry.panel;
        m_commands.add({.id = "view.panel." + panel.id(),
                        .title = [&panel] { return tr("desktop.commands.togglePanel", {{"panel", panel.title()}}); },
                        .icon = panel.icon(),
                        .run = [this, id = panel.id()] { m_panels.setOpen(id, !m_panels.isOpen(id)); },
                        .checked = [this, id = panel.id()] { return m_panels.isOpen(id); }});
    }
    // As in VSCode, where the keys are free here: Ctrl+0 resets the zoom and Ctrl+Shift+D connects.
    for (const PanelRegistry::Entry& entry : m_panels.all())
    {
        const Panel& panel = *entry.panel;
        std::vector<Shortcut> keys;
        if (panel.id() == "explorer")
            keys = {ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_E};
        else if (panel.id() == "console")
            keys = {ImGuiMod_Ctrl | ImGuiKey_GraveAccent};
        m_commands.add({.id = "view.focus." + panel.id(),
                        .title = [&panel] { return tr("desktop.commands.focusPanel", {{"panel", panel.title()}}); },
                        .icon = panel.icon(),
                        .shortcuts = std::move(keys),
                        .run = [this, id = panel.id()] { m_panels.show(id); }});
    }
    m_commands.add({.id = "view.focusPrimary",
                    .title = text("desktop.shell.focusPrimary"),
                    .icon = icons::kPanelLeft,
                    .run = [this] { m_panels.focusArea(ShellArea::Primary); }});
    m_commands.add({.id = "view.togglePrimary",
                    .title = text("desktop.shell.primary"),
                    .icon = icons::kPanelLeft,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_B},
                    .run = [this] { m_panels.toggleArea(ShellArea::Primary); },
                    .checked = [this] { return m_panels.isAreaShown(ShellArea::Primary); }});
    m_commands.add({.id = "view.toggleSecondary",
                    .title = text("desktop.shell.secondary"),
                    .icon = icons::kPanelRight,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiMod_Alt | ImGuiKey_B},
                    .run = [this] { m_panels.toggleArea(ShellArea::Secondary); },
                    .checked = [this] { return m_panels.isAreaShown(ShellArea::Secondary); }});
    m_commands.add({.id = "view.togglePanel",
                    .title = text("desktop.shell.panel"),
                    .icon = icons::kPanelBottom,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_J},
                    .run = [this] { m_panels.toggleArea(ShellArea::Panel); },
                    .checked = [this] { return m_panels.isAreaShown(ShellArea::Panel); }});
    m_commands.add({.id = "view.maximisePanel",
                    .title = text("desktop.shell.maximisePanel"),
                    .icon = icons::kMaximize2,
                    .run = [this] { m_panels.toggleMaximised(); },
                    .checked = [this] { return m_panels.model().area(ShellArea::Panel).maximised; }});
    m_commands.add({.id = "view.switchSidebarSide",
                    .title = text("desktop.shell.switchSide"),
                    .icon = icons::kArrowLeftRight,
                    .run = [this] { m_panels.switchSide(); }});
    m_commands.add({.id = "view.resetLayout",
                    .title = text("desktop.commands.resetLayout"),
                    .icon = icons::kPanelsTopLeft,
                    .run = [this] { m_layout.reset(); }});
    m_commands.add({.id = "view.zoomIn",
                    .title = text("desktop.commands.zoomIn"),
                    .icon = icons::kZoomIn,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_Equal, ImGuiMod_Ctrl | ImGuiKey_KeypadAdd},
                    .run = [this] { zoomBy(1); }});
    m_commands.add({.id = "view.zoomOut",
                    .title = text("desktop.commands.zoomOut"),
                    .icon = icons::kZoomOut,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_Minus, ImGuiMod_Ctrl | ImGuiKey_KeypadSubtract},
                    .run = [this] { zoomBy(-1); }});
    m_commands.add({.id = "view.zoomReset",
                    .title = text("desktop.commands.zoomReset"),
                    .icon = icons::kSearch,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_0, ImGuiMod_Ctrl | ImGuiKey_Keypad0},
                    .run = [&s] { s.reset(settings::kZoom.path); }});
    m_commands.add({.id = "view.darkMode",
                    .title = text("desktop.commands.darkMode"),
                    .icon = icons::kMoon,
                    .run = [&s] { s.set(settings::kDarkMode, !s.get(settings::kDarkMode)); },
                    .checked = [&s] { return s.get(settings::kDarkMode); }});
    m_commands.add({.id = "help.docs",
                    .title = text("desktop.docs.command"),
                    .icon = icons::kBookOpen,
                    .run = [this] { m_panels.show("docs"); }});
    m_commands.add({.id = "help.context",
                    .title = text("desktop.commands.contextHelp"),
                    .icon = icons::kCircleHelp,
                    .shortcuts = {ImGuiKey_F1},
                    .run = [this] { contextHelp(); }});
    m_commands.add({.id = "help.gettingStarted",
                    .title = text("docs.guideGroups.startHere"),
                    .icon = icons::kBookOpen,
                    .run = [this] { m_docs->open("guide:getting-started"); }});
    m_commands.add({.id = "help.examples",
                    .title = text("sidebar.tabs.examples"),
                    .icon = icons::kLightbulb,
                    .run = [this] { m_panels.show("examples"); }});
    m_commands.add({.id = "help.checkSetup",
                    .title = text("desktop.setup.command"),
                    .icon = icons::kWrench,
                    .run = [this] { checkSetup(); }});
    m_commands.add({.id = "help.about", .title = text("desktop.commands.about"), .icon = icons::kInfo, .run = [this] {
                        showAbout();
                    }});
}

std::string MainUi::resolvedLanguage(std::string_view setting) const
{
    return i18n::resolveLanguage(setting, m_needs.systemLanguages, i18n::translations().languages());
}

void MainUi::checkSetup()
{
    if (m_editors.has(SetupPage::kId))
    {
        m_editors.activate(SetupPage::kId);
        return;
    }
    m_editors.open(std::make_unique<SetupPage>(
        SetupPage::Needs{.queue = m_needs.queue,
                         .setup =
                             [this] {
                                 base::ToolLocator::Options tools;
                                 tools.settings = m_needs.settings.settings().tools();
                                 tools.bundledTools = m_needs.paths.tools;
                                 return setup::Needs{.paths = m_needs.paths,
                                                     .tools = std::move(tools),
                                                     .bluetooth = m_needs.devices.bluetooth(),
                                                     .serial = m_needs.devices.serialPorts()};
                             },
                         .openSettings = [this] { m_settingsWindow.open(); }}));
}

void MainUi::contextHelp()
{
    const ImGuiWindow* window = ImGui::GetCurrentContext()->NavWindow;
    const std::string name = window ? window->RootWindow->Name : "";
    if (const std::size_t panel = name.find("###panel:"); panel != std::string::npos)
    {
        const std::string id = name.substr(panel + 9);
        if (id == "docs")
            m_panels.show("docs");
        else
            m_docs->helpFor(&docs::HelpTable::places, id, "guide:getting-started");
        return;
    }
    // Nothing has the focus after a click on an empty place: the editor in use counts.
    if (Document* document = m_editors.active(); document && document->help())
        return;
    m_docs->helpFor(&docs::HelpTable::places, "start", "guide:getting-started");
}

void MainUi::zoomBy(double steps)
{
    settings::Settings& s = m_needs.settings.settings();
    s.set(settings::kZoom, s.get(settings::kZoom) + steps * settings::kZoom.step);
}

std::filesystem::path MainUi::projectsFolder() const
{
    const std::string chosen = m_needs.settings.settings().get(settings::kProjectsFolder);
    return chosen.empty() ? m_needs.paths.documents / "B2OP" : base::pathFromUtf8(chosen);
}

void MainUi::applySettings()
{
    const settings::Settings& s = m_needs.settings.settings();
    if (m_appliedRevision == s.revision())
        return;
    m_appliedRevision = s.revision();
    i18n::translations().setLanguage(resolvedLanguage(s.get(settings::kLanguage)));
    m_commands.loadShortcuts(s);
    const auto rule = [&](const settings::ChoiceSetting& mode, const settings::NumberSetting& delay) {
        const std::string value(s.get(mode));
        return run::ReloadRule{value == "delay"   ? run::ReloadRule::Mode::Delay
                               : value == "focus" ? run::ReloadRule::Mode::Focus
                                                  : run::ReloadRule::Mode::Off,
                               std::chrono::milliseconds(static_cast<long long>(s.get(delay) * 1000))};
    };
    m_runner->setReloadRules({rule(settings::kReloadBlocksMode, settings::kReloadBlocksDelay),
                              rule(settings::kReloadScenesMode, settings::kReloadScenesDelay),
                              rule(settings::kReloadPythonMode, settings::kReloadPythonDelay)});
    m_workbench->setDefaultWorkspace(projectsFolder());
    m_needs.devices.setOptions({.autoReconnect = s.get(settings::kAutoReconnect),
                                .bleEchoOverUsb = s.get(settings::kBleEchoOverUsb),
                                .simulatedHubs = m_needs.simulatedHubs || s.get(settings::kSimulatedHubs)});
}

void MainUi::prepareFrame(float displayScale)
{
    beginTouchFrame();
    applySettings();
    const settings::Settings& s = m_needs.settings.settings();
    applyLook(s.get(settings::kDarkMode), displayScale * static_cast<float>(s.get(settings::kZoom)));
}

void MainUi::requestQuit()
{
    if (m_quitting)
        return;
    // Everything is saved on the way out; what cannot be is asked about.
    if (m_workbench->saveAllNow())
    {
        m_editors.requestQuit(m_needs.quit);
        return;
    }
    std::string list;
    for (const project::OpenProject* open : m_workbench->unsaved())
        list += "\n• " + open->project().title + (open->saveError() ? ": " + tr(*open->saveError()) : std::string());
    m_quitting = true;
    m_dialogs.choose(tr("desktop.project.quitUnsavedTitle"), tr("desktop.project.quitUnsavedBody") + list,
                     {{"cancel", tr("common.cancel")},
                      {"quit", tr("desktop.project.quitAnyway"), ButtonKind::Danger},
                      {"retry", tr("desktop.project.tryAgain"), ButtonKind::Primary}},
                     "cancel", [this](const std::string& answer) {
                         m_quitting = false;
                         if (answer == "retry")
                             requestQuit();
                         else if (answer == "quit")
                             m_editors.requestQuit(m_needs.quit);
                     });
}

std::optional<std::chrono::steady_clock::time_point> MainUi::nextWake() const
{
    std::optional<std::chrono::steady_clock::time_point> wake = m_workbench->nextWake();
    if (const auto reload = m_runner->nextWake())
        wake = wake ? std::min(*wake, *reload) : *reload;
    if (const auto language = m_language->nextWake())
        wake = wake ? std::min(*wake, *language) : *language;
    if (const auto live = m_live->nextWake())
        wake = wake ? std::min(*wake, *live) : *live;
    return wake;
}

void MainUi::tick(std::chrono::steady_clock::time_point now)
{
    m_workbench->tick(now);
    m_runner->tick(now);
    m_remote->tick();
    // A Python waits for each hub while a project has live mode on.
    m_live->setPrepared(std::ranges::any_of(m_workbench->projects(), [](const auto& open) { return open->project().liveMode(); }));
    m_live->tick(now);
    m_firmware->tick(now);
    m_language->tick(now);
}

void MainUi::windowFocus(bool focused)
{
    if (focused)
    {
        m_workbench->checkDisk();
        return;
    }
    m_workbench->saveSoon();
    m_runner->editorLeft();
    // Safety: a robot must not keep driving because a release never came.
    m_remote->releaseAll();
}

bool MainUi::openSource(const std::string& key, const std::string& file, int line)
{
    // The project the hub ran last, else the one in front, else any: the file as it is in the
    // project ("lib/x.py", live mode), in its folder, or on the hub ("/sd/robot/lib/x.py").
    std::vector<int> projects;
    if (const std::optional<run::RunTarget> last = m_runner->lastRun(key); last && last->project > 0)
    {
        // An example: other projects have a main.py too, but not this one.
        if (const project::OpenProject* open = m_workbench->find(last->project); open && open->isTemporary())
            return m_examples->openSource(*open, file, line);
        projects.push_back(last->project);
    }
    if (const int active = m_projects->activeProject(); active > 0)
        projects.push_back(active);
    for (const auto& open : m_workbench->projects())
        projects.push_back(open->id());
    const std::string wanted = [&] {
        std::string f = file;
        std::ranges::replace(f, '\\', '/');
        return f;
    }();
    for (const int id : projects)
    {
        const project::OpenProject* open = m_workbench->find(id);
        if (!open)
            continue;
        std::string folder = base::pathToUtf8(open->folder());
        std::ranges::replace(folder, '\\', '/');
        std::string relative = wanted;
        if (relative.starts_with(folder + "/"))
            relative = relative.substr(folder.size() + 1);
        std::string best;
        for (const project::ProjectFile& f : open->project().files)
        {
            if (f.binary)
                continue;
            if (f.path == relative)
            {
                best = f.path;
                break;
            }
            if (relative.ends_with("/" + f.path) && f.path.size() > best.size())
                best = f.path;
        }
        if (best.empty())
            continue;
        const std::size_t row = line > 0 ? static_cast<std::size_t>(line - 1) : 0;
        m_language->reveal({open->folder() / base::pathFromUtf8(best), {{row, 0}, {row, 0}}});
        return true;
    }
    return false;
}

void MainUi::windowHidden()
{
    m_remote->releaseAll();
}

void MainUi::dropped(const std::vector<std::filesystem::path>& paths)
{
    m_projects->dropped(paths);
}

void MainUi::watchEditorFocus()
{
    // Leaving the editor counts for auto-reload: another tab, another panel.
    const Document* active = m_editors.active();
    const ImGuiWindow* focused = ImGui::GetCurrentContext()->NavWindow;
    const bool inEditor = active && focused && std::string_view(focused->Name).find("###doc:") != std::string_view::npos;
    const std::string now = inEditor ? active->id() : std::string();
    if (!m_focusedEditor.empty() && now != m_focusedEditor)
        m_runner->editorLeft();
    m_focusedEditor = now;
}

void MainUi::drawEditorTabBars()
{
    const auto nodeOf = [](const Document* document) -> ImGuiDockNode* {
        const ImGuiWindow* window =
            document ? ImGui::FindWindowByName(("###doc:" + document->id()).c_str()) : nullptr;
        return window ? window->DockNode : nullptr;
    };
    // The run buttons go with the editor in use, whichever editor of its tab bar comes first.
    const int project = m_projects->activeProject();
    const ImGuiDockNode* runNode = project != 0 ? nodeOf(m_editors.active()) : nullptr;
    std::vector<ImGuiDockNode*> nodes;
    for (const Document* document : m_editors.documents())
    {
        ImGuiDockNode* node = nodeOf(document);
        if (!node || std::ranges::contains(nodes, node) || !ImGui::DockNodeBeginAmendTabBar(node))
            continue;
        nodes.push_back(node);
        if (node == runNode)
            drawRunButtons(project);
        drawTabScrollbar(*node->TabBar);
        ImGui::DockNodeEndAmendTabBar();
    }
}

void MainUi::drawRunButtons(int project)
{
    // A group of their own at the right end, apart from the tabs: a gap with a line in it, and a
    // background behind the buttons, which have none of their own.
    const ImGuiTabBar& bar = *ImGui::GetCurrentTabBar();
    const float gap = px(17);
    ImGui::TabItemSpacing("##runGap", ImGuiTabItemFlags_Trailing, gap);
    // Where the buttons are, as laid out for this frame.
    float left = FLT_MAX;
    float right = -FLT_MAX;
    for (const ImGuiTabItem& tab : bar.Tabs)
    {
        if ((tab.Flags & ImGuiTabItemFlags_Trailing) && !(tab.Flags & ImGuiTabItemFlags_Invisible))
        {
            left = std::min(left, bar.BarRect.Min.x + tab.Offset);
            right = std::max(right, bar.BarRect.Min.x + tab.Offset + tab.Width);
        }
    }
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    if (left < right)
    {
        const float top = bar.BarRect.Min.y + px(3);
        const float bottom = bar.BarRect.Max.y - px(3);
        const float divider = std::round(left - gap / 2);
        draw.AddLine({divider, top + px(2)}, {divider, bottom - px(2)}, palette().border, px(1));
        draw.AddRectFilled({left - px(2), top}, {right + px(2), bottom}, palette().surface, px(5));
        draw.AddRect({left - px(2), top}, {right + px(2), bottom}, palette().border, px(5));
    }

    const auto tabButton = [](const char* id, const char* icon, const std::string& tip, bool enabled = true,
                              ImU32 colour = 0) {
        ImGui::BeginDisabled(!enabled);
        if (colour)
            ImGui::PushStyleColor(ImGuiCol_Text, colour);
        const bool pressed = ImGui::TabItemButton((std::string(icon) + "##" + id).c_str(),
                                                  ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip);
        if (colour)
            ImGui::PopStyleColor();
        ImGui::EndDisabled();
        tooltip(tip);
        return pressed;
    };
    const auto title = [this](const char* id) {
        const Command& command = *m_commands.find(id);
        const std::string keys = toString(m_commands.shortcut(command));
        return command.title() + (keys.empty() ? "" : "  (" + keys + ")");
    };
    const bool running = !m_runner->stopTargets(project).empty() &&
                         std::ranges::any_of(m_runner->stopTargets(project), [this](const std::string& key) {
                             const device::Session* s = m_needs.devices.find(key);
                             return s && s->isRunning();
                         });
    const bool hubs = !m_runner->runnable().empty();
    ImGui::PushStyleColor(ImGuiCol_Tab, 0);
    ImGui::PushStyleColor(ImGuiCol_TabDimmed, 0);
    if (tabButton("upload", icons::kUpload, title("run.upload"), hubs))
        m_commands.run("run.upload");
    if (tabButton("stop", icons::kSquare, title("run.stop"), running))
        m_commands.run("run.stop");
    if (tabButton("reload", icons::kRotateCw, title("run.reload"), hubs))
        m_commands.run("run.reload");
    // Live mode, per project (its manifest's settings, as in the web app).
    const project::OpenProject* open = m_workbench->find(project);
    const bool live = open && open->project().liveMode();
    if (tabButton("live", icons::kZap, tr(live ? "desktop.live.onTitle" : "desktop.live.offTitle"), open && !open->isReadOnly(),
                  live ? palette().warnText : palette().dimText) &&
        open)
        m_workbench->change(project, [live](project::Project& p) {
            p.settings["liveMode"] = !live;
            return project::Outcome{};
        });
    if (tabButton("run", icons::kPlay, live ? title("run.run") + "\n" + tr("desktop.live.runTitle") : title("run.run"), hubs, palette().okText))
        m_commands.run("run.run");
    ImGui::PopStyleColor(2);
}

void MainUi::draw()
{
    if (!m_settingsWindow.isRecording())
        m_commands.handleShortcuts();
    m_projects->update();
    m_language->update();
    m_docs->update();
    collectTextures();
    drawMenuBar();
    m_editors.arrange();
    m_panels.layout();
    m_layout.draw();
    if (m_editors.count() == 0)
        drawStartPage(*m_projects, m_layout.centralNode(),
                      {.examples = [this] { m_commands.run("help.examples"); },
                       .gettingStarted = [this] { m_commands.run("help.gettingStarted"); },
                       .connect = [this] { m_commands.run("hub.connect"); },
                       .checkSetup = [this] { checkSetup(); }});
    m_panels.draw();
    m_editors.draw(m_layout.centralNode());
    drawEditorTabBars();
    watchEditorFocus();
    m_settingsWindow.draw();
    if (m_needs.gallery)
        m_gallery.draw();
    m_palette.draw();
    m_devices->testDialog.update();
    m_dialogs.draw();
    m_notices.draw();
}

void MainUi::drawMenuBar()
{
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {px(8), px(5)});
    const bool visible = ImGui::BeginMainMenuBar();
    ImGui::PopStyleVar();
    if (!visible)
        return;
    const auto menu = [&](const char* key, auto&& content) {
        // The id keeps an open menu open when the language changes.
        if (ImGui::BeginMenu((tr(key) + "###" + key).c_str()))
        {
            content();
            ImGui::EndMenu();
        }
    };
    const auto item = [&](std::string_view id) { m_commands.menuItem(id); };

    menu("desktop.menu.file", [&] {
        item("project.new");
        item("project.open");
        item("project.openWorkspace");
        item("project.importZip");
        item("project.openFromHub");
        ImGui::Separator();
        item("project.exportZip");
        item("project.hubs");
        item("project.close");
        ImGui::Separator();
        item("file.newText");
        item("editor.close");
        ImGui::Separator();
        item("app.settings");
        ImGui::Separator();
        item("app.quit");
    });
    menu("desktop.menu.edit", [&] {
        item("edit.undo");
        item("edit.redo");
    });
    menu("desktop.menu.view", [&] {
        item("view.palette");
        ImGui::Separator();
        menu("desktop.menu.panels", [&] {
            for (const PanelRegistry::Entry& entry : m_panels.all())
            {
                const Panel& panel = *entry.panel;
                const std::string label = std::string(panel.icon()) + "  " + panel.title() + "###" + panel.id();
                if (ImGui::MenuItem(label.c_str(), nullptr, m_panels.isOpen(panel.id())))
                    m_commands.run("view.panel." + panel.id());
            }
        });
        menu("desktop.shell.layout", [&] {
            item("view.togglePrimary");
            item("view.toggleSecondary");
            item("view.togglePanel");
            item("view.maximisePanel");
            ImGui::Separator();
            item("view.switchSidebarSide");
            settings::Settings& s = m_needs.settings.settings();
            const auto choices = [&](const char* key, const settings::ChoiceSetting& setting,
                                     std::span<const char* const> labels, bool enabled) {
                if (!ImGui::BeginMenu((tr(key) + "###" + key).c_str(), enabled))
                    return;
                for (std::size_t i = 0; i < setting.values.size(); ++i)
                {
                    if (ImGui::MenuItem(tr(labels[i]).c_str(), nullptr, s.get(setting) == setting.values[i]))
                        s.set(setting, setting.values[i]);
                }
                ImGui::EndMenu();
            };
            constexpr std::array kPositions{"desktop.shell.bottom", "desktop.shell.top", "desktop.shell.left",
                                            "desktop.shell.right"};
            constexpr std::array kAlignments{"desktop.shell.center", "desktop.shell.justify", "desktop.shell.left",
                                             "desktop.shell.right"};
            const std::string_view position = s.get(settings::kPanelPosition);
            choices("desktop.shell.position", settings::kPanelPosition, kPositions, true);
            choices("desktop.shell.alignment", settings::kPanelAlignment, kAlignments,
                    position == "bottom" || position == "top");
            ImGui::Separator();
            item("view.resetLayout");
        });
        ImGui::Separator();
        item("editor.next");
        item("editor.previous");
        ImGui::Separator();
        item("view.zoomIn");
        item("view.zoomOut");
        item("view.zoomReset");
        ImGui::Separator();
        item("view.darkMode");
    });
    menu("desktop.menu.run", [&] {
        item("run.run");
        item("run.runFile");
        item("run.reload");
        item("run.stop");
        ImGui::Separator();
        item("run.upload");
        item("run.uploadAll");
    });
    menu("sidebar.tabs.devices", [&] {
        item("hub.connect");
        ImGui::Separator();
        item("hub.stop");
        item("hub.disconnect");
        ImGui::Separator();
        item("view.clearConsole");
    });
    menu("desktop.menu.help", [&] {
        item("help.context");
        item("help.docs");
        item("help.gettingStarted");
        item("help.examples");
        ImGui::Separator();
        item("help.checkSetup");
        ImGui::Separator();
        item("help.about");
    });
    drawTitleBar(ImGui::GetCursorScreenPos().x);
    ImGui::EndMainMenuBar();
}

bool MainUi::ownTitleBar() const
{
    return m_needs.window.minimise && !m_needs.settings.settings().get(settings::kSystemTitleBar);
}

bool MainUi::movesWindow(ImVec2 pos) const
{
    const auto& area = m_moveArea;
    if (!ownTitleBar() || area.window == 0 || pos.x < area.min.x || pos.x >= area.max.x || pos.y < area.min.y ||
        pos.y >= area.max.y)
        return false;
    // Not where a menu or another window covers the bar.
    ImGuiWindow* hovered = nullptr;
    ImGui::FindHoveredWindowEx(pos, true, &hovered, nullptr);
    return hovered && hovered->ID == area.window;
}

void MainUi::drawTitleBar(float menusEnd)
{
    const project::OpenProject* open = m_workbench->find(m_projects->activeProject());
    m_windowTitle = open ? open->project().title + " - " + std::string(base::kAppName) : std::string(base::kAppName);
    m_moveArea = {};
    if (!ownTitleBar())
        return;

    ImGuiWindow* bar = ImGui::GetCurrentWindow();
    const ImRect rect = bar->MenuBarRect();
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const float buttonWidth = std::round(rect.GetHeight() * 1.5f);
    const float buttonsStart = rect.Max.x - 3 * buttonWidth;
    m_moveArea = {{menusEnd, rect.Min.y}, {buttonsStart, rect.Max.y}, bar->ID};

    // In the middle of the bar, or as near to it as the menus let it be.
    const float gap = px(16);
    const float left = menusEnd + gap;
    const float right = buttonsStart - gap;
    const ImVec2 size = ImGui::CalcTextSize(m_windowTitle.c_str());
    if (right - left > px(40))
    {
        const float x = std::clamp(std::round(rect.GetCenter().x - size.x / 2), left, std::max(left, right - size.x));
        const float y = std::round(rect.GetCenter().y - size.y / 2);
        ImGui::PushStyleColor(ImGuiCol_Text, palette().dimText);
        ImGui::RenderTextEllipsis(&draw, {x, y}, {right, y + size.y}, right, m_windowTitle.c_str(), nullptr, &size);
        ImGui::PopStyleColor();
    }

    // Drawn with lines like those of the system, not with icons.
    const auto windowButton = [&](const char* id, int index, const std::string& tip, bool close, auto&& glyph) {
        const ImVec2 min{buttonsStart + static_cast<float>(index) * buttonWidth, rect.Min.y};
        const ImVec2 max{min.x + buttonWidth, rect.Max.y};
        ImGui::SetCursorScreenPos(min);
        const bool pressed = ImGui::InvisibleButton(id, {max.x - min.x, max.y - min.y});
        const bool hovered = ImGui::IsItemHovered();
        const bool held = ImGui::IsItemActive();
        constexpr ImU32 kCloseBg = IM_COL32(0xC4, 0x2B, 0x1C, 0xFF);
        if (hovered || held)
            draw.AddRectFilled(min, max,
                               close  ? withAlpha(kCloseBg, held ? 0.8f : 1)
                               : held ? palette().activeBg
                                      : palette().hoverBg);
        const ImU32 colour = close && (hovered || held) ? IM_COL32_WHITE : palette().text;
        // On whole pixels: lines and rectangles add half a pixel, so that thin lines stay sharp.
        const ImVec2 centre{std::floor((min.x + max.x) / 2), std::floor((min.y + max.y) / 2)};
        glyph(centre, std::round(px(5)), std::max(1.0f, std::round(px(1))), colour);
        tooltip(tip);
        return pressed;
    };
    const bool maximised = m_needs.window.maximised();
    if (windowButton("##minimise", 0, tr("desktop.window.minimise"), false,
                     [&](ImVec2 c, float r, float w, ImU32 colour) {
                         draw.AddLine({c.x - r - 0.5f, c.y}, {c.x + r - 0.5f, c.y}, colour, w);
                     }))
        m_needs.window.minimise();
    if (windowButton("##maximise", 1, tr(maximised ? "desktop.window.restore" : "desktop.window.maximise"), false,
                     [&](ImVec2 c, float r, float w, ImU32 colour) {
                         if (!maximised)
                         {
                             draw.AddRect({c.x - r, c.y - r}, {c.x + r, c.y + r}, colour, 0, w);
                             return;
                         }
                         // Two windows, the front one lower left.
                         const float o = std::round(r / 2.5f);
                         draw.AddRect({c.x - r, c.y - r + o}, {c.x + r - o, c.y + r}, colour, 0, w);
                         const float h = 0.5f; // paths do not add it
                         draw.PathLineTo({c.x - r + o + h, c.y - r + o + h});
                         draw.PathLineTo({c.x - r + o + h, c.y - r + h});
                         draw.PathLineTo({c.x + r - h, c.y - r + h});
                         draw.PathLineTo({c.x + r - h, c.y + r - o - h});
                         draw.PathLineTo({c.x + r - o - h, c.y + r - o - h});
                         draw.PathStroke(colour, w);
                     }))
        m_needs.window.toggleMaximised();
    if (windowButton("##close", 2, tr("desktop.window.close"), true, [&](ImVec2 c, float r, float w, ImU32 colour) {
            draw.AddLine({c.x - r, c.y - r}, {c.x + r - 1, c.y + r - 1}, colour, w);
            draw.AddLine({c.x - r, c.y + r - 1}, {c.x + r - 1, c.y - r}, colour, w);
        }))
        requestQuit();
}

void MainUi::showAbout()
{
    m_dialogs.custom(std::string(base::kAppName), 420, [this] {
        ImGui::TextUnformatted(tr("desktop.about.version", {{"version", std::string(base::appVersion())}}).c_str());
        helpText(tr("desktop.about.drawing", {{"renderer", tr(m_needs.rendererKey())}}));
        ImGui::Dummy({0, px(4)});
        richText(tr("desktop.about.licence"));
        ImGui::Dummy({0, px(6)});
        const std::string ok = tr("common.ok");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - buttonWidth(ok));
        const bool pressed = button(ok, {.kind = ButtonKind::Primary});
        if (ImGui::IsWindowAppearing())
            ImGui::SetItemDefaultFocus();
        return !pressed;
    });
}

} // namespace b2op::ui
