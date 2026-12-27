#pragma once

#include "base/MainQueue.h"
#include "device/DeviceManager.h"
#include "project/Workbench.h"
#include "run/AutoReload.h"
#include "run/DeviceSync.h"
#include "run/RunPlan.h"
#include "run/UploadRecords.h"

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <vector>

namespace b2op::run
{

/// Whether Python source uses hub.net (live mode then uploads the project's manifest).
bool usesHubNet(std::string_view source);

/// What a hub was last started with; Reload starts it again.
struct RunTarget
{
    /// Workbench id of the project, or 0 for a file that is only on the hub.
    int project = 0;
    /// Project file, or empty.
    std::string entry;
    /// Path on the hub.
    std::string path;
};

/// Uploads projects to hubs, runs, reloads and stops them. Several hubs work in parallel, each
/// with its own progress and cancel. Ported from src/run/deviceSync.ts and autoReload.ts.
/// Belongs to the main thread.
class Runner
{
  public:
    using Clock = std::chrono::steady_clock;

    struct Needs
    {
        device::DeviceManager& devices;
        project::Workbench& bench;
        UploadRecords& records;
        base::MainQueue& queue;
    };
    explicit Runner(Needs needs);
    ~Runner();
    Runner(const Runner&) = delete;
    Runner& operator=(const Runner&) = delete;

    /// Questions and messages; the user interface fills them in.
    struct Questions
    {
        /// Translated title and body.
        std::function<void(const std::string& title, const std::string& body)> message;
        /// Choices are device keys; nothing for cancelled.
        std::function<void(const std::string& title, const std::string& body, const std::vector<std::string>& keys,
                           std::function<void(std::optional<std::string>)> answer)>
            pickDevice;
        /// A board without an SD card holds something else.
        std::function<void(const std::string& deviceKey, const std::string& project, const RootClaim& claim,
                           std::function<void(bool replace)> answer)>
            replaceRoot;
    };
    Questions ask;

    /// Called right before a program starts, after uploading. `done` with an error stops the
    /// start. Other parts prepare the hub here, e.g. controls of a remote controller.
    std::function<void(const std::string& deviceKey, const RunTarget& target,
                       std::function<void(base::Result<>)> done)>
        beforeRun;
    /// Live mode: a project whose live switch is on runs here instead of being uploaded. Gets
    /// the target with the file's path on the hub (the session's name); `done(started)`.
    std::function<void(const std::string& deviceKey, const RunTarget& target, std::function<void(bool started)> done)> runLive;

    // ── Commands ─────────────────────────────────────────────────────────────────────────

    /// Every connected hub bound in the project runs its file, else main.py on one hub.
    void run(int project);
    /// One hub: its bound file, else main.py.
    void runOn(int project, const std::string& deviceKey);
    /// One file; without a device on the active one.
    void runFile(int project, const std::string& path, std::string deviceKey = {});
    /// Without devices: the bound ones that are connected, else the active one.
    void upload(int project, bool all, std::vector<std::string> deviceKeys = {});
    void uploadFile(int project, const std::string& path);
    /// Every hub running the project, or a fresh run when none does.
    void reload(int project);
    void reloadDevice(const std::string& deviceKey);
    /// The hubs running the project, or every running hub.
    void stop(int project);
    /// Ends the transfer to a hub.
    void cancel(const std::string& deviceKey);

    // ── State ────────────────────────────────────────────────────────────────────────────

