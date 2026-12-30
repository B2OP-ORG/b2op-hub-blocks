#pragma once

#include "base/MainQueue.h"
#include "base/Paths.h"
#include "firmware/Catalog.h"
#include "firmware/Store.h"
#include "firmware/Updater.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

namespace b2op::device
{
class DeviceManager;
} // namespace b2op::device
namespace b2op::settings
{
class Settings;
} // namespace b2op::settings

namespace b2op::ui
{

class Dialogs;
class FilePicker;

/// Firmware updates in the app: the update window (board, version, port, progress, help when it
/// fails), the offer of newer firmware after a hub connects, and the notice of a new app version.
/// The requests send nothing about the user or the hubs.
class FirmwareUi
{
  public:
    using Clock = std::chrono::steady_clock;
    struct Needs
    {
        device::DeviceManager& devices;
        base::MainQueue& queue;
        Dialogs& dialogs;
        FilePicker& picker;
        settings::Settings& settings;
        const base::Paths& paths;
        /// Prepares a search for Python 3.10+ (for the bundled esptool) that runs on a worker.
        std::function<std::function<base::Result<std::filesystem::path>(std::stop_token)>()> findPython;
        /// The app's version, for the notice of a newer one.
        std::string appVersion;
        /// Opens a web page.
        std::function<void(const std::string& url)> openUrl;
    };
    explicit FirmwareUi(Needs needs);
    ~FirmwareUi();
    FirmwareUi(const FirmwareUi&) = delete;
    FirmwareUi& operator=(const FirmwareUi&) = delete;

    /// The update window, for a connected hub (its board and port preselected) or none.
    void open(const std::string& hubKey = {});
    bool isOpen() const { return m_open; }
    /// Offers, timers, the update's steps. Call it often.
    void tick(Clock::time_point now = Clock::now());

    firmware::Updater& updater() { return *m_updater; }
    /// What the window's Update button does (with the choices made there).
    void startUpdate(int baud);
    const firmware::Catalog& catalog() const { return m_catalog; }
    /// Where the catalog comes from: the setting, else B2OP_FW_CATALOG_URL, else fw.b2op.com.
    std::string catalogUrl() const;

  private:
    bool draw();
    void drawChoices();
    void drawBoardList();
    void drawRunning();
    void drawResult();
    void loadCatalog(bool quiet);
    void refreshPorts();
    void checkHubs();
    void offerFirmware(const std::string& key, const firmware::Entry& entry, const std::string& current);
    void checkApp();
    void saveState() const;
    const firmware::Entry* selected() const;
    std::unique_ptr<firmware::Updater> makeUpdater();

    Needs m_needs;
    firmware::Store m_store;
    std::unique_ptr<firmware::Updater> m_updater;

    // The catalog.
    firmware::Catalog m_catalog;
    enum class Load
    {
        Idle,
        Loading,
        Ready,
        Failed,
    };
    Load m_load = Load::Idle;
    std::string m_loadError;
    bool m_catalogOffline = false;
    std::optional<Clock::time_point> m_loadedAt;

    // The window.
    bool m_open = false;
    std::string m_hubKey;
    std::string m_board;
    std::string m_revision;
    std::string m_version;
    /// Preselected from a hub: changing it asks first.
    bool m_locked = false;
    std::string m_search;
    bool m_eraseAll = false;
    std::optional<std::filesystem::path> m_folder;
    std::string m_port;
    bool m_portChosen = false;
    std::set<std::string> m_portsBefore;
    std::vector<std::pair<std::string, std::string>> m_ports; // path, label
    std::set<std::string> m_newPorts;
    bool m_followLog = true;

    // Offers.
    std::set<int> m_checkedSessions;
    struct Saved
    {
        /// board|revision → skipped version / time to ask again (seconds since 1970).
        std::map<std::string, std::string> skippedFirmware;
        std::map<std::string, long long> laterFirmware;
        std::string skippedApp;
        long long laterApp = 0;
        long long appCheckedAt = 0;
    };
    Saved m_saved;
    bool m_appChecking = false;

    std::vector<std::jthread> m_threads;
    std::shared_ptr<FirmwareUi*> m_self = std::make_shared<FirmwareUi*>(this);
};

} // namespace b2op::ui
