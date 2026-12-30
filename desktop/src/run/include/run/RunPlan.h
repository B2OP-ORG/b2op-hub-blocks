#pragma once

#include "project/Project.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

// Which hub runs which file when the user presses Run. Ported from src/run/runPlan.ts: every
// connected hub bound in the project runs its file. When none is connected, main.py runs on the
// active hub, or the only one; otherwise the user picks one.
namespace b2op::run
{

/// A connected hub that can run programs.
struct Runnable
{
    std::string key;
    /// Empty if it has none.
    std::string chipId;
};

struct PlanItem
{
    std::string deviceKey;
    std::string entry;
    friend bool operator==(const PlanItem&, const PlanItem&) = default;
};

/// Translated, for a message.
struct PlanProblem
{
    std::string title;
    std::string body;
};

struct RunPlan
{
    std::vector<PlanItem> items;
    /// Why it cannot run.
    std::optional<PlanProblem> problem;
    /// Several hubs, none active: ask which one runs main.py.
    bool pick = false;
};

/// The file a hub is bound to, if any.
std::optional<std::string> boundEntry(const project::Project& project, const std::string& chipId);
/// `defaultKey`: the active hub if it can run programs, else empty. `label` names a hub.
RunPlan resolveRunPlan(const project::Project& project, const std::vector<Runnable>& runnable,
                       const std::string& defaultKey, const std::function<std::string(const std::string&)>& label);

} // namespace b2op::run