    bool isSyncing(const std::string& deviceKey) const { return m_syncing.contains(deviceKey); }
    bool isReloading(const std::string& deviceKey) const { return m_reloading.contains(deviceKey); }
    bool isBusy() const { return !m_syncing.empty() || !m_reloading.empty(); }
    /// Progress of a transfer, or null.
    const TransferStatus* transfer(const std::string& deviceKey) const;
    const std::optional<RunTarget> lastRun(const std::string& deviceKey) const;
    /// Connected hubs last started with a file of the project.
    std::vector<std::string> projectDevices(int project) const;
    std::vector<std::string> stopTargets(int project) const;
    std::vector<std::string> uploadTargets(int project) const;
    /// The file a hub runs for the project: its bound one, else main.py.
    std::string entryFor(int project, const std::string& deviceKey) const;
    /// Differs from what was last uploaded to one of the hubs; never uploaded counts too.
    bool isFileUnsynced(int project, const std::string& path, const std::vector<std::string>& deviceKeys) const;
    /// Holds one project in /, beside the firmware's files.
    static bool isSingleProject(const device::Session& session);
    /// Connected hubs that can run programs.
    std::vector<Runnable> runnable() const;

    // ── Open from hub ────────────────────────────────────────────────────────────────────

    void listHubProjects(const std::string& deviceKey,
                         std::function<void(base::Result<std::vector<HubProject>>)> done);
    void downloadProject(const std::string& deviceKey, const std::string& folder,
                         std::function<void(base::Result<project::Entries>)> done);

    // ── Background ───────────────────────────────────────────────────────────────────────

    void setReloadRules(const AutoReload::Rules& rules);
    /// The focus left the editor: auto-reload when it waits for that.
    void editorLeft();
    std::optional<Clock::time_point> nextWake() const;
    /// Auto-reload, names of bound hubs, hubs to reconnect. Call it often; it is cheap.
    void tick(Clock::time_point now = Clock::now());

  private:
    using Done = std::function<void(bool ok)>;

    device::Session* session(const std::string& key) const;
    const project::OpenProject* open(int project) const;
    std::string label(const std::string& key) const;
    void note(const std::string& key, const std::string& text, bool error = false) const;
    void report(const char* operation, const base::Error& error, const std::string& key) const;
    void message(const std::string& title, const std::string& body) const;
    /// Asks which hub runs main.py; it becomes the active one.
    void pick(int project, std::function<void(std::optional<std::string>)> answer);

    void runEntry(const std::string& key, int project, const std::string& entry, Done done = {});
    void runEntryLive(const std::string& key, int project, const std::string& entry, const RunTarget& target, Done done);
    void sync(const std::string& key, int project, SyncOptions options, std::function<void(base::Result<SyncResult>)> done);
    void syncNow(const std::string& key, const project::Project& snapshot,
                 const SyncOptions& options, std::function<void(base::Result<SyncResult>)> done);
    void startProgram(const std::string& key, const std::string& path, const RunTarget& target, Done done);
    void runPath(const std::string& key, const std::string& path, Done done);
    void runItems(int project, const std::vector<PlanItem>& items);
    void uploadTo(int project, const std::vector<std::string>& keys, const SyncOptions& options);
    void reloadOne(const std::string& key, Done done);
    void setTransfer(const std::string& key, std::optional<TransferStatus> status);
    StatusReport reporter(const std::string& key);
    void watchRuns(Clock::time_point now);
    void syncHubNames();

    Needs m_needs;
    std::map<std::string, RunTarget> m_lastRun;
    std::set<std::string> m_syncing;
    std::set<std::string> m_reloading;
    std::map<std::string, TransferStatus> m_transfers;
    std::map<std::string, std::stop_source> m_cancel;
    /// Stop was pressed while these were on their way to a start.
    std::set<std::string> m_stopped;
    /// Between Run and the start of the program: uploading, preparing.
    std::set<std::string> m_starting;
    /// Session number → project id known to own the root of a single-project board.
    std::map<int, std::string> m_rootOwner;
    /// Per open project.
    struct Watch
    {
        AutoReload reload;
        unsigned revision = 0;
        bool running = false;
    };
    std::map<int, Watch> m_watches;
    AutoReload::Rules m_rules{};
    std::string m_wantedSignature;
    std::string m_namesSignature;
    std::shared_ptr<Runner*> m_self = std::make_shared<Runner*>(this);
};

} // namespace b2op::run
