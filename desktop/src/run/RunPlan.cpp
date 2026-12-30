#include "run/RunPlan.h"

#include "i18n/Translations.h"

#include <algorithm>

namespace b2op::run
{

using i18n::tr;

std::optional<std::string> boundEntry(const project::Project& project, const std::string& chipId)
{
    const project::HubBinding* binding = project.binding(chipId);
    return binding ? std::optional(binding->entry) : std::nullopt;
}

RunPlan resolveRunPlan(const project::Project& project, const std::vector<Runnable>& runnable,
                       const std::string& defaultKey, const std::function<std::string(const std::string&)>& label)
{
    RunPlan plan;
    if (runnable.empty())
    {
        plan.problem = PlanProblem{tr("storage.noHubTitle"), tr("storage.noHubBody")};
        return plan;
    }
    for (const Runnable& hub : runnable)
    {
        const std::optional<std::string> entry = boundEntry(project, hub.chipId);
        if (!entry)
            continue;
        if (!project.file(*entry))
        {
            plan.items.clear();
            plan.problem = PlanProblem{
                tr("runs.missingHubFile"),
                tr("runs.missingHubFileBody", {{"hub", label(hub.key)}, {"file", entry->empty() ? tr("runs.noFile") : *entry}})};
            return plan;
        }
        plan.items.push_back({hub.key, *entry});
    }
    if (!plan.items.empty())
        return plan;
    if (!project.file("main.py"))
    {
        plan.problem = PlanProblem{tr("runs.noMainTitle"), tr("runs.noMainBody", {{"project", project.title}})};
        return plan;
    }
    std::string key = defaultKey;
    if (key.empty() && runnable.size() == 1)
        key = runnable.front().key;
    if (key.empty())
        plan.pick = true;
    else
        plan.items.push_back({key, "main.py"});
    return plan;
}

} // namespace b2op::run
