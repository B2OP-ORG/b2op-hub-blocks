#pragma once

#include "base/MainQueue.h"
#include "base/Result.h"
#include "live/LiveProcess.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

namespace b2op::device
{
class DeviceManager;
struct HubNews;
} // namespace b2op::device
namespace b2op::project
{
class Workbench;
} // namespace b2op::project

// Live mode (a port of the web app's src/run/live/liveRun.ts): the program runs on this computer
// in an external Python, the hub runs a live session and does what the program asks. The hub
// behaves as if the program ran there: PROG_START and PROG_END, its stop button, motors stopped
// at the end.
//
//   start: the hub's session begins (tried again for a moment while the hub is busy), the hub's
//          state is watched, Python starts with the shims; once it is ready and the first state
//          is there (at most 500 ms), the program runs from the project folder.
//   while: hub calls go to the hub one after another; the hub's state, button presses and hub
//          messages go to the program; its output goes to the console.
//   end:   the program ends by itself (the session ends with its result), or the hub ends the
//          session (Stop, its button, a lost link): Python is asked to stop and ended a second
//          later with everything it started.
namespace b2op::live
{

class LiveRuns
{
  public:
    using Clock = std::chrono::steady_clock;
    struct Needs
    {
        device::DeviceManager& devices;
        project::Workbench& bench;
        base::MainQueue& queue;
        /// The folder with _live_main.py and the shims.
        std::filesystem::path shims;
        /// Prepares, on the main thread, a search for Python 3.10+; the search blocks (it runs
        /// the candidates), so it is done on a thread of its own.
        std::function<std::function<base::Result<std::filesystem::path>(std::stop_token stop)>()> findPython;
        /// Translated title and body for the user.
        std::function<void(const std::string& title, const std::string& body)> message;
        /// The app's remote controller, which the program uses directly.
        struct Remote
        {
            /// The controls of a hub's controller, [{id, name, type, value}]; none in edit mode.
            std::function<std::optional<base::Json>(const std::string& key)> controls;
            /// Changes with every change of any controller.
            std::function<unsigned()> revision;
            /// What the program did: {"op": "define" | "set" | "clear", …} (remote.py).
            std::function<void(const std::string& key, const base::Json& event)> apply;
        };
        Remote remote;
    };
    explicit LiveRuns(Needs needs);
    /// Ends every live program now.
    ~LiveRuns();
    LiveRuns(const LiveRuns&) = delete;
    LiveRuns& operator=(const LiveRuns&) = delete;

    /// Runs `entry` of `project` live on a hub; `path`: the session's name, the file's path on
    /// the hub. `started`: the session began (true) or nothing started (false, the user was told).
    void start(const std::string& key, int project, const std::string& entry, const std::string& path,
               std::function<void(bool started)> started = {});
    /// A live program runs for the hub (or is being started or stopped).
    bool isLive(const std::string& key) const;
    /// Asks the program to end; the hub's session ends with it.
    void stop(const std::string& key);
    /// Pythons that still run, also of runs that are ending.
    std::size_t processCount() const;
    /// A line for the program's input().
    void input(const std::string& key, const std::string& line);

    /// While on, a Python with the shims loaded waits for each hub that can run live (at most
    /// four), so that Run starts at once; one unused for kSpareIdle ends.
    void setPrepared(bool on);
    /// Pythons waiting for a program.
    std::size_t spareCount() const { return m_spares.size(); }

    /// Follows hubs that went away and runs the timers. Call it often.
    void tick(Clock::time_point now = Clock::now());
    std::optional<Clock::time_point> nextWake() const;

    /// Seconds between the request to stop and the end of Python.
    static constexpr std::chrono::milliseconds kStopGrace{1000};
    /// How long the program waits for the hub's first state.
    static constexpr std::chrono::milliseconds kFirstState{500};
    /// The controller's values go to the program again this often (remote.age_ms() stays small).
    static constexpr std::chrono::milliseconds kRemoteRefresh{250};
    static constexpr std::chrono::minutes kSpareIdle{5};
    static constexpr std::size_t kMaxSpares = 4;

  private:
    struct Run;
    void begin(const std::string& key, int project, const std::string& entry, const std::string& path, const std::filesystem::path& python,
               std::function<void(bool)> started);
    void maybeStart(Run& run, Clock::time_point now);
    void call(Run& run, const LiveProcess::Call& call);
    void news(Run& run, const device::HubNews& news);
    void programDone(Run& run, bool ok, const std::string& error);
    void endSession(Run& run, bool ok, const std::string& message);
    void finish(Run& run);
    void pushRemote(Run& run, Clock::time_point now);
    base::Json remoteControls(const std::string& key) const;
    LiveProcess::Events runEvents(const std::string& key, int id);
    void lookUpPython(std::function<void(base::Result<std::filesystem::path>)> then);
    void tendSpares(Clock::time_point now);
    void fail(const std::string& key, const std::string& text);
    Run* find(const std::string& key, int id) const;

    Needs m_needs;
    std::vector<std::unique_ptr<Run>> m_runs;
    int m_nextId = 1;
    std::optional<std::filesystem::path> m_python;
    bool m_lookingUp = false;
    std::optional<Clock::time_point> m_retryLookup;
    struct Spare
    {
        int id = 0;
        std::string key;
        int sessionNumber = 0;
        std::unique_ptr<LiveProcess> process;
    };
    std::vector<Spare> m_spares;
    bool m_prepare = false;
    /// Last run (or the moment preparing began) per hub.
    std::map<std::string, Clock::time_point> m_lastUse;
    std::vector<std::jthread> m_lookups;
    std::shared_ptr<LiveRuns*> m_self = std::make_shared<LiveRuns*>(this);
};

/// Run on the hub when a program starts (src/run/live/pyRuntime.ts HUB_SESSION_SETUP): `_lo`
/// keeps hub objects the program uses, `_lv` gives a call's value when it is a literal, else
/// keeps the object and gives ("__obj__", key, type).
extern const char* const kHubSessionSetup;

} // namespace b2op::live
