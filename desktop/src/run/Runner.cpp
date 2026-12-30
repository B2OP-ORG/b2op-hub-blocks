#include "run/Runner.h"

#include "device/ErrorKeys.h"
#include "i18n/Translations.h"
#include "project/Folder.h"
#include "project/Paths.h"

#include <fmt/format.h>

#include <algorithm>
#include <regex>

namespace b2op::run
{

using device::HubClient;
using device::Part;
using device::Session;
using i18n::tr;

namespace
{

base::Error simpleError(const char* key, std::vector<std::pair<std::string, std::string>> values = {})
{
    return base::Error{key, key, std::move(values)};
}

} // namespace

Runner::Runner(Needs needs) : m_needs(needs)
{
    m_needs.devices.alsoWanted = [this] {
        std::vector<std::string> keys;
        for (const std::unique_ptr<project::OpenProject>& open : m_needs.bench.projects())
        {
            for (const project::HubBinding& binding : open->project().hubs)
                keys.push_back(device::DeviceManager::keyOfChip(binding.chipId));
        }
        std::ranges::sort(keys);
        keys.erase(std::ranges::unique(keys).begin(), keys.end());
        return keys;
    };
}

Runner::~Runner()
{
    *m_self = nullptr;
    m_needs.devices.alsoWanted = {};
    for (auto& [key, stop] : m_cancel)
        stop.request_stop();
}

// ── Helpers ──────────────────────────────────────────────────────────────────────────────

Session* Runner::session(const std::string& key) const
{
    return m_needs.devices.find(key);
}

const project::OpenProject* Runner::open(int project) const
{
    return m_needs.bench.find(project);
}

std::string Runner::label(const std::string& key) const
{
    return m_needs.devices.label(key);
}

void Runner::note(const std::string& key, const std::string& text, bool error) const
{
    m_needs.devices.console().note(text, key, error);
}

void Runner::message(const std::string& title, const std::string& body) const
{
    if (ask.message)
        ask.message(title, body);
}

void Runner::report(const char* operation, const base::Error& error, const std::string& key) const
{
    const std::string op = tr(fmt::format("runs.ops.{}", operation));
    if (error.key == device::errors::kCancelled)
    {
        note(key, tr("deviceFiles.log.cancelled", {{"op", op}}));
        return;
    }
    note(key, tr("deviceFiles.log.failed", {{"op", op}, {"error", tr(error)}}), true);
    const std::string title = session(key) ? tr(fmt::format("runs.failedOn.{}", operation), {{"device", label(key)}})
                                           : tr(fmt::format("runs.failed.{}", operation));
    message(title, tr(error));
}

bool Runner::isSingleProject(const Session& session)
{
    return session.has(Part::Files) && !session.profile().has("sd");
}

std::vector<Runnable> Runner::runnable() const
{
    std::vector<Runnable> result;
    for (const std::unique_ptr<Session>& s : m_needs.devices.sessions())
    {
        if (s->has(Part::Program) && !s->isClosing())
            result.push_back({s->key(), s->hello().chipId});
    }
    return result;
}

const TransferStatus* Runner::transfer(const std::string& deviceKey) const
{
    const auto found = m_transfers.find(deviceKey);
    return found == m_transfers.end() ? nullptr : &found->second;
}

const std::optional<RunTarget> Runner::lastRun(const std::string& deviceKey) const
{
    const auto found = m_lastRun.find(deviceKey);
    return found == m_lastRun.end() ? std::nullopt : std::optional(found->second);
}

std::vector<std::string> Runner::projectDevices(int project) const
{
    std::vector<std::string> keys;
    for (const std::unique_ptr<Session>& s : m_needs.devices.sessions())
    {
        const auto found = m_lastRun.find(s->key());
        if (found != m_lastRun.end() && found->second.project == project)
            keys.push_back(s->key());
    }
    return keys;
}

std::vector<std::string> Runner::stopTargets(int project) const
{
    std::vector<std::string> mine;
    for (const std::string& key : projectDevices(project))
    {
        if (session(key)->isRunning())
            mine.push_back(key);
    }
    if (!mine.empty())
        return mine;
    std::vector<std::string> all;
    for (const std::unique_ptr<Session>& s : m_needs.devices.sessions())
    {
        if (s->isRunning())
            all.push_back(s->key());
    }
    return all;
}

std::vector<std::string> Runner::uploadTargets(int project) const
{
    const project::OpenProject* o = open(project);
    if (!o)
        return {};
    std::vector<std::string> bound;
    for (const Runnable& hub : runnable())
    {
        if (boundEntry(o->project(), hub.chipId))
            bound.push_back(hub.key);
    }
    if (!bound.empty())
        return bound;
    const Session* active = m_needs.devices.active();
    if (active && active->has(Part::Program))
        return {active->key()};
    const std::vector<Runnable> all = runnable();
    return all.size() == 1 ? std::vector<std::string>{all.front().key} : std::vector<std::string>{};
}

std::string Runner::entryFor(int project, const std::string& deviceKey) const
{
    const project::OpenProject* o = open(project);
    const Session* s = session(deviceKey);
    if (!o || !s)
        return "main.py";
    return boundEntry(o->project(), s->hello().chipId).value_or("main.py");
}

bool Runner::isFileUnsynced(int project, const std::string& path, const std::vector<std::string>& deviceKeys) const
{
    const project::OpenProject* o = open(project);
    const project::ProjectFile* file = o ? o->project().file(path) : nullptr;
    if (!file || deviceKeys.empty())
        return false;
    const std::string hash = uploadHash(*file);
    return std::ranges::any_of(deviceKeys, [&](const std::string& key) {
        const UploadRecords::Files files = m_needs.records.of(o->project().id, key);
        const auto found = files.find(path);
        return found == files.end() || found->second != hash;
    });
}

void Runner::setTransfer(const std::string& key, std::optional<TransferStatus> status)
{
    if (status)
        m_transfers[key] = std::move(*status);
    else
        m_transfers.erase(key);
}

StatusReport Runner::reporter(const std::string& key)
{
    // From the session's thread; the status lives on the main thread.
    return [this, self = m_self, key](const TransferStatus& status) {
        m_needs.queue.post([self, key, status] {
            if (*self && (*self)->m_syncing.contains(key))
                (*self)->setTransfer(key, status);
        });
    };
}

// ── Running ──────────────────────────────────────────────────────────────────────────────

void Runner::pick(int project, std::function<void(std::optional<std::string>)> answer)
{
    const project::OpenProject* o = open(project);
    std::vector<std::string> keys;
    for (const Runnable& hub : runnable())
        keys.push_back(hub.key);
    if (!o || !ask.pickDevice)
    {
        answer(std::nullopt);
        return;
    }
    ask.pickDevice(tr("runs.runOn", {{"project", o->project().title}}), tr("runs.pickHub"), keys,
                   [this, self = m_self, answer = std::move(answer)](std::optional<std::string> key) {
                       if (!*self)
                           return;
                       if (key)
                           m_needs.devices.setActive(*key);
                       answer(std::move(key));
                   });
}

void Runner::run(int project)
{
    const project::OpenProject* o = open(project);
    if (!o)
        return;
    const Session* active = m_needs.devices.active();
    const std::string defaultKey = active && active->has(Part::Program) ? active->key() : std::string();
    const RunPlan plan = resolveRunPlan(o->project(), runnable(), defaultKey, [this](const std::string& key) {
        return label(key);
    });
    if (plan.problem)
    {
        message(plan.problem->title, plan.problem->body);
        return;
    }
    if (plan.pick)
    {
        pick(project, [this, project](std::optional<std::string> key) {
            if (key)
                runItems(project, {{*key, "main.py"}});
        });
        return;
    }
    runItems(project, plan.items);
}

void Runner::runItems(int project, const std::vector<PlanItem>& items)
{
    for (const PlanItem& item : items)
        runEntry(item.deviceKey, project, item.entry);
}

void Runner::runOn(int project, const std::string& deviceKey)
{
    const project::OpenProject* o = open(project);
    if (!o)
        return;
    const std::string entry = entryFor(project, deviceKey);
    if (!o->project().file(entry))
    {
        message(tr("runs.noEntryTitle", {{"file", entry}}),
                tr("runs.noEntryBody", {{"project", o->project().title}, {"file", entry}}));
        return;
    }
    runEntry(deviceKey, project, entry);
}

void Runner::runFile(int project, const std::string& path, std::string deviceKey)
{
    const project::OpenProject* o = open(project);
    if (!o || !o->project().file(path))
    {
        message(tr("runs.noFileTitle"), tr("runs.noFileBody"));
        return;
    }
    if (deviceKey.empty())
    {
        const Session* active = m_needs.devices.active();
        const std::vector<Runnable> all = runnable();
        if (active && active->has(Part::Program))
            deviceKey = active->key();
        else if (all.size() == 1)
            deviceKey = all.front().key;
    }
    if (deviceKey.empty())
    {
        if (runnable().empty())
            message(tr("storage.noHubTitle"), tr("storage.noHubBody"));
        else
            message(tr("runs.pickHubTitle"), tr("runs.pickHubBody"));
        return;
    }
    runEntry(deviceKey, project, path);
}

void Runner::runEntry(const std::string& key, int project, const std::string& entry, Done done)
{
    const auto finish = [this, self = m_self, key, done](bool ok) {
        if (!*self)
            return;
        m_starting.erase(key);
        if (done)
            done(ok);
    };
    Session* s = session(key);
    const project::OpenProject* o = open(project);
    if (!s || !o)
    {
        finish(false);
        return;
    }
    // A reload has just stopped it; the hub's report of that may still be on its way.
    if (s->isRunning() && !m_reloading.contains(key))
    {
        note(key, tr("runs.log.alreadyRunning"));
        finish(false);
        return;
    }
    RunTarget target{project, entry, {}};
    m_lastRun[key] = target;
    if (!m_reloading.contains(key))
        m_stopped.erase(key);
    m_starting.insert(key);
    if (o->project().liveMode() && runLive)
    {
        runEntryLive(key, project, entry, target, finish);
        return;
    }
    if (o->project().liveMode())
        note(key, tr("desktop.run.liveLater"));
    sync(key, project, {}, [this, self = m_self, key, project, entry, target, finish](base::Result<SyncResult> synced) {
        if (!*self)
            return;
        if (!synced)
        {
            report("run", synced.error(), key);
            finish(false);
            return;
        }
        if (synced->uploaded > 0)
            note(key, tr("runs.log.uploaded", {{"count", synced->uploaded}}));
        const Session* now = session(key);
        const project::OpenProject* still = open(project);
        if (!now || !still)
        {
            finish(false);
            return;
        }
        RunTarget started = target;
        started.path = devicePathOn(isSingleProject(*now), still->project().title, entry);
        m_lastRun[key] = started;
        startProgram(key, started.path, started, finish);
    });
}

bool usesHubNet(std::string_view source)
{
    static const std::regex pattern(R"(\bhub\.net\b|from\s+hub\s+import\s+[^\n]*\bnet\b|import\s+hub\.net\b)");
    return std::regex_search(source.begin(), source.end(), pattern);
}

void Runner::runEntryLive(const std::string& key, int project, const std::string& entry, const RunTarget& target, Done finish)
{
    // Runs on this computer from the project folder: only the manifest may go to the hub.
    const Session* s = session(key);
    const project::OpenProject* o = open(project);
    RunTarget started = target;
    started.path = devicePathOn(isSingleProject(*s), o->project().title, entry);
    m_lastRun[key] = started;
    const auto go = [this, self = m_self, key, started, finish] {
        if (!*self)
            return;
        // As before an upload's start: the remote controller defines its controls.
        const auto live = [this, self, key, started, finish](base::Result<> prepared) {
            if (!*self)
                return;
            if (!prepared)
            {
                report("run", prepared.error(), key);
                finish(false);
                return;
            }
            if (m_stopped.contains(key))
            {
                finish(false);
                return;
            }
            runLive(key, started, [this, self, key, finish](bool ok) {
                // Stop came while the session began.
                if (*self && ok && m_stopped.contains(key))
                    m_needs.devices.stopProgram(key);
                finish(ok);
            });
        };
        if (beforeRun)
            beforeRun(key, started, live);
        else
            live({});
    };
    // hub.net reaches only hubs running the same project: the hub finds its project by the
    // manifest next to the program, so that goes up (only it).
    const bool net = std::ranges::any_of(o->project().files, [](const project::ProjectFile& f) { return !f.binary && usesHubNet(f.content); });
    if (!net)
    {
        go();
        return;
    }
    sync(key, project, {.manifestOnly = true}, [this, self = m_self, key, go, finish](base::Result<SyncResult> synced) {
        if (!*self)
            return;
        if (!synced)
        {
            report("run", synced.error(), key);
            finish(false);
            return;
        }
        go();
    });
}

void Runner::startProgram(const std::string& key, const std::string& path, const RunTarget& target, Done done)
{
    Session* s = session(key);
    if (!s || !s->has(Part::Program))
    {
        message(tr("runs.failed.run"), tr("runs.cantRun", {{"device", s ? label(key) : key}}));
        if (done)
            done(false);
        return;
    }
    auto go = [this, self = m_self, key, path, done] {
        // Stop was pressed meanwhile.
        if (m_stopped.erase(key))
        {
            note(key, tr("runs.log.stop"));
            if (done)
                done(false);
            return;
        }
        Session* now = session(key);
        if (!now)
        {
            if (done)
                done(false);
            return;
        }
        note(key, tr("runs.log.run", {{"path", path}}));
        now->run<void>([path](HubClient& client, const std::stop_token&) { return client.run(path); },
                       [this, self, key, done](base::Result<> started) {
                           if (!*self)
                               return;
                           if (!started)
                               report("run", started.error(), key);
                           if (done)
                               done(started.has_value());
                       });
    };
    if (!beforeRun)
    {
        go();
        return;
    }
    beforeRun(key, target, [this, self = m_self, key, done, go = std::move(go)](base::Result<> ready) {
        if (!*self)
            return;
        if (!ready)
        {
            report("run", ready.error(), key);
            if (done)
                done(false);
            return;
        }
        go();
    });
}

void Runner::runPath(const std::string& key, const std::string& path, Done done)
{
    const RunTarget target{0, {}, path};
    m_lastRun[key] = target;
    if (!m_reloading.contains(key))
        m_stopped.erase(key);
    startProgram(key, path, target, std::move(done));
}

// ── Uploading ────────────────────────────────────────────────────────────────────────────

void Runner::sync(const std::string& key, int project, SyncOptions options,
                  std::function<void(base::Result<SyncResult>)> done)
{
    Session* s = session(key);
    const project::OpenProject* o = open(project);
    if (!s || !o)
    {
        done(base::fail(simpleError("runs.sync.gone")));
        return;
    }
    if (!s->has(Part::Files))
    {
        done(base::fail(simpleError("runs.sync.noStorage", {{"device", label(key)}})));
        return;
    }
    if (m_syncing.contains(key))
    {
        done(base::fail(simpleError("runs.sync.busy")));
        return;
    }
    if (o->project().version.size() && project::projectCompat(o->project().version) == project::Compat::Newer)
    {
        done(base::fail(simpleError("desktop.run.newerProject")));
        return;
    }
    // What the user sees now goes up; the disk follows soon.
    const auto snapshot = std::make_shared<const project::Project>(o->project());
    m_needs.bench.saveSoon();
    m_syncing.insert(key);
    auto finish = [this, self = m_self, key, done](base::Result<SyncResult> result) {
        if (!*self)
            return;
        m_syncing.erase(key);
        m_cancel.erase(key);
        setTransfer(key, std::nullopt);
        m_needs.records.save();
        done(std::move(result));
    };
    if (!isSingleProject(*s) || m_rootOwner[s->number()] == snapshot->id)
    {
        syncNow(key, *snapshot, options, std::move(finish));
        return;
    }
    const int number = s->number();
    UploadRecords& records = m_needs.records;
    s->run<std::optional<RootClaim>>(
        [snapshot, key, &records](HubClient& client, const std::stop_token&) {
            return checkRoot(client, *snapshot, key, records);
        },
        [this, self = m_self, key, number, snapshot, options, finish](base::Result<std::optional<RootClaim>> claim) {
            if (!*self)
                return;
            if (!claim)
            {
                finish(base::fail(claim.error()));
                return;
            }
            if (!*claim)
            {
                m_rootOwner[number] = snapshot->id;
                syncNow(key, *snapshot, options, finish);
                return;
            }
            const auto replace = [this, self, key, number, snapshot, options, finish,
                                  count = (*claim)->entries.size()](bool yes) {
                if (!*self)
                    return;
                Session* now = session(key);
                if (!yes || !now)
                {
                    finish(base::fail(simpleError(device::errors::kCancelled)));
                    return;
                }
                std::stop_source stop;
                m_cancel[key] = stop;
                now->run<void>(
                    [key, &records = m_needs.records, stop, report = reporter(key)](HubClient& client,
                                                                                     const std::stop_token&) {
                        return clearRoot(client, key, records, stop.get_token(), report);
                    },
                    [this, self, key, number, snapshot, options, finish, count](base::Result<> cleared) {
                        if (!*self)
                            return;
                        if (!cleared)
                        {
                            finish(base::fail(cleared.error()));
                            return;
                        }
                        note(key, tr("runs.log.cleared", {{"count", static_cast<int>(count)}}));
                        m_rootOwner[number] = snapshot->id;
                        syncNow(key, *snapshot, options, finish);
                    },
                    {Session::Lane::Commands, Session::Activity::Transfer});
            };
            if (ask.replaceRoot)
                ask.replaceRoot(key, snapshot->title, **claim, replace);
            else
                replace(false);
        },
        {Session::Lane::Commands, Session::Activity::Transfer});
}

void Runner::syncNow(const std::string& key, const project::Project& snapshot, const SyncOptions& options,
                     std::function<void(base::Result<SyncResult>)> done)
{
    Session* s = session(key);
    if (!s)
    {
        done(base::fail(simpleError("runs.sync.gone")));
        return;
    }
    const bool single = isSingleProject(*s);
    UploadRecords& records = m_needs.records;
    std::stop_source stop;
    m_cancel[key] = stop;
    s->run<SyncResult>(
        [project = snapshot, single, key, &records, options, stop, report = reporter(key)](
            HubClient& client, const std::stop_token& task) {
            // Cancelled from here, or because the session goes.
            std::stop_source both;
            std::stop_callback mine(stop.get_token(), [&] { both.request_stop(); });
            std::stop_callback theirs(task, [&] { both.request_stop(); });
            return syncProject(client, project, single, key, records, options, both.get_token(), report);
        },
        std::move(done), {Session::Lane::Commands, Session::Activity::Transfer});
}

void Runner::upload(int project, bool all, std::vector<std::string> deviceKeys)
{
    if (deviceKeys.empty())
        deviceKeys = uploadTargets(project);
    if (deviceKeys.empty())
    {
        message(tr("storage.noHubTitle"), tr("storage.noHubBody"));
        return;
    }
    uploadTo(project, deviceKeys, {.all = all});
}

void Runner::uploadFile(int project, const std::string& path)
{
    const std::vector<std::string> keys = uploadTargets(project);
    if (keys.empty())
    {
        message(tr("storage.noHubTitle"), tr("storage.noHubBody"));
        return;
    }
    uploadTo(project, keys, {.all = true, .only = {path}});
}

void Runner::uploadTo(int project, const std::vector<std::string>& keys, const SyncOptions& options)
{
    for (const std::string& key : keys)
    {
        sync(key, project, options, [this, self = m_self, key](base::Result<SyncResult> result) {
            if (!*self)
                return;
            if (!result)
            {
                report("upload", result.error(), key);
                return;
            }
            if (result->uploaded == 0)
                note(key, tr("runs.log.upToDate"));
            else if (result->unchanged > 0)
                note(key, tr("runs.log.uploadedUnchanged", {{"count", result->uploaded}, {"unchanged", result->unchanged}}));
            else
                note(key, tr("runs.log.uploaded", {{"count", result->uploaded}}));
        });
    }
}

void Runner::cancel(const std::string& deviceKey)
{
    if (const auto found = m_cancel.find(deviceKey); found != m_cancel.end())
        found->second.request_stop();
}

// ── Reloading and stopping ───────────────────────────────────────────────────────────────

void Runner::reload(int project)
{
    std::vector<std::string> keys;
    for (const std::string& key : projectDevices(project))
    {
        if (session(key)->isRunning())
            keys.push_back(key);
    }
    if (keys.empty())
    {
        run(project);
        return;
    }
    for (const std::string& key : keys)
        reloadOne(key, {});
}

void Runner::reloadDevice(const std::string& deviceKey)
{
    reloadOne(deviceKey, {});
}

void Runner::reloadOne(const std::string& key, Done done)
{
    Session* s = session(key);
    if (!s || !s->has(Part::Program) || m_reloading.contains(key) || m_syncing.contains(key))
    {
        if (done)
            done(false);
        return;
    }
    m_reloading.insert(key);
    m_stopped.erase(key);
    auto finish = [this, self = m_self, key, done](bool ok) {
        if (!*self)
            return;
        m_reloading.erase(key);
        if (done)
            done(ok);
    };
    auto again = [this, self = m_self, key, finish] {
        if (!*self)
            return;
        const std::optional<RunTarget> target = lastRun(key);
        if (target && target->project == 0 && !target->path.empty())
        {
            runPath(key, target->path, finish);
            return;
        }
        if (target && open(target->project) && open(target->project)->project().file(target->entry))
        {
            runEntry(key, target->project, target->entry, finish);
            return;
        }
        if (const project::OpenProject* active = m_needs.bench.active())
        {
            const std::string entry = entryFor(active->id(), key);
            if (active->project().file(entry))
            {
                runEntry(key, active->id(), entry, finish);
                return;
            }
        }
        finish(false);
    };
    if (!s->isRunning())
    {
        again();
        return;
    }
    s->run<void>([](HubClient& client, const std::stop_token&) { return client.stopProgram(); },
                 [this, self = m_self, key, finish, again](base::Result<> stopped) {
                     if (!*self)
                         return;
                     if (!stopped)
                     {
                         note(key, tr("runs.log.reloadStopFailed", {{"error", tr(stopped.error())}}), true);
                         finish(false);
                         return;
                     }
                     note(key, tr("runs.log.reload"));
                     again();
                 },
                 {Session::Lane::Urgent, Session::Activity::Busy});
}

void Runner::stop(int project)
{
    // A start that is on its way, after an upload or in a reload, does not happen any more.
    for (const std::string& key : projectDevices(project))
    {
        if (m_syncing.contains(key) || m_reloading.contains(key) || m_starting.contains(key))
        {
            m_stopped.insert(key);
            cancel(key);
        }
    }
    for (const std::string& key : stopTargets(project))
        m_needs.devices.stopProgram(key);
}

// ── Open from hub ────────────────────────────────────────────────────────────────────────

void Runner::listHubProjects(const std::string& deviceKey,
                             std::function<void(base::Result<std::vector<HubProject>>)> done)
{
    Session* s = session(deviceKey);
    if (!s || !s->has(Part::Files))
    {
        done(base::fail(simpleError("runs.sync.gone")));
        return;
    }
    const bool single = isSingleProject(*s);
    const std::string fallback = tr("deviceFiles.projectFallback");
    s->run<std::vector<HubProject>>(
        [single, fallback](HubClient& client, const std::stop_token&) {
            return run::listHubProjects(client, single, fallback);
        },
        std::move(done), {Session::Lane::Commands, Session::Activity::Busy});
}

void Runner::downloadProject(const std::string& deviceKey, const std::string& folder,
                             std::function<void(base::Result<project::Entries>)> done)
{
    Session* s = session(deviceKey);
    if (!s || !s->has(Part::Files) || m_syncing.contains(deviceKey))
    {
        done(base::fail(simpleError(s ? "runs.sync.busy" : "runs.sync.gone")));
        return;
    }
    const bool single = isSingleProject(*s);
    m_syncing.insert(deviceKey);
    std::stop_source stop;
    m_cancel[deviceKey] = stop;
    s->run<project::Entries>(
        [folder, single, stop, report = reporter(deviceKey)](HubClient& client, const std::stop_token&) {
            return run::downloadProject(client, folder, single, stop.get_token(), report);
        },
        [this, self = m_self, deviceKey, done = std::move(done)](base::Result<project::Entries> entries) {
            if (!*self)
                return;
            m_syncing.erase(deviceKey);
            m_cancel.erase(deviceKey);
            setTransfer(deviceKey, std::nullopt);
            done(std::move(entries));
        },
        {Session::Lane::Commands, Session::Activity::Transfer});
}

// ── Background ───────────────────────────────────────────────────────────────────────────

void Runner::setReloadRules(const AutoReload::Rules& rules)
{
    m_rules = rules;
    for (auto& [id, watch] : m_watches)
        watch.reload.setRules(rules);
}

void Runner::editorLeft()
{
    for (auto& [id, watch] : m_watches)
        watch.reload.focusLeft();
}

std::optional<Runner::Clock::time_point> Runner::nextWake() const
{
    std::optional<Clock::time_point> wake;
    for (const auto& [id, watch] : m_watches)
    {
        if (const std::optional<Clock::time_point> when = watch.reload.nextWake())
            wake = wake ? std::min(*wake, *when) : *when;
    }
    return wake;
}

void Runner::watchRuns(Clock::time_point now)
{
    std::erase_if(m_watches, [&](const auto& entry) { return !open(entry.first); });
    bool startedByUs = false;
    for (const auto& [key, target] : m_lastRun)
        startedByUs = startedByUs || (target.project != 0 && session(key));
    for (const std::unique_ptr<project::OpenProject>& o : m_needs.bench.projects())
    {
        Watch& watch = m_watches[o->id()];
        watch.reload.setRules(m_rules);
        const std::vector<std::string> mine = projectDevices(o->id());
        bool running = std::ranges::any_of(mine, [&](const std::string& key) { return session(key)->isRunning(); });
        // A program started on the hub itself counts for the active project.
        if (!startedByUs && m_needs.bench.active() == o.get())
            running = std::ranges::any_of(m_needs.devices.sessions(),
                                          [](const std::unique_ptr<Session>& s) { return s->isRunning(); });
        const bool reloading = std::ranges::any_of(mine, [&](const std::string& key) { return isReloading(key); });
        if (running && !watch.running && !reloading)
            watch.reload.started(o->project());
        else if (!running && watch.running && !reloading)
            watch.reload.stopped();
        watch.running = running || (watch.running && reloading);
        if (o->revision() != watch.revision)
        {
            watch.revision = o->revision();
            watch.reload.changed(o->project(), now);
        }
        if (watch.reload.due(isBusy(), now))
        {
            const std::vector<std::string> names = watch.reload.changedNames(o->project());
            std::string list;
            for (const std::string& name : names)
                list += (list.empty() ? ": " : ", ") + name;
            for (const std::string& key : mine.empty() ? stopTargets(o->id()) : mine)
                note(key, tr("runs.log.autoReload") + list);
            watch.reload.started(o->project());
            reload(o->id());
        }
    }
}

void Runner::syncHubNames()
{
    std::string signature;
    for (const std::unique_ptr<Session>& s : m_needs.devices.sessions())
        signature += s->key() + "=" + s->name() + ";";
    for (const std::unique_ptr<project::OpenProject>& o : m_needs.bench.projects())
        signature += fmt::format("{}:{};", o->id(), o->revision());
    if (signature == m_namesSignature)
        return;
    m_namesSignature = signature;
    for (const std::unique_ptr<Session>& s : m_needs.devices.sessions())
    {
        const std::string chip = s->hello().chipId;
        if (chip.empty() || s->name().empty())
            continue;
        for (const std::unique_ptr<project::OpenProject>& o : m_needs.bench.projects())
        {
            const project::HubBinding* binding = o->project().binding(chip);
            if (!binding || binding->name == s->name() || o->isReadOnly())
                continue;
            m_needs.bench.change(o->id(), [&](project::Project& p) {
                p.bind(chip, binding->entry, s->name());
                return project::Outcome{};
            });
        }
    }
}

void Runner::tick(Clock::time_point now)
{
    // Hubs bound in an open project are connected when they turn up.
    std::string wanted;
    if (m_needs.devices.alsoWanted)
    {
        for (const std::string& key : m_needs.devices.alsoWanted())
            wanted += key + ";";
    }
    if (wanted != m_wantedSignature)
    {
        m_wantedSignature = wanted;
        m_needs.devices.reconnectSoon();
    }
    syncHubNames();
    watchRuns(now);
    std::erase_if(m_rootOwner, [&](const auto& entry) {
        return std::ranges::none_of(m_needs.devices.sessions(), [&](const std::unique_ptr<Session>& s) {
            return s->number() == entry.first;
        });
    });
}

} // namespace b2op::run
