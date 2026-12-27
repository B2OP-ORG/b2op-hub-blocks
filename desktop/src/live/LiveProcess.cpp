#include "live/LiveProcess.h"

#include "base/Log.h"
#include "base/Strings.h"

#include <atomic>

namespace b2op::live
{

using base::Json;
using Stream = base::Process::Stream;

LiveProcess::LiveProcess(base::MainQueue& queue, Events events) : m_queue(queue), m_events(std::move(events)) {}

LiveProcess::~LiveProcess()
{
    *m_self = nullptr;
}

base::Result<std::unique_ptr<LiveProcess>> LiveProcess::start(const std::filesystem::path& python, const std::filesystem::path& shims,
                                                             base::MainQueue& queue, Events events)
{
    std::unique_ptr<LiveProcess> p(new LiveProcess(queue, std::move(events)));
    base::ProcessOptions options;
    options.program = python;
    // -I: no environment variables, no user packages, not the script's folder; -B: nothing
    // written next to the shims (they may be read-only); UTF-8 whatever the system's code page.
    options.arguments = {"-I", "-u", "-B", "-X", "utf8", base::pathToUtf8(shims / "_live_main.py"), std::string(base::kMessagesInArgument),
                         std::string(base::kMessagesOutArgument)};
    options.workingDirectory = shims;
    options.messages = true;
    // From the process's thread: one look on the main thread at a time.
    std::weak_ptr<LiveProcess*> self = p->m_self;
    auto queued = p->m_pumpQueued;
    base::MainQueue* q = &queue;
    options.onActivity = [self, queued, q] {
        static std::mutex mutex;
        {
            const std::lock_guard lock(mutex);
            if (*queued)
                return;
            *queued = true;
        }
        q->post([self, queued] {
            {
                const std::lock_guard lock(mutex);
                *queued = false;
            }
            if (const auto s = self.lock(); s && *s)
                (*s)->pump();
        });
    };
    base::Result<base::Process> process = base::Process::start(std::move(options));
    if (!process)
        return base::fail(std::move(process.error()));
    p->m_process = std::move(*process);
    // What came before onActivity was set.
    queue.post([self] {
        if (const auto s = self.lock(); s && *s)
            (*s)->pump();
    });
    return p;
}

void LiveProcess::begin(const Json& start)
{
    if (m_process)
        m_process->send(encodeMessage(MessageType::Start, 0, start));
}

void LiveProcess::patch(const Json& patch)
{
    if (m_process && !patch.empty())
        m_process->send(encodeMessage(MessageType::Patch, 0, patch));
}

void LiveProcess::reply(std::uint32_t number, const Json& result, std::string_view raw)
{
    if (m_process)
        m_process->send(encodeMessage(MessageType::Reply, number, result, raw));
}

void LiveProcess::stop()
{
    if (m_process)
        m_process->send(encodeMessage(MessageType::Stop, 0, Json::object()));
}

void LiveProcess::kill()
{
    if (m_process)
        m_process->kill();
}

void LiveProcess::input(std::string_view text)
{
    if (m_process)
        m_process->write(text);
}

void LiveProcess::pump()
{
    if (!m_process || m_exited)
        return;
    // A callback may end this object: look at the token after each.
    const std::weak_ptr<LiveProcess*> self = m_self;
    const auto alive = [&] { return !self.expired() && *self.lock(); };
    for (const auto& [stream, error] : {std::pair{Stream::Output, false}, std::pair{Stream::Error, true}})
    {
        const std::string text = m_process->take(stream);
        if (!text.empty() && m_events.output)
        {
            m_events.output(error, text);
            if (!alive())
                return;
        }
    }
    m_reader.feed(m_process->take(Stream::Messages));
    while (std::optional<Message> m = m_reader.next())
    {
        switch (m->type)
        {
        case MessageType::Ready:
            m_ready = true;
            if (m_events.ready)
                m_events.ready();
            break;
        case MessageType::Call:
            if (m_events.call)
                m_events.call({m->number, m->json.value("op", ""), m->json.contains("arg") ? m->json["arg"] : Json(), std::move(m->raw)});
            break;
        case MessageType::Done:
            if (m_events.done)
                m_events.done(m->json.value("ok", false), m->json.value("error", ""));
            break;
        default:
            base::log::warning("live: unexpected message {}", static_cast<int>(m->type));
            break;
        }
        if (!alive())
            return;
    }
    if (m_reader.broken())
    {
        base::log::warning("live: broken messages from Python");
        m_process->kill();
    }
    const std::optional<int> code = m_process->exitCode();
    if (code && m_process->atEnd(Stream::Output) && m_process->atEnd(Stream::Error))
    {
        m_exited = true;
        if (m_events.exited)
            m_events.exited(code);
    }
}

} // namespace b2op::live
