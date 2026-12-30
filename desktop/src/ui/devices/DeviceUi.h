#pragma once

#include "base/MainQueue.h"
#include "device/DeviceManager.h"
#include "settings/Settings.h"
#include "ui/Dialogs.h"
#include "ui/EditorHost.h"
#include "ui/FilePicker.h"
#include "ui/Notices.h"
#include "ui/Panels.h"
#include "undo/Store.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace b2op::ui
{

/// What the panels for hubs share. Owned by MainUi.
struct DeviceUi
{
    device::DeviceManager& manager;
    base::MainQueue& queue;
    const settings::Settings& settings;
    Dialogs& dialogs;
    Notices& notices;
    FilePicker& picker;
    EditorHost& editors;
    PanelRegistry& panels;
    undo::Store& undo;

    /// Opens the dialog that lists devices.
    std::function<void()> connect;
    /// Opens the page that checks Bluetooth, ports and programs.
    std::function<void()> checkSetup;
    /// Text to show there, for a hub that could not be connected directly.
    std::string connectHint;
    /// Opens the dialog with the hardware tests for a connected hub.
    std::function<void(const std::string& key)> testHardware;

    // What hubs do for the project in use; empty while there is none.
    /// Runs the hub's file of the project.
    std::function<void(const std::string& key)> runProject;
    std::function<void(const std::string& key)> reloadProject;
    /// Lets the user choose the file the hub runs.
    std::function<void(const std::string& key)> chooseFile;
    /// The file the hub runs for the project, or empty.
    std::function<std::string(const std::string& key)> runsFile;
    /// Progress of a transfer to the hub, 0 to 1, or nothing.
    std::function<std::optional<float>(const std::string& key)> transfer;
    /// A program runs on this computer for the hub (live mode); its input() reads the console.
    std::function<bool(const std::string& key)> isLive;
    /// The firmware update window, for a hub or (empty) for none.
    std::function<void(const std::string& key)> updateFirmware;
    std::function<void(const std::string& key, const std::string& line)> liveInput;
    /// A traceback's `File "…", line N` was clicked: shows that place; false if there is none.
    std::function<bool(const std::string& key, const std::string& file, int line)> openSource;

    /// Hub that the inspector and the file browser stay with; empty: they follow the active
    /// one.
    std::string pinned;
    device::Session* inspected() const
    {
        device::Session* session = manager.find(pinned);
        return session ? session : manager.active();
    }

    /// The console shows only this hub, and its input goes there; empty: all hubs, and the
    /// active one.
    std::string consoleDevice;
    bool consoleTimes = false;

    /// Connects a known hub, or opens the dialog if it has to be looked for.
    void reconnect(const std::string& key);
    void rename(const std::string& key);
    void showDetails(const std::string& key);
    /// Error with help, e.g. what to do about missing permissions.
    static std::string explain(const base::Error& error);
};

/// Icon for a kind of connection.
const char* linkIcon(device::LinkKind link);

} // namespace b2op::ui
