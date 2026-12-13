#pragma once

#include "base/MainQueue.h"
#include "base/Paths.h"
#include "device/DeviceManager.h"
#include "lsp/LanguageService.h"
#include "project/Workbench.h"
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

    /// When tick() wants to be called next, even if nothing else happens.
    std::optional<std::chrono::steady_clock::time_point> nextWake() const;
    /// Saving, looking for changes on disk, auto-reload. Call it on every turn of the main loop.
    void tick(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
    /// The window got or lost the focus of the system.
    void windowFocus(bool focused);
    /// Files dropped from the system's file manager.
    void dropped(const std::vector<std::filesystem::path>& paths);

    project::Workbench& workbench() { return *m_workbench; }
    run::Runner& runner() { return *m_runner; }
    ProjectUi& projects() { return *m_projects; }
    LanguageUi& language() { return *m_language; }

    Commands& commands() { return m_commands; }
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
    PanelRegistry m_panels{m_needs.settings.settings()};
    DockLayout m_layout{m_panels};
    Dialogs m_dialogs;
    Notices m_notices;
    EditorHost m_editors{m_dialogs};
    CommandPalette m_palette{m_commands};
    BuiltInFilePicker m_builtInPicker;
    Picker m_picker{m_builtInPicker};
    ToolStatus m_tools;
    SettingsWindow m_settingsWindow;
    WidgetGallery m_gallery;
    std::unique_ptr<project::Workbench> m_workbench;
    std::unique_ptr<run::UploadRecords> m_records;
    std::unique_ptr<run::Runner> m_runner;
    std::unique_ptr<LanguageUi> m_language;
    std::unique_ptr<ProjectUi> m_projects;
    /// Owned by m_panels.
    SearchPanel* m_search = nullptr;
    std::string m_focusedEditor;
    bool m_quitting = false;
    /// What the panels for hubs share.
    struct Devices;
    std::unique_ptr<Devices> m_devices;
    std::optional<unsigned> m_appliedRevision;
    int m_nextUntitled = 1;
};

} // namespace b2op::ui
