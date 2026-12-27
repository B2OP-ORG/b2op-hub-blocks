#pragma once

#include "base/Json.h"
#include "base/MainQueue.h"
#include "base/Process.h"
#include "base/Result.h"
#include "live/Bridge.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

// One live program's Python: `python -I -u -X utf8 _live_main.py` with two message pipes
// (Bridge.h); stdout and stderr are the program's own. Belongs to the main thread; what the
// process says arrives there through the MainQueue. Destroying it ends the process with
// everything it started.
namespace b2op::live
{

class LiveProcess
{
  public:
    struct Call
    {
        std::uint32_t number = 0;
        /// "cmd", "exec", "eval" or "remote".
        std::string op;
        base::Json arg;
        /// The command's bytes for "cmd".
        std::string raw;
    };
    struct Events
    {
        /// The shims are loaded; begin() may come.
        std::function<void()> ready;
        std::function<void(const Call& call)> call;
        /// The program ended by itself: "" for normally, else its exception line.
        std::function<void(bool ok, const std::string& error)> done;
        std::function<void(bool error, const std::string& text)> output;
        /// The process has ended (always the last event).
        std::function<void(std::optional<int> code)> exited;
    };

    /// `shims`: the folder with _live_main.py.
    static base::Result<std::unique_ptr<LiveProcess>> start(const std::filesystem::path& python, const std::filesystem::path& shims,
                                                           base::MainQueue& queue, Events events);
    ~LiveProcess();
    LiveProcess(const LiveProcess&) = delete;
    LiveProcess& operator=(const LiveProcess&) = delete;

    bool isReady() const { return m_ready; }
    bool hasExited() const { return m_exited; }
    void setEvents(Events events) { m_events = std::move(events); }

    /// Runs the program: {root, entry, fwVersion, ports, mirror}.
    void begin(const base::Json& start);
    void patch(const base::Json& patch);
    /// `result`: {ok, value} or {ok: false, error}.
    void reply(std::uint32_t number, const base::Json& result, std::string_view raw = {});
    /// Asks the program to end at its next hub call or sleep.
    void stop();
    /// Ends it now, with everything it started.
    void kill();
    /// A line for input() (with its newline).
    void input(std::string_view text);

  private:
    LiveProcess(base::MainQueue& queue, Events events);
    void pump();

    base::MainQueue& m_queue;
    Events m_events;
    std::optional<base::Process> m_process;
    MessageReader m_reader;
    bool m_ready = false;
    bool m_exited = false;
    std::shared_ptr<LiveProcess*> m_self = std::make_shared<LiveProcess*>(this);
    std::shared_ptr<bool> m_pumpQueued = std::make_shared<bool>(false);
};

} // namespace b2op::live
