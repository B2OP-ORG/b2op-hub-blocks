#include "live/LiveRuns.h"

#include "base/Log.h"
#include "base/Strings.h"
#include "device/DeviceManager.h"
#include "i18n/Translations.h"
#include "live/Mirror.h"
#include "project/Workbench.h"

#include <algorithm>
#include <thread>

namespace b2op::live
{

using base::Json;
using i18n::tr;
using device::Session;

const char* const kHubSessionSetup =
    "import hub, lpf2, time, machine; _lo = {}; "
    "_lv = lambda v: v if v is None or isinstance(v, (bool, int, float, str, bytes, tuple, list, dict)) "
    "else (bytes(v) if isinstance(v, bytearray) else (_lo.update({id(v): v}) or ('__obj__', id(v), type(v).__name__)))";

struct LiveRuns::Run
{
    int id = 0;
    std::string key;
    int sessionNumber = 0;
    int project = 0;
    std::string entry;
    std::string path;
    std::unique_ptr<LiveProcess> process;
    std::shared_ptr<const void> watch;
    /// The hub's session runs and is ours to end.
    bool began = false;
    /// The hub reported its start (PROG_START with our name).
    bool started = false;
    /// START went to Python.
    bool programSent = false;
    bool stateSeen = false;
    Clock::time_point stateBy{};
    /// The program ended by itself (DONE).
    bool done = false;
    /// Ending: the program was asked to stop, or its session is over. A new run may start.
    bool ending = false;
    bool finishing = false;
    std::optional<Clock::time_point> killAt;
    unsigned remoteRevision = ~0u;
    Clock::time_point remoteSent{};
    bool remoteLive = false;
};

LiveRuns::LiveRuns(Needs needs) : m_needs(std::move(needs)) {}

LiveRuns::~LiveRuns()
{
    *m_self = nullptr;
    for (auto& run : m_runs)
    {
        if (Session* s = m_needs.devices.find(run->key))
            s->onNews = nullptr;
        if (run->process)
            run->process->kill();
    }
    for (std::jthread& t : m_lookups)
        t.request_stop();
}

LiveRuns::Run* LiveRuns::find(const std::string& key, int id) const
{
    for (const auto& run : m_runs)
        if (run->key == key && !run->finishing && (id != 0 ? run->id == id : !run->ending))
            return run.get();
    return nullptr;
}

std::size_t LiveRuns::processCount() const
{
    return static_cast<std::size_t>(std::ranges::count_if(m_runs, [](const auto& r) { return r->process && !r->process->hasExited(); }));
}

bool LiveRuns::isLive(const std::string& key) const
{
    return find(key, 0) != nullptr;
}

void LiveRuns::fail(const std::string& key, const std::string& text)
{
    m_needs.devices.console().note(tr("live.failed", {{"error", text}}), key, true);
}

// ── Start ────────────────────────────────────────────────────────────────────────────────────

void LiveRuns::start(const std::string& key, int project, const std::string& entry, const std::string& path, std::function<void(bool)> started)
{
    const auto refuse = [&](const std::string& title, const std::string& body) {
        if (m_needs.message)
            m_needs.message(title, body);
        if (started)
            started(false);
    };
    Session* session = m_needs.devices.find(key);
    if (!session)
    {
        if (started)
            started(false);
        return;
    }
    if (!session->has(device::Part::LiveRun))
    {
        refuse(tr("live.noFirmwareTitle"), tr("live.noFirmwareBody", {{"device", m_needs.devices.label(key)}}));
        return;
    }
    if (isLive(key))
    {
        m_needs.devices.console().note(tr("runs.log.alreadyRunning"), key);
        if (started)
            started(false);
        return;
    }
    // Python reads the files from the folder.
    if (!m_needs.bench.saveAllNow())
    {
        fail(key, tr("desktop.live.saveFailed"));
        if (started)
            started(false);
        return;
    }
    m_lastUse[key] = Clock::now();
    if (m_python)
    {
        begin(key, project, entry, path, *m_python, std::move(started));
        return;
    }
    lookUpPython([this, key, project, entry, path, started](base::Result<std::filesystem::path> found) {
        if (!found)
        {
            if (m_needs.message)
                m_needs.message(tr("desktop.live.noPythonTitle"), tr("desktop.live.noPythonBody", {{"error", tr(found.error())}}));
            if (started)
                started(false);
            return;
        }
        begin(key, project, entry, path, *found, started);
    });
}

void LiveRuns::lookUpPython(std::function<void(base::Result<std::filesystem::path>)> then)
{
    // Asking a program for its version takes a moment: not on the main thread.
    auto find = m_needs.findPython ? m_needs.findPython() : nullptr;
    m_lookingUp = true;
    m_lookups.emplace_back([find, self = m_self, q = &m_needs.queue, then = std::move(then)](std::stop_token stop) {
        base::Result<std::filesystem::path> found = find ? find(stop) : base::fail("desktop.errors.toolNotFound", "python", {{"tool", "python3"}});
        if (stop.stop_requested())
            return;
        q->post([self, found = std::move(found), then] {
            LiveRuns* me = *self;
            if (!me)
                return;
            me->m_lookingUp = false;
            if (found)
                me->m_python = *found;
            then(found);
        });
    });
}

LiveProcess::Events LiveRuns::runEvents(const std::string& key, int id)
{
    LiveProcess::Events events;
    events.ready = [this, key, id] {
        if (Run* r = find(key, id))
            maybeStart(*r, Clock::now());
    };
    events.call = [this, key, id](const LiveProcess::Call& c) {
        if (Run* r = find(key, id))
            call(*r, c);
    };
    events.done = [this, key, id](bool ok, const std::string& error) {
        if (Run* r = find(key, id))
            programDone(*r, ok, error);
    };
    events.output = [this, key](bool error, const std::string& text) {
        m_needs.devices.console().append(error ? device::ConsoleKind::Error : device::ConsoleKind::Output, text, key);
    };
    events.exited = [this, key, id](std::optional<int> code) {
        Run* r = find(key, id);
        if (!r)
            return;
        if (!r->done && r->began)
        {
            const std::string text = tr("desktop.live.pythonEnded", {{"code", code.value_or(-1)}});
            fail(key, text);
            endSession(*r, false, text);
        }
        finish(*r);
    };
    return events;
}

void LiveRuns::begin(const std::string& key, int project, const std::string& entry, const std::string& path, const std::filesystem::path& python,
                     std::function<void(bool)> started)
{
    Session* session = m_needs.devices.find(key);
    const project::OpenProject* open = m_needs.bench.find(project);
    if (!session || !open || isLive(key))
    {
        if (started)
            started(false);
        return;
    }
    auto owned = std::make_unique<Run>();
    Run& run = *owned;
    run.id = m_nextId++;
    run.key = key;
    run.sessionNumber = session->number();
    run.project = project;
    run.entry = entry;
    run.path = path;
    m_runs.push_back(std::move(owned));
    m_needs.devices.console().note(tr("desktop.live.run", {{"path", path}}), key);

    const int id = run.id;
    // A Python that waits already, or a new one.
    const auto spare = std::ranges::find_if(m_spares, [&](const Spare& s) {
        return s.key == key && s.sessionNumber == session->number() && s.process && !s.process->hasExited();
    });
    if (spare != m_spares.end())
    {
        run.process = std::move(spare->process);
        m_spares.erase(spare);
        run.process->setEvents(runEvents(key, id));
    }
    else
    {
        base::Result<std::unique_ptr<LiveProcess>> process = LiveProcess::start(python, m_needs.shims, m_needs.queue, runEvents(key, id));
        if (!process)
        {
            fail(key, tr("desktop.live.startFailed", {{"error", tr(process.error())}}));
            finish(run);
            if (started)
                started(false);
            return;
        }
        run.process = std::move(*process);
    }

    // The hub's session; right after a Stop (Reload) the hub may still be ending the last program.
    const std::string name = path;
    session->run<void>(
        [name](device::HubClient& client, const std::stop_token& stop) -> base::Result<> {
            for (int attempt = 0;; ++attempt)
            {
                base::Result<> begun = client.beginSession(name);
                if (begun || begun.error().detail != "busy" || attempt >= 10 || stop.stop_requested())
                {
                    if (!begun)
                        return begun;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            // Objects the program's devices use live on the hub, in the session's globals.
            if (base::Result<> setup = client.execute(kHubSessionSetup); !setup)
                base::log::warning("live: session setup on the hub: {}", setup.error().detail);
            return {};
        },
        [this, self = m_self, key, id, started](base::Result<> begun) {
            if (!*self)
                return;
            Run* r = find(key, id);
            if (!r)
            {
                if (started)
                    started(false);
                return;
            }
            if (!begun)
            {
                fail(key, tr(begun.error()));
                r->process->kill();
                finish(*r);
                if (started)
                    started(false);
                return;
            }
            r->began = true;
            // The hub begins no session while another runs, so every PROG_END from now on is
            // of this one (its PROG_START may have come before this answer was seen).
            r->started = true;
            Session* s = m_needs.devices.find(key);
            if (!s)
                return;
            r->watch = s->watchLive();
            r->stateBy = Clock::now() + kFirstState;
            s->onNews = [this, key, id](const device::HubNews& n) {
                if (Run* x = find(key, id))
                    news(*x, n);
            };
            maybeStart(*r, Clock::now());
            if (started)
                started(true);
        });
}

void LiveRuns::maybeStart(Run& run, Clock::time_point now)
{
    if (run.programSent || !run.began || !run.process || !run.process->isReady() || (!run.stateSeen && now < run.stateBy))
        return;
    const Session* session = m_needs.devices.find(run.key);
    const project::OpenProject* open = m_needs.bench.find(run.project);
    if (!session || !open)
        return;
    run.programSent = true;
    Json ports = Json::array();
    for (const device::PortInfo& p : session->profile().ports)
        if (p.index < 6)
            ports.push_back(Json::array({p.name, p.index}));
    std::string root = base::pathToUtf8(open->folder());
    if (!root.empty() && root.back() != '/' && root.back() != static_cast<char>(std::filesystem::path::preferred_separator))
        root += static_cast<char>(std::filesystem::path::preferred_separator);
    run.process->begin({{"root", root},
                        {"entry", run.entry},
                        {"fwVersion", session->hello().firmware},
                        {"ports", std::move(ports)},
                        {"mirror", [&] {
                             Json mirror = mirrorOf(session->live(), session->profile());
                             if (m_needs.remote.controls)
                                 if (std::optional<Json> c = m_needs.remote.controls(run.key))
                                 {
                                     mirror["remote"] = remoteControls(run.key);
                                     run.remoteLive = true;
                                 }
                             return mirror;
                         }()}});
    run.remoteSent = Clock::now();
    run.remoteRevision = m_needs.remote.revision ? m_needs.remote.revision() : 0;
}

// ── While it runs ────────────────────────────────────────────────────────────────────────────

void LiveRuns::call(Run& run, const LiveProcess::Call& c)
{
    Session* session = m_needs.devices.find(run.key);
    const std::uint32_t number = c.number;
    const std::string key = run.key;
    const int id = run.id;
    const auto answer = [this, self = m_self, key, id, number, op = c.op](base::Result<std::string> result) {
        if (!*self)
            return;
        Run* r = find(key, id);
        if (!r || !r->process)
            return;
        if (!result)
            r->process->reply(number, {{"ok", false}, {"error", result.error().detail.empty() ? tr(result.error()) : result.error().detail}});
        else if (op == "cmd")
            r->process->reply(number, {{"ok", true}}, *result);
        else
            r->process->reply(number, {{"ok", true}, {"value", *result}});
    };
    if (!session)
    {
        answer(base::fail("runs.notConnected", "the hub is gone"));
        return;
    }
    if (c.op == "cmd")
    {
        session->run<std::string>(
            [bytes = c.raw](device::HubClient& client, const std::stop_token&) -> base::Result<std::string> {
                const auto* data = reinterpret_cast<const std::uint8_t*>(bytes.data());
                base::Result<device::Bytes> reply = client.command(device::ByteView(data, bytes.size()));
                if (!reply)
                    return base::fail(reply.error());
                return std::string(reinterpret_cast<const char*>(reply->data()), reply->size());
            },
            answer);
    }
    else if (c.op == "exec")
    {
        session->run<std::string>(
            [code = c.arg.is_string() ? c.arg.get<std::string>() : std::string()](device::HubClient& client, const std::stop_token& stop)
                -> base::Result<std::string> {
                if (base::Result<> done = client.execute(code, stop); !done)
                    return base::fail(done.error());
                return std::string();
            },
            answer);
    }
    else if (c.op == "eval")
    {
        session->run<std::string>(
            [expr = c.arg.is_string() ? c.arg.get<std::string>() : std::string()](device::HubClient& client, const std::stop_token& stop) {
                return client.evaluate(expr, stop);
            },
            answer);
    }
    else if (c.op == "remote")
    {
        // The controller applies it before the answer: the program sees its own change at once.
        if (m_needs.remote.apply)
            m_needs.remote.apply(key, c.arg);
        pushRemote(run, Clock::now());
        answer(std::string());
    }
    else
        answer(base::fail("desktop.live.unknownCall", c.op, {{"op", c.op}}));
}

void LiveRuns::news(Run& run, const device::HubNews& n)
{
    Json net = Json::array();
    for (const device::HubEvent& event : n.events)
    {
        if (const auto* started = std::get_if<device::ProgramStarted>(&event); started && started->path == run.path)
            run.started = true;
        else if (std::holds_alternative<device::ProgramEnded>(event) && run.started && run.began)
        {
            // The hub ended the session: Stop, its button, hub.exit() there.
            run.began = false;
            run.ending = true;
            if (run.process && !run.done)
            {
                run.process->stop();
                run.killAt = Clock::now() + kStopGrace;
            }
        }
        else if (const auto* message = std::get_if<device::NetEvent>(&event); message && message->received)
        {
            Json value = nullptr;
            if (message->value)
                value = std::visit([](const auto& v) { return Json(v); }, *message->value);
            net.push_back({{"name", message->name}, {"sender", message->peer}, {"value", std::move(value)}});
        }
    }
    const bool changed = !(n.live == device::LiveFrame{});
    if (changed)
        run.stateSeen = true;
    if (!run.programSent)
    {
        maybeStart(run, Clock::now());
        return;
    }
    if (!run.process)
        return;
    Json patch = changed ? mirrorPatch(n.live, m_needs.devices.find(run.key)->profile()) : Json::object();
    if (!net.empty())
        patch["net"] = std::move(net);
    run.process->patch(patch);
}

// ── End ──────────────────────────────────────────────────────────────────────────────────────

void LiveRuns::programDone(Run& run, bool ok, const std::string& error)
{
    run.done = true;
    run.ending = true;
    // The program ended: so does the session (the hub sends PROG_END).
    endSession(run, ok, error);
    // Python ends by itself right after DONE; just in case it doesn't.
    run.killAt = Clock::now() + kStopGrace;
}

void LiveRuns::endSession(Run& run, bool ok, const std::string& message)
{
    if (!run.began)
        return;
    run.began = false;
    if (Session* s = m_needs.devices.find(run.key))
        s->run<void>([ok, message](device::HubClient& client, const std::stop_token&) { return client.endSession(ok, message); }, {},
                     {Session::Lane::Urgent, Session::Activity::None});
}

void LiveRuns::stop(const std::string& key)
{
    Run* run = find(key, 0);
    if (!run)
        return;
    run->ending = true;
    if (run->process && !run->done)
    {
        run->process->stop();
        run->killAt = Clock::now() + kStopGrace;
    }
    endSession(*run, true, "");
}

void LiveRuns::input(const std::string& key, const std::string& line)
{
    if (Run* run = find(key, 0); run && run->process)
        run->process->input(line.ends_with('\n') ? line : line + "\n");
}

void LiveRuns::finish(Run& run)
{
    if (run.finishing)
        return;
    run.finishing = true;
    run.watch.reset();
    // Program messages belong to the program.
    if (m_needs.remote.apply)
        m_needs.remote.apply(run.key, {{"op", "clear"}, {"ids", Json::array()}});
    // A newer run on the same hub keeps its own hook.
    const bool newer = std::ranges::any_of(m_runs, [&](const auto& r) { return r->key == run.key && r->id != run.id && !r->finishing; });
    if (Session* s = m_needs.devices.find(run.key); s && s->number() == run.sessionNumber && !newer)
        s->onNews = nullptr;
    // Not right here: this may be called from the process's own event.
    m_needs.queue.post([self = m_self, id = run.id] {
        if (LiveRuns* me = *self)
            std::erase_if(me->m_runs, [id](const auto& r) { return r->id == id; });
    });
}

void LiveRuns::tick(Clock::time_point now)
{
    for (const auto& owned : m_runs)
    {
        Run& run = *owned;
        if (run.finishing)
            continue;
        const Session* s = m_needs.devices.find(run.key);
        if (!s || s->number() != run.sessionNumber)
        {
            // The hub is gone; its session ended with the link.
            run.began = false;
            run.ending = true;
            if (run.process)
                run.process->kill();
            if (!run.process || run.process->hasExited())
                finish(run);
            continue;
        }
        if (run.killAt && now >= *run.killAt && run.process)
        {
            run.killAt.reset();
            run.process->kill();
        }
        maybeStart(run, now);
        if (run.programSent && !run.ending &&
            ((m_needs.remote.revision && m_needs.remote.revision() != run.remoteRevision) || (run.remoteLive && now - run.remoteSent >= kRemoteRefresh)))
            pushRemote(run, now);
    }
    tendSpares(now);
}

Json LiveRuns::remoteControls(const std::string& key) const
{
    // Like Date.now() in the web app: remote.age_ms() compares with the wall clock.
    const double at = static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
    Json out = Json::array();
    if (std::optional<Json> c = m_needs.remote.controls ? m_needs.remote.controls(key) : std::nullopt)
        for (Json control : *c)
        {
            control["at"] = at;
            out.push_back(std::move(control));
        }
    return out;
}

void LiveRuns::pushRemote(Run& run, Clock::time_point now)
{
    if (!run.programSent || !run.process)
        return;
    run.remoteRevision = m_needs.remote.revision ? m_needs.remote.revision() : 0;
    run.remoteSent = now;
    const bool live = m_needs.remote.controls && m_needs.remote.controls(run.key).has_value();
    if (!live && !run.remoteLive)
        return;
    run.remoteLive = live;
    run.process->patch({{"remote", live ? remoteControls(run.key) : Json(nullptr)}});
}

void LiveRuns::setPrepared(bool on)
{
    if (on == m_prepare)
        return;
    m_prepare = on;
    if (on)
    {
        // Preparing begins now: each hub's idle time too.
        const auto now = Clock::now();
        for (const auto& s : m_needs.devices.sessions())
            m_lastUse[s->key()] = now;
    }
}

void LiveRuns::tendSpares(Clock::time_point now)
{
    // Those that are not wanted any more, or went away.
    std::erase_if(m_spares, [&](const Spare& s) {
        const Session* session = m_needs.devices.find(s.key);
        const auto used = m_lastUse.find(s.key);
        return !m_prepare || !session || session->number() != s.sessionNumber || !s.process || s.process->hasExited() ||
               used == m_lastUse.end() || now - used->second >= kSpareIdle;
    });
    if (!m_prepare)
        return;
    if (!m_python)
    {
        if (!m_lookingUp && (!m_retryLookup || now >= *m_retryLookup))
            lookUpPython([this](base::Result<std::filesystem::path> found) {
                if (!found)
                    m_retryLookup = Clock::now() + std::chrono::minutes(1);
            });
        return;
    }
    for (const auto& session : m_needs.devices.sessions())
    {
        if (m_spares.size() >= kMaxSpares)
            break;
        const std::string& key = session->key();
        // A hub that came while preparing: its time starts now.
        if (!m_lastUse.contains(key))
            m_lastUse[key] = now;
        const auto used = m_lastUse.find(key);
        if (!session->has(device::Part::LiveRun) || isLive(key) || used == m_lastUse.end() || now - used->second >= kSpareIdle ||
            std::ranges::any_of(m_spares, [&](const Spare& s) { return s.key == key; }))
            continue;
        Spare spare;
        spare.id = m_nextId++;
        spare.key = key;
        spare.sessionNumber = session->number();
        LiveProcess::Events events;
        // One that ends before it is used is replaced at the next look.
        events.exited = [](std::optional<int>) {};
        base::Result<std::unique_ptr<LiveProcess>> process = LiveProcess::start(*m_python, m_needs.shims, m_needs.queue, std::move(events));
        if (!process)
        {
            base::log::warning("live: no spare Python: {}", process.error().detail);
            m_retryLookup = now + std::chrono::minutes(1);
            m_python.reset();
            return;
        }
        spare.process = std::move(*process);
        m_spares.push_back(std::move(spare));
    }
}

std::optional<LiveRuns::Clock::time_point> LiveRuns::nextWake() const
{
    std::optional<Clock::time_point> wake;
    const auto consider = [&](Clock::time_point t) { wake = wake ? std::min(*wake, t) : t; };
    for (const auto& run : m_runs)
    {
        if (run->killAt)
            consider(*run->killAt);
        if (run->began && !run->programSent && !run->stateSeen)
            consider(run->stateBy);
        if (run->programSent && run->remoteLive)
            consider(run->remoteSent + kRemoteRefresh);
    }
    return wake;
}

} // namespace b2op::live
