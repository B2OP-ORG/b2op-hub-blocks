#include "remote/Sessions.h"

#include "base/JsValue.h"
#include "remote/Edit.h"
#include "device/DeviceManager.h"
#include "device/RemoteSender.h"
#include "device/Session.h"
#include "i18n/Translations.h"
#include "project/Workbench.h"
#include "run/Runner.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace b2op::remote
{

using device::RemoteType;
using i18n::tr;

namespace
{

const DeviceRemote kIdle;

/// typeof in JavaScript: numbers are numbers, whole or not.
bool sameKind(const Json& a, const Json& b)
{
    return (a.is_number() && b.is_number()) || (a.is_boolean() && b.is_boolean()) || (a.is_string() && b.is_string());
}

RemoteType protocolType(ValueType type)
{
    return static_cast<RemoteType>(static_cast<int>(type));
}

} // namespace

struct Sessions::Runtime
{
    /// Live controls by name.
    std::map<std::string, Symbol> controls;
    /// Where the controls go when nobody holds them (restValues()).
    std::vector<std::pair<std::string, Json>> rest;
    /// Bumped by every start and end: a slow start that was overtaken drops its result.
    unsigned generation = 0;
    /// The before-run hook already set up (or skipped) this run.
    bool prepared = false;
    /// What the last tick saw.
    bool running = false;
    bool reloading = false;
    unsigned starts = 0; // Session::programStarts()
    int number = 0;
};

const ProgramMessage* messageByName(const DeviceRemote& remote, std::string_view name)
{
    for (const auto& [id, message] : remote.messages)
        if (message.name == name)
            return &message;
    return nullptr;
}

Json jsonOf(const device::RemoteValue& value)
{
    return std::visit(
        [](const auto& v) -> Json {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, float>)
                return base::jsonNumber(static_cast<double>(v));
            else
                return Json(v);
        },
        value);
}

device::RemoteValue remoteValueOf(const Json& value, RemoteType type)
{
    switch (type)
    {
    case RemoteType::Int: {
        const double n = numberOf(value, 0);
        return static_cast<std::int32_t>(std::clamp(std::floor(n + 0.5), -2147483648.0, 2147483647.0));
    }
    case RemoteType::Float:
        return static_cast<float>(numberOf(value, 0));
    case RemoteType::Bool:
        return value.is_boolean() ? value.get<bool>() : numberOf(value, 0) != 0;
    case RemoteType::Text:
        return value.is_string() ? value.get<std::string>() : value.is_number() ? base::jsNumberToString(value.get<double>()) : std::string();
    }
    return std::int32_t{0};
}

Sessions::Sessions(Needs needs) : m_needs(std::move(needs))
{
    m_needs.runner.beforeRun = [self = m_self](const std::string& key, const run::RunTarget& target, std::function<void(base::Result<>)> done) {
        if (*self)
            (*self)->beforeRun(key, target, std::move(done));
        else
            done({});
    };
}

Sessions::~Sessions()
{
    *m_self = nullptr;
    m_needs.runner.beforeRun = nullptr;
    for (const auto& session : m_needs.devices.sessions())
        session->onRemote = nullptr;
}

Sessions::Runtime& Sessions::runtime(const std::string& key)
{
    std::unique_ptr<Runtime>& r = m_runtimes[key];
    if (!r)
        r = std::make_unique<Runtime>();
    return *r;
}

const DeviceRemote& Sessions::of(const std::string& key) const
{
    const auto it = m_devices.find(key);
    return it == m_devices.end() ? kIdle : it->second;
}

std::vector<std::string> Sessions::liveOn(int project, const std::string& file) const
{
    std::vector<std::string> keys;
    for (const auto& session : m_needs.devices.sessions())
    {
        const DeviceRemote& d = of(session->key());
        if (d.phase != Phase::Idle && d.project == project && std::ranges::find(d.layouts, file) != d.layouts.end())
            keys.push_back(session->key());
    }
    return keys;
}

void Sessions::note(const std::string& key, const std::string& reason, bool error)
{
    m_needs.devices.console().note(tr("remote.session.log", {{"reason", reason}}), key, error);
}

int Sessions::projectFor(const std::string& key, const std::optional<run::RunTarget>& target) const
{
    if (target && target->project > 0)
        return target->project;
    if (const std::optional<run::RunTarget> last = m_needs.runner.lastRun(key); last && last->project > 0)
        return last->project;
    // A project that binds this hub.
    if (const device::Session* session = m_needs.devices.find(key))
        for (const auto& open : m_needs.bench.projects())
            if (!session->hello().chipId.empty() && open->project().binding(session->hello().chipId))
                return open->id();
    return m_needs.activeProject ? m_needs.activeProject() : 0;
}

