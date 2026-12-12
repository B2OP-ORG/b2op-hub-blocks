#pragma once

#include "project/Project.h"

#include <array>
#include <chrono>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

// While a program runs, edits to project files reload it: stop, upload what changed, run again.
// Each kind of file has its own rule: off, after a delay since the last change, or when the
// focus leaves the editor. Ported from src/run/autoReload.ts.
namespace b2op::run
{

enum class ReloadKind
{
    Blocks,
    Scenes,
    Python,
};

struct ReloadRule
{
    enum class Mode
    {
        Off,
        Delay,
        Focus,
    };
    Mode mode = Mode::Off;
    std::chrono::milliseconds delay{1000};
};

/// One project. Belongs to the main thread; the caller does the reload.
class AutoReload
{
  public:
    using Clock = std::chrono::steady_clock;
    using Rules = std::array<ReloadRule, 3>;

    void setRules(const Rules& rules) { m_rules = rules; }
    /// A program of the project started, or was reloaded, with these files.
    void started(const project::Project& project);
    /// No program of the project runs any more.
    void stopped();
    bool isWatching() const { return m_watching; }
    /// The project changed. Only changes that differ from what runs count: for blocks files only
    /// the generated Python.
    void changed(const project::Project& project, Clock::time_point now = Clock::now());
    /// The focus left the editor.
    void focusLeft();
    /// True when it is time to reload. `busy`: a transfer or reload is going on; it is tried
    /// again a little later.
    bool due(bool busy, Clock::time_point now = Clock::now());
    std::optional<Clock::time_point> nextWake() const;
    /// Names of the files that differ from what runs, for the console.
    std::vector<std::string> changedNames(const project::Project& project) const;

    static constexpr std::chrono::milliseconds kRetry{500};

  private:
    struct Key
    {
        ReloadKind kind;
        std::string key;
    };
    using Keys = std::map<std::string, Key>;
    static Keys snapshot(const project::Project& project);
    std::set<ReloadKind> kindsChanged(const Keys& keys) const;
    void clear();

    Rules m_rules{};
    bool m_watching = false;
    Keys m_baseline;
    Keys m_keys;
    std::set<ReloadKind> m_dirty;
    std::map<ReloadKind, Clock::time_point> m_timers;
    bool m_left = false;
};

} // namespace b2op::run
