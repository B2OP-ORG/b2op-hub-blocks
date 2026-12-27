#pragma once

#include "base/Json.h"
#include "base/Result.h"
#include "device/Remote.h"
#include "remote/Layout.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace b2op::device
{
class DeviceManager;
} // namespace b2op::device
namespace b2op::project
{
class Workbench;
} // namespace b2op::project
namespace b2op::run
{
class Runner;
struct RunTarget;
} // namespace b2op::run

// The remote controller while programs run, one session per hub (a port of the web app's
// src/remote/session.ts). It follows each hub's program state, whether or not a controller is
// shown: while a program runs, the layouts of its project that apply to the file it runs are
// live for that hub, and when it ends they go back to edit mode. Each hub has its own control
// values and program messages.
//
//   start:   before the editor runs a program (Runner::beforeRun): CLEAR, DEFINE every control,
//            SET the start values and wait for the answer, so the program sees them from its
//            first line. A program started otherwise gets the same as soon as it is seen.
//   running: changes go to the hub's RemoteSender (merged or at once), which also repeats
//            every value every 250 ms. A program may set a control: it takes the value.
//   end:     program ended, stopped or hub gone: CLEAR. A reload keeps the session and its
//            values across the stop and the start.
namespace b2op::remote
{

enum class Phase
{
    /// Edit mode.
    Idle,
    /// Controls are being defined; the program starts after that.
    Starting,
    Running,
};

/// A value the program sends (remote.create_message()), shown by indicators of that name.
struct ProgramMessage
{
    std::string name;
    device::RemoteType type = device::RemoteType::Int;
    Json value;
};

/// What a hub's controller shows.
struct DeviceRemote
{
    Phase phase = Phase::Idle;
    /// Control name → value.
    std::map<std::string, Json> values;
    /// Program messages by id.
    std::map<int, ProgramMessage> messages;
    /// The project and its layout files live for this hub.
    int project = 0;
    std::vector<std::string> layouts;
};

/// The message called `name`, if the program sent one.
const ProgramMessage* messageByName(const DeviceRemote& remote, std::string_view name);
/// Between the protocol's values and JSON ones.
Json jsonOf(const device::RemoteValue& value);
device::RemoteValue remoteValueOf(const Json& value, device::RemoteType type);

class Sessions
{
  public:
    struct Needs
    {
        device::DeviceManager& devices;
        run::Runner& runner;
        project::Workbench& bench;
        /// The project in front, for programs the editor did not start; 0 for none.
        std::function<int()> activeProject;
    };
    /// Takes over the runner's beforeRun.
    explicit Sessions(Needs needs);
    ~Sessions();
    Sessions(const Sessions&) = delete;
    Sessions& operator=(const Sessions&) = delete;

    /// Follows the hubs' program states and the hubs that come and go. Call it often.
    void tick();

    /// A hub's controller (edit mode when it has none).
    const DeviceRemote& of(const std::string& key) const;
    /// Hubs on which a layout file of a project is live, in the order they connected.
    std::vector<std::string> liveOn(int project, const std::string& file) const;
    /// A control takes a value on a hub. `merge` (sliders, joysticks): sent with the other
    /// changes of the next moment; otherwise at once, so a quick press and release both arrive.
    void setControl(const std::string& key, const std::string& name, Json value, bool merge = false);
    /// Safety: springy sliders, buttons and joysticks of every live hub go back to rest at once
    /// (the window lost the focus or was minimised: a release may never come).
    void releaseAll();

    // ── Live mode: the program runs on this computer and uses the controls directly ───────

    /// The controls a hub's program sees: [{id, name, type, value}]; none in edit mode.
    std::optional<Json> liveControls(const std::string& key) const;
    /// What the program did (remote.py: {"op": "define" | "set" | "clear", …}), as if the hub
    /// had reported it.
    void programEvent(const std::string& key, const Json& event);
    /// Changes whenever something shown changes.
    unsigned revision() const { return m_revision; }

  private:
    struct Runtime;
    Runtime& runtime(const std::string& key);
    void beforeRun(const std::string& key, const run::RunTarget& target, std::function<void(base::Result<>)> done);
    /// CLEAR, DEFINE, SET for a hub; `done(true)` when it is still the current start.
    void define(const std::string& key, const std::optional<run::RunTarget>& target, std::function<void(base::Result<bool>)> done);
    void stream(const std::string& key);
    void toIdle(const std::string& key);
    void ended(const std::string& key, const char* reason);
    void gone(const std::string& key);
    void attachLate(const std::string& key);
    void apply(const std::string& key, const device::RemoteEvent& event);
    void note(const std::string& key, const std::string& reason, bool error = false);
    int projectFor(const std::string& key, const std::optional<run::RunTarget>& target) const;
    std::vector<device::RemoteEntry> entries(const std::string& key) const;

    Needs m_needs;
    std::map<std::string, DeviceRemote> m_devices;
    std::map<std::string, std::unique_ptr<Runtime>> m_runtimes;
    unsigned m_revision = 0;
    std::shared_ptr<Sessions*> m_self = std::make_shared<Sessions*>(this);
};

} // namespace b2op::remote
