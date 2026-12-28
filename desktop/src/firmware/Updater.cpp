#include "firmware/Updater.h"

#include "base/Process.h"
#include "base/Strings.h"
#include "device/DeviceManager.h"
#include "firmware/ErrorKeys.h"
#include "i18n/Translations.h"

#include <fmt/format.h>

namespace b2op::firmware
{

using i18n::tr;
namespace fs = std::filesystem;

namespace
{

std::string joined(const std::vector<std::string>& words)
{
    std::string out;
    for (const std::string& w : words)
        out += (out.empty() ? "" : " ") + (w.find(' ') != std::string::npos ? "\"" + w + "\"" : w);
    return out;
}

} // namespace

Updater::Updater(Needs needs) : m_needs(std::move(needs)) {}

Updater::~Updater()
{
    *m_self = nullptr;
    m_worker.request_stop();
}

std::optional<double> Updater::fraction() const
{
    const std::lock_guard lock(m_shared->mutex);
    return m_shared->fraction;
}

std::vector<std::string> Updater::log() const
{
    const std::lock_guard lock(m_shared->mutex);
    return m_shared->log;
}

void Updater::note(std::string line)
{
    const std::lock_guard lock(m_shared->mutex);
    m_shared->log.push_back(std::move(line));
}

void Updater::failWith(base::Error error)
{
    if (!running())
        return;
    note(tr(error) + (error.detail.empty() ? "" : " (" + error.detail + ")"));
    m_error = std::move(error);
    m_phase = Phase::Failed;
    m_worker.request_stop();
}

void Updater::start(Job job)
{
    if (running())
        return;
    if (m_worker.joinable())
    {
        m_worker.request_stop();
        m_worker.join();
    }
    m_job = std::move(job);
    m_error.reset();
    m_verified = false;
    m_newVersion.clear();
    m_deadline.reset();
    m_connecting = false;
    m_shared = std::make_shared<Shared>();
    note(fmt::format("{} {} → {}", m_job.entry.board, m_job.entry.revision, m_job.version));
    // esptool needs the port: the hub on it lets go first.
    m_phase = Phase::Freeing;
    for (const auto& session : m_needs.devices.sessions())
        if (session->key() == m_job.hubKey || session->linkName() == m_job.port)
        {
            note(tr("desktop.firmware.log.freeing", {{"device", m_needs.devices.label(session->key())}}));
            m_needs.devices.disconnect(session->key());
        }
    tick();
}

void Updater::cancel()
{
    if (!running())
        return;
    note(tr("desktop.firmware.log.cancelled"));
    m_phase = Phase::Cancelled;
    m_worker.request_stop();
}

void Updater::startWork()
{
    m_phase = Phase::Downloading;
    auto find = m_needs.findEsptool ? m_needs.findEsptool() : nullptr;
    const Job job = m_job;
    Store& store = m_needs.store;
    base::MainQueue& queue = m_needs.queue;
    const std::shared_ptr<Shared> shared = m_shared;
    std::weak_ptr<Updater*> weak = m_self;
    if (m_worker.joinable())
    {
        m_worker.request_stop();
        m_worker.join();
    }
    m_worker = std::jthread([find, job, &store, &queue, shared, weak](std::stop_token stop) {
        const auto log = [&](std::string line) {
            const std::lock_guard lock(shared->mutex);
            shared->log.push_back(std::move(line));
        };
        const auto setFraction = [&](std::optional<double> f) {
            const std::lock_guard lock(shared->mutex);
            shared->fraction = f;
        };
        // To the main thread, if this run still counts.
        const auto main = [&](std::function<void(Updater&)> what) {
            queue.post([weak, stop, what = std::move(what)] {
                if (const auto s = weak.lock(); s && *s && !stop.stop_requested())
                    what(**s);
            });
        };
        const auto fail = [&](base::Error error) { main([error = std::move(error)](Updater& u) { u.failWith(error); }); };

        // The files.
        base::Result<LocalFirmware> firmware =
            job.folder ? Store::fromFolder(*job.folder)
                       : store.fetch(job.entry, job.version, stop, [&](std::uint64_t done, std::optional<std::uint64_t> total) {
                             setFraction(total && *total > 0 ? std::optional(static_cast<double>(done) / static_cast<double>(*total)) : std::nullopt);
                         });
        if (stop.stop_requested())
            return;
        if (!firmware)
            return fail(firmware.error());
        log(tr(firmware->verified ? "desktop.firmware.log.verified" : "desktop.firmware.log.notVerified",
               {{"count", firmware->files.size()}, {"chip", firmware->manifest.chipFamily}}));
        const bool verified = firmware->verified;
        main([verified](Updater& u) {
            u.m_verified = verified;
            u.m_phase = Phase::Checking;
        });

        // esptool, and what the chip is.
        base::Result<Esptool> tool = find ? find(stop) : base::fail("desktop.errors.toolNotFound", "esptool", {{"tool", "esptool"}});
        if (stop.stop_requested())
            return;
        if (!tool)
            return fail(tool.error());
        log(fmt::format("esptool {} ({})", tool->version.toString(), base::pathToUtf8(tool->program)));
        setFraction(std::nullopt);
        base::ProcessOptions probe;
        probe.program = tool->program;
        probe.arguments = chipIdArguments(*tool, job.port, job.baud);
        log("esptool " + joined(probe.arguments));
        base::Result<base::ProcessOutput> asked = base::runProcess(probe, std::chrono::seconds(60), {}, stop);
        if (stop.stop_requested())
            return;
        if (!asked)
            return fail(asked.error());
        for (const std::string_view line : base::splitLines(asked->output + asked->error))
            if (!base::trim(line).empty())
                log(std::string(base::trim(line)));
        const std::optional<std::string> chip = chipIn(asked->output + asked->error);
        if (asked->exitCode != 0 || !chip)
            return fail(base::Error{errors::kNoChip, std::string(base::trim(asked->error.empty() ? asked->output : asked->error)), {{"port", job.port}}});
        if (!sameChip(*chip, firmware->manifest.chipFamily))
            return fail(base::Error{errors::kWrongChip, *chip, {{"found", *chip}, {"expected", firmware->manifest.chipFamily}}});

        // Writing.
        main([](Updater& u) { u.m_phase = Phase::Writing; });
        FlashOptions options{.chip = chipArgument(firmware->manifest.chipFamily), .port = job.port, .baud = job.baud, .eraseAll = job.eraseAll, .parts = {}};
        std::vector<std::pair<std::uint32_t, std::uint64_t>> sizes;
        for (std::size_t i = 0; i < firmware->files.size(); ++i)
        {
            options.parts.emplace_back(firmware->manifest.parts[i].offset, firmware->files[i]);
            std::error_code ec;
            sizes.emplace_back(firmware->manifest.parts[i].offset, fs::file_size(firmware->files[i], ec));
        }
        base::ProcessOptions write;
        write.program = tool->program;
        write.arguments = writeArguments(*tool, options);
        log("esptool " + joined(write.arguments));
        base::Result<base::Process> process = base::Process::start(write);
        if (!process)
            return fail(process.error());
        FlashProgress progress(sizes);
        setFraction(0.0);
        while (true)
        {
            if (stop.stop_requested())
            {
                process->kill();
                return;
            }
            process->waitForData(base::Process::Stream::Output, std::chrono::milliseconds(100));
            progress.feed(process->take(base::Process::Stream::Output));
            progress.feed(process->take(base::Process::Stream::Error));
            for (std::string& line : progress.takeLines())
                log(std::move(line));
            setFraction(progress.fraction());
            if (process->exitCode() && process->atEnd(base::Process::Stream::Output) && process->atEnd(base::Process::Stream::Error))
                break;
        }
        progress.feed("\n");
        for (std::string& line : progress.takeLines())
            log(std::move(line));
        // The exit code alone decides.
        if (*process->exitCode() != 0)
        {
            const std::string why = progress.error().empty() ? "esptool " + std::to_string(*process->exitCode()) : progress.error();
            return fail(base::Error{errors::kFlashFailed, why, {{"error", why}}});
        }
        setFraction(1.0);
        main([](Updater& u) {
            u.note(tr("desktop.firmware.log.written"));
            u.m_phase = Phase::Restarting;
            u.m_deadline = Clock::now() + u.m_job.returnTime;
        });
    });
}

void Updater::reconnect()
{
    for (const device::DeviceManager::Found& found : m_needs.devices.found())
    {
        if (found.address != m_job.port)
            continue;
        m_connecting = true;
        m_phase = Phase::Reconnecting;
        m_needs.devices.connect(found, [self = m_self](base::Result<std::string> key) {
            Updater* u = *self;
            if (!u || u->m_phase != Phase::Reconnecting)
                return;
            u->m_connecting = false;
            if (!key)
            {
                // Still starting: tried again until the deadline.
                u->note(tr(key.error()));
                u->m_phase = Phase::Restarting;
                return;
            }
            const device::Session* s = u->m_needs.devices.find(*key);
            u->m_newVersion = s ? s->hello().firmware : std::string();
            u->note(tr("desktop.firmware.log.back", {{"version", u->m_newVersion}}));
            if (parseSemver(u->m_newVersion) != parseSemver(u->m_job.version))
            {
                u->failWith(base::Error{errors::kOldVersion, u->m_newVersion, {{"found", u->m_newVersion}, {"expected", u->m_job.version}}});
                return;
            }
            u->m_phase = Phase::Done;
        });
        return;
    }
}

void Updater::tick(Clock::time_point now)
{
    switch (m_phase)
    {
    case Phase::Freeing: {
        const bool busy = std::ranges::any_of(m_needs.devices.sessions(), [&](const auto& s) { return s->key() == m_job.hubKey || s->linkName() == m_job.port; });
        if (!busy)
            startWork();
        break;
    }
    case Phase::Restarting:
        if (m_deadline && now >= *m_deadline)
        {
            failWith(base::Error{errors::kNotBack, m_job.port, {}});
            break;
        }
        if (!m_connecting)
            reconnect();
        break;
    case Phase::Reconnecting:
        if (m_deadline && now >= *m_deadline + std::chrono::seconds(15))
            failWith(base::Error{errors::kNotBack, m_job.port, {}});
        break;
    default:
        break;
    }
}

} // namespace b2op::firmware