std::vector<device::RemoteEntry> Sessions::entries(const std::string& key) const
{
    std::vector<device::RemoteEntry> out;
    const auto r = m_runtimes.find(key);
    if (r == m_runtimes.end())
        return out;
    const DeviceRemote& d = of(key);
    for (const auto& [name, s] : r->second->controls)
    {
        const auto v = d.values.find(name);
        const RemoteType type = protocolType(s.type);
        out.push_back({static_cast<std::uint8_t>(s.id), v == d.values.end() ? device::remoteDefault(type) : remoteValueOf(v->second, type)});
    }
    return out;
}

// ── Start ────────────────────────────────────────────────────────────────────────────────────

void Sessions::beforeRun(const std::string& key, const run::RunTarget& target, std::function<void(base::Result<>)> done)
{
    runtime(key).prepared = false;
    define(key, target, [self = m_self, key, done = std::move(done)](base::Result<bool> defined) {
        if (*self)
            (*self)->runtime(key).prepared = true;
        if (!defined)
            done(base::fail(defined.error()));
        else
            done({});
    });
}

void Sessions::define(const std::string& key, const std::optional<run::RunTarget>& target, std::function<void(base::Result<bool>)> done)
{
    device::Session* session = m_needs.devices.find(key);
    const int project = projectFor(key, target);
    const project::OpenProject* open = m_needs.bench.find(project);
    // The layouts that apply to the file the hub runs.
    std::vector<std::pair<std::string, Layout>> layouts;
    if (open)
    {
        const std::string entry = target && target->project == project && !target->entry.empty() ? target->entry : m_needs.runner.entryFor(project, key);
        for (const project::ProjectFile& f : open->project().files)
        {
            if (f.binary || !isRemoteFile(f.path))
                continue;
            base::Result<Layout> l = parseLayout(f.content);
            if (l && layoutAppliesTo(*l, entry))
                layouts.emplace_back(f.path, std::move(*l));
        }
    }
    if (!session || layouts.empty())
    {
        toIdle(key);
        done(false);
        return;
    }
    if (!session->has(device::Part::Remote))
    {
        toIdle(key);
        note(key, tr("remote.session.needsFirmware"));
        done(false);
        return;
    }
    std::vector<Symbol> syms;
    std::map<std::string, Json> values;
    std::vector<std::string> files;
    std::vector<std::pair<std::string, Json>> rest;
    for (const auto& [file, layout] : layouts)
    {
        files.push_back(file);
        for (const Widget& w : layout.widgets)
        {
            for (auto& r : restValues(w))
                rest.push_back(std::move(r));
            for (const Symbol& s : widgetSymbols(w, file))
            {
                syms.push_back(s);
                if (s.role == "control")
                    values[s.name] = initialValue(s, &w);
            }
        }
    }
    const Conflicts conflicts = symbolConflicts(syms);
    if (!conflicts.names.empty() || !conflicts.ids.empty())
    {
        toIdle(key);
        done(base::fail("remote.session.conflict", "remote controller: names or ids used twice"));
        return;
    }
    // A reload: controls that are still there with the same kind of value keep it.
    if (m_needs.runner.isReloading(key))
    {
        const DeviceRemote& before = of(key);
        for (auto& [name, value] : values)
            if (const auto old = before.values.find(name); old != before.values.end() && sameKind(old->second, value))
                value = old->second;
    }
    Runtime& r = runtime(key);
    const unsigned generation = ++r.generation;
    session->remoteSender().stop();
    r.controls.clear();
    r.rest = std::move(rest);
    std::vector<device::RemoteDefinition> definitions;
    for (const Symbol& s : syms)
        if (s.role == "control")
        {
            r.controls[s.name] = s;
            definitions.push_back({static_cast<std::uint8_t>(s.id), protocolType(s.type), s.name});
        }
    DeviceRemote& d = m_devices[key];
    d.phase = Phase::Starting;
    d.values = std::move(values);
    d.project = project;
    d.layouts = std::move(files);
    ++m_revision;
    const std::vector<device::RemoteEntry> start = entries(key);
    session->run<void>(
        [definitions, start](device::HubClient& client, const std::stop_token&) -> base::Result<> {
            if (base::Result<> cleared = client.remoteClear(); !cleared)
                return cleared;
            if (definitions.empty())
                return {};
            if (base::Result<> defined = client.remoteDefine(definitions); !defined)
                return defined;
            return client.remoteSet(start);
        },
        [self = m_self, key, generation, done = std::move(done)](base::Result<> result) {
            Sessions* me = *self;
            if (!me)
                return;
            Runtime& rt = me->runtime(key);
            if (!result)
            {
                if (generation == rt.generation)
                {
                    ++rt.generation;
                    me->m_devices[key].phase = Phase::Idle;
                    ++me->m_revision;
                }
                done(base::fail(result.error()));
                return;
            }
            done(generation == rt.generation);
        });
}

