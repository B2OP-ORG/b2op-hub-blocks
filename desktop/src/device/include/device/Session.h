#pragma once

#include "base/MainQueue.h"
#include "base/Result.h"
#include "device/Board.h"
#include "device/ErrorKeys.h"
#include "device/HubClient.h"
#include "device/Messages.h"

#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace b2op::device
{

// ── What a hub reports, in the order in which it happened ────────────────────────────────

struct HubOutput
{
    enum class Kind
    {
        Output,
        Error,
        /// Copies of the Bluetooth traffic, as lines of text.
        Echo,
    };
    Kind kind = Kind::Output;
    std::string text;
};
struct ProgramStarted
{
    std::string path;
};
struct ProgramEnded
{
    bool ok = true;
    /// Traceback, or empty.
    std::string message;
};
struct HubRestarted
{
};
using HubEvent = std::variant<HubOutput, ProgramStarted, ProgramEnded, HubRestarted, NetEvent, RemoteEvent>;

/// What happened since the last look.
struct HubNews
{
    std::vector<HubEvent> events;
    LiveFrame live;
    /// Output was thrown away, because it came faster than it could be shown.
    bool skipped = false;
    bool lost = false;
};

/// Something a device can do. The interface asks for these, never for the model that is
/// connected.
enum class Part
{
    /// Run programs and Python snippets, stop them.
    Program,
    /// Keep files.
    Files,
    /// Tell the state of buttons, sensors and battery.
    Live,
    /// Serve a program that runs on the computer.
    LiveRun,
    /// Exchange values with a remote controller.
    Remote,
    /// Have a name.
    Naming,
    /// Have its firmware updated.
    Firmware,
    /// Copy its Bluetooth traffic to USB.
    Echo,
};

class Connection;
class RemoteSender;
class Worker;

/// A connected hub. Belongs to the main thread; its requests run on threads of its own.
class Session
{
  public:
    /// `pingInterval` is how often to ask whether the hub is still there.
    Session(std::string key, std::shared_ptr<Connection> connection, base::MainQueue& queue,
            std::chrono::milliseconds pingInterval);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    /// Recognizes the hub over every link and in every session of the program.
    const std::string& key() const { return m_key; }
    /// Different for every session: tells whether a hub has been connected anew.
    int number() const { return m_number; }
    LinkKind link() const { return m_link; }
    const std::string& linkName() const { return m_linkName; }
    const Hello& hello() const;
    const BoardProfile& profile() const { return m_profile; }
    /// The name its user gave it.
    const std::string& name() const { return m_name; }
    bool has(Part part) const;

    bool isRunning() const { return m_running; }
    /// How many programs have started since the connection: a short one can start and end between two looks at isRunning().
    unsigned programStarts() const { return m_programStarts; }
    /// Files are on their way.
    bool isTransferring() const { return m_counters->transfers > 0; }
    /// It is being stopped, renamed or disconnected.
    bool isBusy() const { return m_counters->busy > 0 || m_closing; }
    bool isClosing() const { return m_closing; }

    /// Everything known about buttons, sensors and battery. Old unless somebody watches.
    const LiveFrame& live() const { return m_live; }
    /// The hub reports its state as long as somebody holds one of these.
    std::shared_ptr<const void> watchLive();

    // ── Requests ─────────────────────────────────────────────────────────────────────────

    enum class Lane
    {
        /// One after another, in the order of the calls.
        Commands,
        /// Short requests that must not wait for a long transfer: stop, rename.
        Urgent,
    };
    /// How the session looks meanwhile.
    enum class Activity
    {
        None,
        Busy,
        Transfer,
    };
    struct RunOptions
    {
        Lane lane = Lane::Commands;
        Activity activity = Activity::None;
    };

    /// Runs `work` on one of the session's threads, where it may block, and then `done` on the
    /// main thread. `done` is called in any case: with an error if the hub is disconnected
    /// before or meanwhile, and even after this object is gone. The returned object cancels.
    template <class T>
    std::stop_source run(std::function<base::Result<T>(HubClient& client, const std::stop_token& stop)> work,
                         std::type_identity_t<std::function<void(base::Result<T> result)>> done = {},
                         RunOptions options = {Lane::Commands, Activity::None})
    {
        std::stop_source task;
        // Both have to be copied out of the call; the result goes through a shared place.
        auto result = std::make_shared<std::optional<base::Result<T>>>();
        start(
            [work = std::move(work), result, task](HubClient& client, bool cancelled) {
                if (cancelled || task.stop_requested())
                    result->emplace(base::fail(errors::kCancelled, "Cancelled"));
                else
                    result->emplace(work(client, task.get_token()));
            },
            [done = std::move(done), result] {
                if (done)
                    done(std::move(**result));
            },
            task, options);
        return task;
    }

    /// Sends remote controller values from a thread of its own. Made on first use.
    RemoteSender& remoteSender();

    /// Reports of the hub, after the session itself has seen them. At most one of each; the
    /// console belongs to the DeviceManager.
    std::function<void(const RemoteEvent& event)> onRemote;
    /// Everything the hub reported, after the session has seen it (a program in live mode).
    std::function<void(const HubNews& news)> onNews;

  private:
    friend class DeviceManager;

    /// The hub has forgotten that somebody watches it.
    void hubRestarted();
    /// Takes the session apart. The returned function ends its threads, says goodbye to the hub
    /// and closes the link, which takes some time; call it on another thread.
    std::move_only_function<void()> dismantle(HubClient::Closing closing);

    void start(std::function<void(HubClient& client, bool cancelled)> work, std::function<void()> finished,
               std::stop_source task, RunOptions options);

    struct Service;

    static int nextNumber();

    const std::string m_key;
    const int m_number = nextNumber();
    const std::shared_ptr<Connection> m_connection;
    base::MainQueue& m_queue;
    const LinkKind m_link;
    const std::string m_linkName;
    const BoardProfile m_profile;
    std::string m_name;
    bool m_running = false;
    unsigned m_programStarts = 0;
    bool m_closing = false;
    LiveFrame m_live;

    struct Counters
    {
        int busy = 0;
        int transfers = 0;
    };
    /// Shared with the requests, which may come back after the session is gone.
    std::shared_ptr<Counters> m_counters = std::make_shared<Counters>();

    std::shared_ptr<Service> m_service;
    std::unique_ptr<Worker> m_commands;
    std::unique_ptr<Worker> m_urgent;
    std::unique_ptr<RemoteSender> m_remoteSender;
};

} // namespace b2op::device
