#include "ui/MainUi.h"

#include "base/BuildInfo.h"
#include "base/Strings.h"
#include "devices/DevicePanels.h"
#include "devices/HardwareTestDialog.h"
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
                                                   .connect = [this] { m_devices->connectDialog.open(); }}))
{
    m_devices->ui.testHardware = [this](const std::string& key) { m_devices->testDialog.open(key); };
    const base::Paths& paths = m_needs.paths;
    m_workbench =
        std::make_unique<project::Workbench>(project::Workbench::Needs{.queue = m_needs.queue,
                                                                       .stateFile = paths.state / "projects.json",
                                                                       .locks = paths.state / "locks",
                                                                       .defaultWorkspace = projectsFolder()});
    m_records = std::make_unique<run::UploadRecords>(paths.data / "uploads.json");
    m_runner = std::make_unique<run::Runner>(run::Runner::Needs{m_needs.devices, *m_workbench, *m_records, m_needs.queue});
    m_language = std::make_unique<LanguageUi>(LanguageUi::Needs{.bench = *m_workbench,
                                                                .queue = m_needs.queue,
                                                                .settings = m_needs.settings.settings(),
                                                                .paths = m_needs.paths,
                                                                .notices = m_notices,
                                                                .editors = m_editors,
                                                                .panels = m_panels,
                                                                .setup = m_needs.languageServer});
    m_projects = std::make_unique<ProjectUi>(ProjectUi::Needs{.bench = *m_workbench,
                                                              .runner = *m_runner,
                                                              .records = *m_records,
                                                              .devices = m_needs.devices,
                                                              .queue = m_needs.queue,
                                                              .settings = m_needs.settings.settings(),
                                                              .dialogs = m_dialogs,
                                                              .notices = m_notices,
                                                              .picker = m_picker,
                                                              .editors = m_editors,
                                                              .panels = m_panels});
    m_projects->setLanguage(m_language.get());
    m_language->setProjectUi(m_projects.get());
    DeviceUi& devices = m_devices->ui;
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
    // The first panel of a dock node is in front on the first start (DockLayout), and the last
    // panel of all gets the focus: it stays one that is alone in its node.
    DeviceUi& devices = m_devices->ui;
    m_panels.add(std::make_unique<ExplorerPanel>(*m_projects));
    m_panels.add(std::make_unique<ProjectsPanel>(*m_projects));
    auto search = std::make_unique<SearchPanel>(*m_language, m_dialogs);
    m_search = search.get();
    m_panels.add(std::move(search));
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
    m_commands.add({.id = "help.about", .title = text("desktop.commands.about"), .icon = icons::kInfo, .run = [this] {
                        showAbout();
                    }});
}

std::string MainUi::resolvedLanguage(std::string_view setting) const
{
    return i18n::resolveLanguage(setting, m_needs.systemLanguages, i18n::translations().languages());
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
    return wake;
}

void MainUi::tick(std::chrono::steady_clock::time_point now)
{
    m_workbench->tick(now);
    m_runner->tick(now);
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
    if (tabButton("run", icons::kPlay, title("run.run"), hubs, palette().okText))
        m_commands.run("run.run");
    ImGui::PopStyleColor(2);
}

void MainUi::draw()
{
    if (!m_settingsWindow.isRecording())
        m_commands.handleShortcuts();
    m_projects->update();
    m_language->update();
    collectTextures();
    drawMenuBar();
    m_layout.draw();
    if (m_editors.count() == 0)
        drawStartPage(*m_projects, m_layout.centralNode());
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
    menu("desktop.menu.view", [&] {
        item("view.palette");
        ImGui::Separator();
        menu("desktop.menu.panels", [&] {
            for (const PanelRegistry::Entry& entry : m_panels.all())
            {
                const Panel& panel = *entry.panel;
                const std::string label = std::string(panel.icon()) + "  " + panel.title() + "###" + panel.id();
                if (ImGui::MenuItem(label.c_str(), nullptr, entry.open))
                    m_commands.run("view.panel." + panel.id());
            }
        });
        item("view.resetLayout");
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
    menu("desktop.menu.help", [&] { item("help.about"); });
    ImGui::EndMainMenuBar();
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