void Sessions::stream(const std::string& key)
{
    DeviceRemote& d = m_devices[key];
    if (d.phase != Phase::Starting)
        return;
    d.phase = Phase::Running;
    ++m_revision;
    if (device::Session* session = m_needs.devices.find(key))
        session->remoteSender().start(entries(key));
}

void Sessions::attachLate(const std::string& key)
{
    define(key, std::nullopt, [self = m_self, key](base::Result<bool> defined) {
        Sessions* me = *self;
        if (!me)
            return;
        if (!defined)
        {
            me->note(key, tr(defined.error()), true);
            return;
        }
        const device::Session* session = me->m_needs.devices.find(key);
        if (*defined && session && session->isRunning())
            me->stream(key);
    });
}

// ── End ──────────────────────────────────────────────────────────────────────────────────────

void Sessions::toIdle(const std::string& key)
{
    if (of(key).phase == Phase::Idle)
        return;
    ++runtime(key).generation;
    if (device::Session* session = m_needs.devices.find(key))
        session->remoteSender().stop();
    m_devices[key].phase = Phase::Idle;
    ++m_revision;
}

void Sessions::ended(const std::string& key, const char* reason)
{
    device::Session* session = m_needs.devices.find(key);
    const bool reloading = session && m_needs.runner.isReloading(key);
    // A reload whose new start is already on its way (it clears first): leave it alone.
    if (reloading && of(key).phase == Phase::Starting)
        return;
    ++runtime(key).generation;
    if (of(key).phase == Phase::Idle)
        return;
    if (session)
    {
        session->remoteSender().stop();
        if (session->has(device::Part::Remote))
            session->run<void>([](device::HubClient& client, const std::stop_token&) { return client.remoteClear(); });
    }
    ++m_revision;
    // A reload waits for the start again, with its values.
    if (reloading)
    {
        m_devices[key].phase = Phase::Starting;
        return;
    }
    m_devices[key].phase = Phase::Idle;
    note(key, tr(std::string("remote.session.") + reason));
}

void Sessions::gone(const std::string& key)
{
    ended(key, "disconnected");
    m_devices.erase(key);
    m_runtimes.erase(key);
    ++m_revision;
}

// ── Following the hubs ───────────────────────────────────────────────────────────────────────

void Sessions::tick()
{
    std::set<std::string> present;
    for (const auto& session : m_needs.devices.sessions())
    {
        const std::string key = session->key();
        present.insert(key);
        Runtime& r = runtime(key);
        if (r.number != session->number())
        {
            // A new connection: what the hub reports comes here.
            r.number = session->number();
            r.running = false;
            r.starts = session->programStarts();
            r.reloading = false;
            session->onRemote = [self = m_self, key](const device::RemoteEvent& event) {
                if (*self)
                    (*self)->apply(key, event);
            };
        }
        const bool running = session->isRunning();
        if (running != r.running)
        {
            r.running = running;
            if (!running)
            {
                r.prepared = false;
                ended(key, "programEnded");
            }
            else
            {
                const bool wasPrepared = r.prepared;
                r.prepared = false;
                const Phase phase = of(key).phase;
                if (phase == Phase::Starting)
                    stream(key);
                else if (phase == Phase::Idle && !wasPrepared)
                    attachLate(key);
            }
        }
        else if (!running && r.starts != session->programStarts())
        {
            // A program so short that it started and ended since the last look.
            r.prepared = false;
            ended(key, "programEnded");
        }
        r.starts = session->programStarts();
        // A reload that did not start the program again: now it is over.
        const bool reloading = m_needs.runner.isReloading(key);
        if (r.reloading && !reloading && of(key).phase != Phase::Idle && !running)
            ended(key, "programEnded");
        r.reloading = reloading;
    }
    std::vector<std::string> lost;
    for (const auto& [key, r] : m_runtimes)
        if (!present.contains(key))
            lost.push_back(key);
    for (const std::string& key : lost)
        gone(key);
}

