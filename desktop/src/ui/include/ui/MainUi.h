#pragma once

#include "base/MainQueue.h"
#include "base/Paths.h"
#include "device/DeviceManager.h"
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

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace b2op::ui
{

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
    void drawMenuBar();
    void drawEmptyCentre() const;
    void showAbout();
    void addDeviceCommands();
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
    PanelRegistry m_panels;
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
    /// What the panels for hubs share.
    struct Devices;
    std::unique_ptr<Devices> m_devices;
    std::optional<unsigned> m_appliedRevision;
    int m_nextUntitled = 1;
};

} // namespace b2op::ui
