#pragma once

#include "base/MainQueue.h"
#include "base/Paths.h"
#include "device/DeviceManager.h"
#include "docs/Library.h"
#include "lsp/LanguageService.h"
#include "project/Workbench.h"
#include "live/LiveRuns.h"
#include "live/Trust.h"
#include "remote/Sessions.h"
#include "run/Runner.h"
#include "run/UploadRecords.h"
#include "settings/SettingsFile.h"
#include "ui/CommandPalette.h"
#include "ui/Commands.h"
#include "ui/Dialogs.h"
#include "ui/EditorHost.h"
#include "ui/FilePicker.h"
#include "ui/Notices.h"
#include "ui/Panels.h"
#include "ui/SettingsWindow.h"
#include "ui/WidgetGallery.h"

#include <imgui.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace b2op::ui
{

class ProjectUi;
class LanguageUi;
class SearchPanel;
class DocsUi;
class ExamplesUi;

/// Everything inside the main window. Knows nothing about the window itself, so that tests can
/// run it in memory.
class MainUi
{
  public:
    struct Needs
    {
        settings::SettingsFile& settings;
        base::MainQueue& queue;
        const base::Paths& paths;
        device::DeviceManager& devices;
        /// The system's languages, best first.
        std::vector<std::string> systemLanguages;
        /// Ends the program, after all questions are answered.
        std::function<void()> quit;
        /// Translation key for the renderer in use.
        std::function<std::string()> rendererKey;
        /// Shows the developers' window with all widgets.
        bool gallery = false;
        /// Offers simulated hubs, whatever the settings say.
        bool simulatedHubs = false;
        /// Finds the language server; empty: ty as the settings say. Tests give their own.
        std::function<base::Result<lsp::LanguageService::Setup>()> languageServer;
        /// The buttons of the system's window, which the menu bar shows instead of the title bar
        /// of the system. Empty: no such buttons (tests).
        struct WindowButtons
        {
            std::function<void()> minimise;
            std::function<void()> toggleMaximised;
            std::function<bool()> maximised;
        };
        WindowButtons window;
    };
    explicit MainUi(Needs needs);
    ~MainUi();

    /// Before every frame: takes over changed settings. `displayScale` is 1 on an ordinary
    /// display.
    void prepareFrame(float displayScale);
    /// The content of the frame.
    void draw();

    /// The user wants to close the window.
    void requestQuit();

    /// The menu bar is the title bar: it has the window buttons, and its empty part moves the
    /// window.
    bool ownTitleBar() const;
    /// Whether the window moves when the mouse is pressed at `pos` (in the coordinates of the
    /// last frame).
    bool movesWindow(ImVec2 pos) const;
    /// For the system: the active project and the program.
    const std::string& windowTitle() const { return m_windowTitle; }

    /// When tick() wants to be called next, even if nothing else happens.
    std::optional<std::chrono::steady_clock::time_point> nextWake() const;
    /// Saving, looking for changes on disk, auto-reload. Call it on every turn of the main loop.
    void tick(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
    /// The window got or lost the focus of the system.
    void windowFocus(bool focused);
    /// The window was minimised or hidden.
    void windowHidden();
    /// Files dropped from the system's file manager.
    void dropped(const std::vector<std::filesystem::path>& paths);

    project::Workbench& workbench() { return *m_workbench; }
    run::Runner& runner() { return *m_runner; }
    remote::Sessions& remoteSessions() { return *m_remote; }
    class FirmwareUi& firmware() { return *m_firmware; }
    ProjectUi& projects() { return *m_projects; }
    LanguageUi& language() { return *m_language; }
    DocsUi& docs() { return *m_docs; }
    ExamplesUi& examples() { return *m_examples; }
    /// Shows the page "Check setup".
    void checkSetup();
    /// F1: the documentation about what has the focus.
    void contextHelp();
    /// A traceback's place in a project's file, opened in its editor. `key`: the hub it came from.
    /// False: no open project has it.
    bool openSource(const std::string& key, const std::string& file, int line);

    Commands& commands() { return m_commands; }
    undo::Store& undoStore() { return m_undo; }
    PanelRegistry& panels() { return m_panels; }
    DockLayout& layout() { return m_layout; }
    EditorHost& editors() { return m_editors; }
    Dialogs& dialogs() { return m_dialogs; }
    Notices& notices() { return m_notices; }
    FilePicker& picker() { return m_picker; }
    FilePicker& builtInPicker() { return m_builtInPicker; }
    /// Uses the system's dialogs from now on.
    void setSystemPicker(std::unique_ptr<FilePicker> picker) { m_picker.system = std::move(picker); }
    SettingsWindow& settingsWindow() { return m_settingsWindow; }

  private:
    void addCommands();
    void addPanels();
    void applySettings();
    /// Where new projects go, from the settings.
    std::filesystem::path projectsFolder() const;
    void drawMenuBar();
    /// Title and window buttons in the menu bar, right of the menus up to `menusEnd`.
    void drawTitleBar(float menusEnd);
    void showAbout();
    void addDeviceCommands();
    void addProjectCommands();
    /// The run buttons beside the tabs of the editor in use, and a scrollbar under all editor tabs.
    void drawEditorTabBars();
    void drawRunButtons(int project);
    void watchEditorFocus();
    std::string resolvedLanguage(std::string_view setting) const;
    void zoomBy(double steps);

    /// Stays the same object when the system's picker is added later.
    struct Picker final : FilePicker
    {
        explicit Picker(FilePicker& builtIn) : fallback(builtIn) {}
        void pick(PickRequest request, PickAnswer answer) override
        {
            (system ? *system : fallback).pick(std::move(request), std::move(answer));
        }
        FilePicker& fallback;
        std::unique_ptr<FilePicker> system;
    };

    Needs m_needs;
    Commands m_commands;
    /// Every undo step of the program. Before everything that has some.
    undo::Store m_undo;
    PanelRegistry m_panels{m_needs.settings.settings(), m_undo};
    DockLayout m_layout{m_panels};
    Dialogs m_dialogs;
    Notices m_notices;
    EditorHost m_editors{m_dialogs, m_undo};
    CommandPalette m_palette{m_commands};
    BuiltInFilePicker m_builtInPicker;
    Picker m_picker{m_builtInPicker};
    ToolStatus m_tools;
    SettingsWindow m_settingsWindow;
    WidgetGallery m_gallery;
    std::unique_ptr<project::Workbench> m_workbench;
    std::unique_ptr<run::UploadRecords> m_records;
    std::unique_ptr<run::Runner> m_runner;
    /// The remote controllers of running programs.
    std::unique_ptr<remote::Sessions> m_remote;
    /// Programs that run on this computer in live mode.
    std::unique_ptr<live::LiveRuns> m_live;
    /// Projects that may run live without asking.
    std::unique_ptr<live::TrustStore> m_trust;
    /// Firmware updates, and the notice of a new app version.
    std::unique_ptr<class FirmwareUi> m_firmware;
    std::unique_ptr<LanguageUi> m_language;
    std::unique_ptr<ProjectUi> m_projects;
    /// Guides and reference, read when they are first shown.
    std::unique_ptr<docs::Library> m_library;
    std::unique_ptr<DocsUi> m_docs;
    std::unique_ptr<ExamplesUi> m_examples;
    /// Owned by m_panels.
    SearchPanel* m_search = nullptr;
    std::string m_focusedEditor;
    bool m_quitting = false;
    /// What the panels for hubs share.
    struct Devices;
    std::unique_ptr<Devices> m_devices;
    std::optional<unsigned> m_appliedRevision;
    int m_nextUntitled = 1;
    std::string m_windowTitle;
    /// The empty part of the menu bar in the last frame, which moves the window.
    struct
    {
        ImVec2 min;
        ImVec2 max;
        unsigned window = 0; // ImGuiID of the menu bar
    } m_moveArea;
};

} // namespace b2op::ui