void Sessions::apply(const std::string& key, const device::RemoteEvent& event)
{
    DeviceRemote& d = m_devices[key];
    ++m_revision;
    if (const auto* defined = std::get_if<device::RemoteDefined>(&event))
    {
        for (const device::RemoteDefinition& def : defined->definitions)
            d.messages[def.id] = {def.name, def.type, jsonOf(device::remoteDefault(def.type))};
    }
    else if (const auto* changed = std::get_if<device::RemoteChanged>(&event))
    {
        const Runtime& r = runtime(key);
        for (const device::RemoteEntry& entry : changed->values)
        {
            // The program set a control: it takes the value, which the repetitions keep.
            const auto control = d.phase == Phase::Idle ? r.controls.end()
                                                        : std::ranges::find_if(r.controls, [&](const auto& c) { return c.second.id == entry.id; });
            if (control != r.controls.end())
            {
                d.values[control->first] = jsonOf(entry.value);
                if (device::Session* session = m_needs.devices.find(key); session && d.phase == Phase::Running)
                    session->remoteSender().remember(entry);
            }
            else if (const auto m = d.messages.find(entry.id); m != d.messages.end())
                m->second.value = jsonOf(entry.value);
        }
    }
    else if (const auto* cleared = std::get_if<device::RemoteCleared>(&event))
    {
        if (cleared->ids.empty())
            d.messages.clear();
        for (const std::uint8_t id : cleared->ids)
            d.messages.erase(id);
    }
}

// ── Values ───────────────────────────────────────────────────────────────────────────────────

void Sessions::setControl(const std::string& key, const std::string& name, Json value, bool merge)
{
    const auto it = m_devices.find(key);
    if (it == m_devices.end() || it->second.phase == Phase::Idle)
        return;
    DeviceRemote& d = it->second;
    if (const auto old = d.values.find(name); old != d.values.end() && old->second == value)
        return;
    d.values[name] = value;
    ++m_revision;
    // While starting, the start values go out with the definitions or right after.
    if (d.phase != Phase::Running)
        return;
    const Runtime& r = runtime(key);
    const auto control = r.controls.find(name);
    device::Session* session = m_needs.devices.find(key);
    if (control == r.controls.end() || !session)
        return;
    const RemoteType type = protocolType(control->second.type);
    session->remoteSender().change({static_cast<std::uint8_t>(control->second.id), remoteValueOf(value, type)}, merge);
}

std::optional<Json> Sessions::liveControls(const std::string& key) const
{
    const DeviceRemote& d = of(key);
    const auto r = m_runtimes.find(key);
    if (d.phase == Phase::Idle || r == m_runtimes.end())
        return std::nullopt;
    Json out = Json::array();
    for (const auto& [name, s] : r->second->controls)
    {
        const RemoteType type = protocolType(s.type);
        const auto v = d.values.find(name);
        out.push_back({{"id", s.id}, {"name", name}, {"type", static_cast<int>(type)},
                       {"value", v == d.values.end() ? jsonOf(device::remoteDefault(type)) : v->second}});
    }
    return out;
}

void Sessions::programEvent(const std::string& key, const Json& event)
{
    const std::string op = event.value("op", "");
    const auto valueOf = [](const Json& v) -> device::RemoteValue {
        if (v.is_boolean())
            return v.get<bool>();
        if (v.is_number_integer())
            return static_cast<std::int32_t>(v.get<std::int64_t>());
        if (v.is_number())
            return static_cast<float>(v.get<double>());
        return v.is_string() ? v.get<std::string>() : std::string();
    };
    if (op == "define" && event.contains("defs"))
    {
        device::RemoteDefined defined;
        for (const Json& d : event["defs"])
            defined.definitions.push_back(
                {static_cast<std::uint8_t>(d.value("id", 0)), static_cast<RemoteType>(d.value("type", 0)), d.value("name", "")});
        apply(key, defined);
    }
    else if (op == "set" && event.contains("values"))
    {
        device::RemoteChanged changed;
        for (const Json& v : event["values"])
            changed.values.push_back({static_cast<std::uint8_t>(v.value("id", 0)), valueOf(v.contains("value") ? v["value"] : Json())});
        apply(key, changed);
    }
    else if (op == "clear")
    {
        device::RemoteCleared cleared;
        for (const Json& id : event.value("ids", Json::array()))
            if (id.is_number_integer())
                cleared.ids.push_back(static_cast<std::uint8_t>(id.get<int>()));
        apply(key, cleared);
    }
}

void Sessions::releaseAll()
{
    std::vector<std::string> keys;
    for (const auto& [key, d] : m_devices)
        if (d.phase != Phase::Idle)
            keys.push_back(key);
    for (const std::string& key : keys)
    {
        const auto r = m_runtimes.find(key);
        if (r == m_runtimes.end())
            continue;
        for (const auto& [name, value] : r->second->rest)
            setControl(key, name, value);
    }
}

} // namespace b2op::remote
