#include "device/HubClient.h"

#include "base/Log.h"
#include "base/Strings.h"
#include "device/ErrorKeys.h"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <iterator>
#include <set>
#include <thread>

namespace b2op::device
{

namespace log = base::log;
using namespace std::chrono_literals;
using base::fail;
using base::Result;

namespace
{

/// Even the slowest link needs less for a whole frame. A damaged length would otherwise
/// swallow everything that follows.
constexpr auto kLongestFrame = 2s;
/// More than any file on a hub.
constexpr std::uint32_t kMaxFileSize = 256u * 1024 * 1024;

std::unexpected<base::Error> cancelled()
{
    return fail(errors::kCancelled, "Cancelled");
}

/// What is known about the reason why the hub could not do something with a file.
const char* fileErrorKey(Kind kind, std::string_view text)
{
    switch (kind)
    {
    case Kind::Upload:
    case Kind::Mv:
    case Kind::Cp:
    case Kind::Rm:
        return text.ends_with("EBUSY") ? errors::kFileInUse : errors::kHub;
    case Kind::Trash:
        return text.ends_with("EBUSY")    ? errors::kFileInUse
               : text.ends_with("EEXIST") ? errors::kNameTaken
               : text.ends_with("ENOENT") ? errors::kFileGone
               : text.ends_with("ENODEV") ? errors::kNoCard
               : text.ends_with("ENOSPC") ? errors::kHubFull
                                          : errors::kHub;
    default:
        return errors::kHub;
    }
}

/// The hub's own words.
std::unexpected<base::Error> hubError(Kind kind, const Frame& frame)
{
    std::string text(asText(frame.payload));
    if (text.empty())
        text = "error";
    if (const char* key = fileErrorKey(kind, text); key != errors::kHub)
        return fail(key, text);
    return fail(errors::kHub, text, {{"message", text}});
}

/// Nobody has anything to do with the folders the hub keeps its trash in, least of all functions
/// that delete whatever they do not know.
std::vector<DirEntry> withoutTrash(std::string_view folder, std::vector<DirEntry> entries)
{
    while (folder.size() > 1 && folder.ends_with('/'))
        folder.remove_suffix(1);
    if (folder == "/" || folder == "/sd")
        std::erase_if(entries, [](const DirEntry& entry) { return entry.isFolder && entry.name == ".trash"; });
    return entries;
}

std::unexpected<base::Error> badAnswer(Kind kind, std::string_view what)
{
    return fail(errors::kBadAnswer, fmt::format("{}: {}", *kindName(static_cast<std::uint8_t>(kind)), what));
}

} // namespace

// ── Requests and answers ─────────────────────────────────────────────────────────────────

HubClient::Exchange::Exchange(HubClient& client_, Kind kind_) : client(client_), kind(kind_), started(Clock::now())
{
    const std::lock_guard lock(client.m_mutex);
    // 0xFF is what the hub's own messages have. A number that still waits for an answer is
    // left out, which can only happen when the hub is very slow.
    do
    {
        sequence = client.m_nextSequence;
        client.m_nextSequence = static_cast<std::uint8_t>(sequence + 1 == kUnsolicited ? 0 : sequence + 1);
    } while (client.m_exchanges.contains(sequence) && client.m_exchanges.size() < kUnsolicited);
    client.m_exchanges[sequence] = this;
}

HubClient::Exchange::~Exchange()
{
    const std::lock_guard lock(client.m_mutex);
    client.m_exchanges.erase(sequence);
}

class HubClient::Transfer
{
  public:
    Transfer(HubClient& client, const std::stop_token& stop) : m_client(client)
    {
        std::unique_lock lock(client.m_mutex);
        m_has = client.m_changed.wait(lock, stop, [&] { return !client.m_transferring || !client.m_open; }) &&
                client.m_open && !stop.stop_requested();
        if (m_has)
            client.m_transferring = true;
        else if (!client.m_open)
            m_lost = true;
    }
    ~Transfer()
    {
        if (!m_has)
            return;
        {
            const std::lock_guard lock(m_client.m_mutex);
            m_client.m_transferring = false;
        }
        m_client.m_changed.notify_all();
    }
    Transfer(const Transfer&) = delete;
    Transfer& operator=(const Transfer&) = delete;

    Result<> check() const
    {
        if (m_has)
            return {};
        return m_lost ? fail(errors::kLost, "The link is closed") : cancelled();
    }

  private:
    HubClient& m_client;
    bool m_has = false;
    bool m_lost = false;
};

HubClient::HubClient(std::unique_ptr<Transport> transport, HubListener& listener)
    : m_transport(std::move(transport)), m_listener(listener), m_parser([this](const Frame& frame) { dispatch(frame); })
{
}

HubClient::~HubClient()
{
    close({.timeout = 200ms});
}

bool HubClient::supports(Kind kind) const
{
    const Features* features = m_features;
    return !features || features->has(kind);
}

bool HubClient::supports(Command command) const
{
    const Features* features = m_features;
    return !features || features->has(command);
}

bool HubClient::supports(Capability capability) const
{
    const Features* features = m_features;
    return features && features->has(capability);
}

Result<> HubClient::checkSupport(Kind kind) const
{
    if (supports(kind))
        return {};
    const std::string name(*kindName(static_cast<std::uint8_t>(kind)));
    return fail(errors::kUnsupported, fmt::format("{} is missing in protocol {}", name, m_hello.version.toString()),
                {{"feature", name}});
}

Result<> HubClient::send(Kind kind, std::uint8_t sequence, std::uint8_t flags, ByteView payload, bool fast)
{
    const Bytes frame = makeFrame(kind, sequence, flags, payload);
    const std::lock_guard lock(m_writing);
    Result<> written = fast ? m_transport->writeFast(frame) : m_transport->write(frame);
    if (!written)
        log::debug("Hub: {} not sent: {}", *kindName(static_cast<std::uint8_t>(kind)), written.error().detail);
    return written;
}

std::optional<Frame> HubClient::take(Exchange& exchange)
{
    const std::lock_guard lock(m_mutex);
    if (exchange.frames.empty())
        return std::nullopt;
    Frame frame = std::move(exchange.frames.front());
    exchange.frames.pop_front();
    return frame;
}

Result<Frame> HubClient::wait(Exchange& exchange, const std::stop_token& stop, bool forever)
{
    std::unique_lock lock(m_mutex);
    const auto ready = [&] { return !exchange.frames.empty() || !m_open; };
    while (!ready())
    {
        if (stop.stop_requested())
            return cancelled();
        if (forever)
        {
            m_changed.wait(lock, stop, ready);
            continue;
        }
        // Everything that arrives is a sign of life.
        const Clock::time_point deadline = std::max(exchange.started, m_heard) + m_timeout.load();
        if (!m_changed.wait_until(lock, stop, deadline, ready) && !stop.stop_requested() &&
            Clock::now() >= std::max(exchange.started, m_heard) + m_timeout.load())
        {
            return fail(errors::kNoAnswer,
                        fmt::format("No answer to {}", *kindName(static_cast<std::uint8_t>(exchange.kind))));
        }
    }
    if (exchange.frames.empty())
        return fail(errors::kLost, "The link is closed");
    Frame frame = std::move(exchange.frames.front());
    exchange.frames.pop_front();
    return frame;
}

Result<Bytes> HubClient::request(Kind kind, ByteView payload, std::uint8_t flags, const std::stop_token& stop,
                                 bool forever)
{
    if (Result<> supported = checkSupport(kind); !supported)
        return fail(std::move(supported.error()));
    Exchange exchange(*this, kind);
    if (kind == Kind::Run)
        exchange.path = asText(payload);
    if (Result<> sent = send(kind, exchange.sequence, flags, payload); !sent)
        return fail(std::move(sent.error()));
    while (true)
    {
        Result<Frame> frame = wait(exchange, stop, forever);
        if (!frame)
            return fail(std::move(frame.error()));
        switch (static_cast<Kind>(frame->kind))
        {
        case Kind::Ok:
        case Kind::Data:
            return std::move(frame->payload);
        case Kind::Err:
            return hubError(kind, *frame);
        default:
            break; // Ack, Progress: there is more to come
        }
    }
}

Result<> HubClient::requestOk(Kind kind, ByteView payload)
{
    const Result<Bytes> answer = request(kind, payload);
    if (!answer)
        return fail(answer.error());
    return {};
}

std::unexpected<base::Error> HubClient::abandon(Exchange& exchange, base::Error error, std::optional<Frame>* last)
{
    if (error.key == errors::kLost || !supports(Kind::Abort))
        return fail(std::move(error));
    // The hub cannot know that nobody is interested any more.
    const std::uint8_t target[] = {exchange.sequence};
    Exchange abort(*this, Kind::Abort);
    const bool sent = send(Kind::Abort, abort.sequence, 0, target).has_value();
    if (sent && errors::isCancelled(error))
    {
        // Wait until the hub has really stopped, or has finished before it heard of it.
        exchange.started = Clock::now();
        while (Result<Frame> frame = wait(exchange))
        {
            const auto kind = static_cast<Kind>(frame->kind);
            if (kind != Kind::Ok && kind != Kind::Err)
                continue;
            if (last)
                *last = std::move(*frame);
            break;
        }
    }
    return fail(std::move(error));
}

// ── Reports ──────────────────────────────────────────────────────────────────────────────

void HubClient::setGuest(HubListener* guest)
{
    const std::lock_guard lock(m_visiting);
    m_guest = guest;
}

template <class... Parameters, class... Arguments>
void HubClient::tell(bool both, void (HubListener::*what)(Parameters...), const Arguments&... arguments)
{
    {
        const std::lock_guard lock(m_visiting);
        if (m_guest)
        {
            (m_guest->*what)(arguments...);
            if (!both)
                return;
        }
    }
    (m_listener.*what)(arguments...);
}

std::string HubClient::program() const
{
    const std::lock_guard lock(m_ending);
    return m_program;
}

// ── Connection ───────────────────────────────────────────────────────────────────────────

Result<> HubClient::openLink(std::stop_token stop)
{
    {
        const std::lock_guard lock(m_mutex);
        m_open = true; // an answer may come before open() returns
        m_current = !m_transport->mayReplay();
        m_heard = Clock::now();
    }
    Result<> opened = m_transport->open(
        {.data = [this](ByteView bytes) { received(bytes); }, .lost = [this] { linkLost(); }}, std::move(stop));
    if (!opened)
    {
        const std::lock_guard lock(m_mutex);
        m_open = false;
    }
    return opened;
}

Result<> HubClient::connect(std::stop_token stop)
{
    if (Result<> opened = openLink(stop); !opened)
        return opened;
    Result<> greeted = handshake(stop);
    if (!greeted)
        close({.timeout = 200ms});
    return greeted;
}

Result<> HubClient::handshake(const std::stop_token& stop)
{
    // The first frame sometimes gets lost while the USB link settles, and a board that was
    // reset by opening its port needs a moment.
    for (int attempt = 0; attempt < 2 && !ping(); ++attempt)
    {
        if (stop.stop_requested())
            return cancelled();
    }
    if (stop.stop_requested())
        return cancelled();
    Result<Hello> hello = requestHello();
    if (!hello)
    {
        // Only a device that is there and says nothing sensible is no hub. Anything else may work
        // the next time.
        const std::string& key = hello.error().key;
        if (key == errors::kNoAnswer || key == errors::kBadAnswer || key == errors::kHub)
            return fail(errors::kNoHello, hello.error().detail);
        return fail(std::move(hello.error()));
    }
    const ProtocolVersion& version = hello->version;
    const std::string shown = version == ProtocolVersion{} ? "< 1.0.0" : version.toString();
    const std::string needed = fmt::format("{}.{}", kProtocolMajor, kMinProtocolMinor);
    if (version.major > kProtocolMajor)
        return fail(errors::kAppTooOld, fmt::format("The hub has protocol {}", shown), {{"version", shown}});
    if (version < ProtocolVersion{kProtocolMajor, kMinProtocolMinor, 0})
        return fail(errors::kHubTooOld, fmt::format("The hub has protocol {}", shown),
                    {{"version", shown}, {"needed", needed}});
    if (!hello->caps)
        return fail(errors::kNoBoardCaps, "HELLO without features and pins");
    m_hello = std::move(*hello);
    m_greeted = true;

    if (m_transport->hasFastWrite() && m_transport->maxPayload() == 0)
    {
        // The system does not tell how much fits into one write, but the hub knows. It is
        // agreed on shortly after connecting; until then it is 23.
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            const Result<std::size_t> mtu = requestMtu();
            if (!mtu)
                break;
            if (*mtu > 23 || attempt == 1)
            {
                m_transport->setMaxPayload(*mtu - 3);
                break;
            }
            std::this_thread::sleep_for(400ms);
        }
    }
    return stop.stop_requested() ? Result<>(cancelled()) : Result<>();
}

void HubClient::close(Closing closing)
{
    bool open = false;
    bool transferring = false;
    {
        const std::lock_guard lock(m_mutex);
        open = m_open;
        transferring = m_transferring;
    }
    if (open && m_greeted)
    {
        m_timeout = std::min(m_timeout.load(), closing.timeout);
        if (transferring)
            (void)abortTransfers();
        if (closing.stopProgram)
            (void)stopProgram();
        // A board with a USB-serial chip does not notice that nobody listens any more.
        if (m_watching)
            (void)watchLive(false);
        if (m_echoing)
            (void)setBleEcho(false);
    }
    {
        const std::lock_guard lock(m_mutex);
        m_open = false;
    }
    m_changed.notify_all();
    m_transport->close();
}

void HubClient::linkLost()
{
    {
        const std::lock_guard lock(m_mutex);
        if (!m_open)
            return;
        m_open = false;
    }
    m_changed.notify_all();
    m_running = false; // as far as anybody can tell: no reason to report an error
    tell(true, &HubListener::onLost);
}

Result<> HubClient::ping()
{
    return requestOk(Kind::Ping);
}

Result<Hello> HubClient::requestHello()
{
    // The hub sends its program's messages again after the answer. Whatever ended while
    // nobody listened has to go first.
    handleRemote(RemoteCleared{});
    const Result<Bytes> answer = request(Kind::HelloReq, encodeHelloRequest(localTimeForHub()));
    if (!answer)
        return fail(answer.error());
    std::optional<Hello> hello = decodeHello(*answer);
    if (!hello)
        return badAnswer(Kind::HelloReq, "empty");
    m_features = &Features::of(hello->version);
    return std::move(*hello);
}

Result<std::size_t> HubClient::requestMtu()
{
    const Result<Bytes> answer = request(Kind::MtuReq);
    if (!answer)
        return fail(answer.error());
    if (answer->size() < 2)
        return badAnswer(Kind::MtuReq, "too short");
    return std::max<std::size_t>(readBig16(*answer, 0), 23);
}

// ── Programs ─────────────────────────────────────────────────────────────────────────────

Result<> HubClient::run(std::string_view path)
{
    return requestOk(Kind::Run, asBytes(path));
}

Result<> HubClient::stopProgram()
{
    Result<> stopped = requestOk(Kind::Stop);
    if (stopped)
        programEnded(true, "");
    return stopped;
}

Result<> HubClient::stopProgramNow()
{
    return send(Kind::Stop, kUnsolicited, flags::kNoAck, {});
}

Result<> HubClient::execute(std::string_view code, std::stop_token stop)
{
    const Result<Bytes> answer = request(Kind::Exec, asBytes(code), 0, stop, true);
    if (!answer)
        return fail(answer.error());
    return {};
}

Result<std::string> HubClient::evaluate(std::string_view expression, std::stop_token stop)
{
    if (!supports(Capability::ExecEval))
        return fail(errors::kUnsupported, "EXEC with EVAL", {{"feature", "EXEC"}});
    const Result<Bytes> answer = request(Kind::Exec, asBytes(expression), flags::kEval, stop, true);
    if (!answer)
        return fail(answer.error());
    return std::string(asText(*answer));
}

// ── Files ────────────────────────────────────────────────────────────────────────────────

Result<std::vector<DirEntry>> HubClient::listFolder(std::string_view path)
{
    if (!supports(Capability::PagedLs))
    {
        const Result<Bytes> answer = request(Kind::Ls, asBytes(path));
        if (!answer)
            return fail(answer.error());
        return withoutTrash(path, decodeFolder(*answer));
    }
    std::vector<DirEntry> entries;
    while (true)
    {
        Bytes page(asBytes(path).begin(), asBytes(path).end());
        page.push_back(0);
        appendBig(page, entries.size(), 2);
        const Result<Bytes> answer = request(Kind::Ls, page);
        if (!answer)
            return fail(answer.error());
        if (answer->empty())
            return badAnswer(Kind::Ls, "empty");
        const std::vector<DirEntry> found = decodeFolder(ByteView(*answer).subspan(1));
        entries.insert(entries.end(), found.begin(), found.end());
        if (answer->front() == 0 || found.empty())
            return withoutTrash(path, std::move(entries));
    }
}

Result<Bytes> HubClient::readFile(std::string_view path, std::stop_token stop, const Progress& progress)
{
    if (Result<> supported = checkSupport(Kind::Read); !supported)
        return fail(std::move(supported.error()));
    const Transfer transfer(*this, stop);
    if (const Result<> ready = transfer.check(); !ready)
        return fail(ready.error());
    Result<Bytes> content = download(path, stop, progress);
    if (!content && content.error().key == errors::kIncomplete)
    {
        // The hub does not know that a piece got lost on its way.
        log::info("Download incomplete ({}), trying again", content.error().detail);
        content = download(path, stop, progress);
    }
    return content;
}

Result<Bytes> HubClient::download(std::string_view path, const std::stop_token& stop, const Progress& progress)
{
    Exchange exchange(*this, Kind::Read);
    if (Result<> sent = send(Kind::Read, exchange.sequence, 0, asBytes(path)); !sent)
        return fail(std::move(sent.error()));
    std::optional<Bytes> content;
    // A piece may come twice, so count each one only once.
    std::set<std::uint32_t> pieces;
    std::size_t received = 0;
    while (true)
    {
        Result<Frame> frame = wait(exchange, stop);
        if (!frame)
            return abandon(exchange, std::move(frame.error()));
        const ByteView payload = frame->payload;
        switch (static_cast<Kind>(frame->kind))
        {
        case Kind::Ack: {
            if (payload.size() < 4)
                return abandon(exchange, badAnswer(Kind::Read, "no size").error());
            const std::uint32_t size = readBig32(payload, 0);
            if (size > kMaxFileSize)
                return abandon(exchange, badAnswer(Kind::Read, "size makes no sense").error());
            content.emplace(size);
            if (progress)
                progress(0, size);
            break;
        }
        case Kind::Data: {
            if (payload.size() < 4)
                break;
            const std::uint32_t offset = readBig32(payload, 0);
            const ByteView data = payload.subspan(4);
            if (!content || offset > content->size() || data.size() > content->size() - offset)
                return abandon(exchange, badAnswer(Kind::Read, "data outside of the file").error());
            std::ranges::copy(data, content->begin() + static_cast<std::ptrdiff_t>(offset));
            if (pieces.insert(offset).second)
                received += data.size();
            if (progress)
                progress(std::min(received, content->size()), content->size());
            break;
        }
        case Kind::Ok:
            if (!content)
                return badAnswer(Kind::Read, "no size");
            if (received < content->size())
                return fail(errors::kIncomplete, fmt::format("{} of {} bytes", received, content->size()));
            return std::move(*content);
        case Kind::Err:
            return hubError(Kind::Read, *frame);
        default:
            break;
        }
    }
}

Result<> HubClient::writeFile(std::string_view path, ByteView content, std::stop_token stop, const Progress& progress)
{
    if (Result<> supported = checkSupport(Kind::Upload); !supported)
        return supported;
    if (path.size() > 255)
        return fail(errors::kPathTooLong, std::string(path));
    const Transfer transfer(*this, stop);
    if (Result<> ready = transfer.check(); !ready)
        return ready;

    const std::size_t payload = m_transport->maxPayload();
    const bool fast = m_fastWritesWork && m_transport->hasFastWrite() && supports(Capability::FastUpload) &&
                      payload >= kDataFrameOverhead + kMinFastUploadChunk;
    Result<> done = upload(path, content, stop, progress, fast);
    if (fast && !done && !errors::isCancelled(done.error()) && done.error().key != errors::kLost &&
        (done.error().key == errors::kNoAnswer || done.error().detail.starts_with("UPLOAD: timeout") ||
         done.error().detail.starts_with("UPLOAD: reorder")))
    {
        // Some Bluetooth adapters lose writes that nobody acknowledges.
        log::warning("Fast upload failed ({}), using acknowledged writes for this link", done.error().detail);
        m_fastWritesWork = false;
        m_transport->useAcknowledgedWrites();
        done = upload(path, content, stop, progress, false);
    }
    return done;
}

Result<> HubClient::upload(std::string_view path, ByteView content, const std::stop_token& stop,
                           const Progress& progress, bool fast)
{
    Bytes header{static_cast<std::uint8_t>(path.size())};
    append(header, asBytes(path));
    appendBig(header, content.size(), 4);

    Exchange exchange(*this, Kind::Upload);
    if (Result<> sent = send(Kind::Upload, exchange.sequence, 0, header); !sent)
        return sent;

    const std::size_t chunk =
        fast ? std::min(kUploadChunk, m_transport->maxPayload() - kDataFrameOverhead) : kUploadChunk;
    std::size_t sent = 0;
    /// What the hub has written to the file.
    std::size_t confirmed = 0;
    bool accepted = false;
    while (true)
    {
        const bool maySend = accepted && sent < content.size() && sent - confirmed < kUploadWindow;
        std::optional<Frame> frame = take(exchange);
        if (!frame && maySend)
        {
            if (stop.stop_requested())
                return abandon(exchange, cancelled().error());
            const ByteView piece = content.subspan(sent, std::min(chunk, content.size() - sent));
            Bytes data;
            data.reserve(4 + piece.size());
            appendBig(data, sent, 4);
            append(data, piece);
            if (Result<> written = send(Kind::Data, exchange.sequence, 0, data, fast); !written)
                return abandon(exchange, std::move(written.error()));
            sent += piece.size();
            continue;
        }
        if (!frame)
        {
            Result<Frame> next = wait(exchange, stop);
            if (!next)
                return abandon(exchange, std::move(next.error()));
            frame = std::move(*next);
        }
        switch (static_cast<Kind>(frame->kind))
        {
        case Kind::Ack:
            accepted = true;
            break;
        case Kind::Progress:
            if (frame->payload.size() < 8)
                break;
            confirmed = std::min<std::size_t>(std::max<std::size_t>(confirmed, readBig32(frame->payload, 0)), sent);
            if (progress)
                progress(confirmed, content.size());
            break;
        case Kind::Ok:
            return {};
        case Kind::Err:
            return hubError(Kind::Upload, *frame);
        default:
            break;
        }
    }
}

Result<> HubClient::move(std::string_view from, std::string_view to)
{
    const std::optional<Bytes> paths = encodeTwoPaths(from, to);
    if (!paths)
        return fail(errors::kPathTooLong, fmt::format("{} -> {}", from, to));
    return requestOk(Kind::Mv, *paths);
}

Result<> HubClient::copy(std::string_view from, std::string_view to, std::stop_token stop)
{
    const std::optional<Bytes> paths = encodeTwoPaths(from, to);
    if (!paths)
        return fail(errors::kPathTooLong, fmt::format("{} -> {}", from, to));
    const Result<std::string> copied = longRequest(Kind::Cp, *paths, stop);
    if (!copied)
        return fail(copied.error());
    return {};
}

Result<std::string> HubClient::longRequest(Kind kind, ByteView payload, const std::stop_token& stop,
                                           const Progress& progress)
{
    if (Result<> supported = checkSupport(kind); !supported)
        return fail(std::move(supported.error()));
    const Transfer transfer(*this, stop);
    if (Result<> ready = transfer.check(); !ready)
        return fail(std::move(ready.error()));
    Exchange exchange(*this, kind);
    if (Result<> sent = send(kind, exchange.sequence, 0, payload); !sent)
        return fail(std::move(sent.error()));
    while (true)
    {
        Result<Frame> frame = wait(exchange, stop);
        if (!frame)
        {
            std::optional<Frame> last;
            std::unexpected<base::Error> error = abandon(exchange, std::move(frame.error()), &last);
            if (last && static_cast<Kind>(last->kind) == Kind::Ok)
                return std::string(asText(last->payload)); // done before it could be stopped
            return error;
        }
        const ByteView answer = frame->payload;
        switch (static_cast<Kind>(frame->kind))
        {
        case Kind::Ok:
            return std::string(asText(answer));
        case Kind::Err:
            return hubError(kind, *frame);
        case Kind::Progress:
            if (progress && answer.size() >= 8)
                progress(readBig32(answer, 0), readBig32(answer, 4));
            break;
        default:
            break;
        }
    }
}

Result<> HubClient::remove(std::string_view path)
{
    Result<> removed = requestOk(Kind::Rm, asBytes(path));
    if (removed || !removed.error().detail.ends_with("EISDIR"))
        return removed;
    // Until protocol 1.7.1 the hub cannot remove folders on the SD card this way, but its Python
    // can. A JSON string is a Python string too.
    const std::string code = "import os; os.rmdir(" + nlohmann::json(path).dump() + ")";
    const Result<Bytes> done = request(Kind::Exec, asBytes(code));
    if (!done)
        return fail(done.error());
    return {};
}

Result<> HubClient::makeFolder(std::string_view path)
{
    return requestOk(Kind::Mkdir, asBytes(path));
}

Result<std::string> HubClient::moveToTrash(std::string_view path, std::stop_token stop, const Progress& progress)
{
    return longRequest(Kind::Trash, encodeTrashRequest(TrashOp::Put, path), stop, progress);
}

Result<std::vector<TrashItem>> HubClient::listTrash()
{
    std::vector<TrashItem> items;
    std::string next;
    while (true)
    {
        const Result<Bytes> answer = request(Kind::Trash, encodeTrashRequest(TrashOp::List, next));
        if (!answer)
            return fail(answer.error());
        std::optional<TrashPage> page = decodeTrashPage(*answer);
        if (!page || (page->next == next && !next.empty()))
            return badAnswer(Kind::Trash, "list");
        std::ranges::move(page->items, std::back_inserter(items));
        if (page->next.empty())
            return items;
        next = std::move(page->next);
    }
}

Result<std::string> HubClient::restoreFromTrash(std::string_view id, std::string_view path, std::stop_token stop,
                                                const Progress& progress)
{
    const std::optional<Bytes> payload = encodeTrashRestore(id, path);
    if (!payload)
        return fail(errors::kPathTooLong, std::string(path));
    return longRequest(Kind::Trash, *payload, stop, progress);
}

Result<> HubClient::deleteFromTrash(std::string_view id)
{
    return requestOk(Kind::Trash, encodeTrashRequest(TrashOp::Delete, id));
}

Result<> HubClient::emptyTrash(std::stop_token stop)
{
    const Result<std::string> done = longRequest(Kind::Trash, encodeTrashRequest(TrashOp::Empty), stop);
    if (!done)
        return fail(done.error());
    return {};
}

Result<> HubClient::abortTransfers()
{
    return requestOk(Kind::Abort);
}

// ── Hardware, live state, remote controller ──────────────────────────────────────────────

Result<Bytes> HubClient::command(ByteView payload)
{
    const Features* features = m_features;
    if (features && !payload.empty() && !features->hasCommand(payload[0]))
    {
        const std::string name(*commandName(payload[0]));
        return fail(errors::kUnsupported, fmt::format("{} is missing in protocol {}", name, m_hello.version.toString()),
                    {{"feature", name}});
    }
    return request(Kind::Cmd, payload);
}

Result<> HubClient::watchLive(bool on)
{
    const std::uint8_t payload[] = {static_cast<std::uint8_t>(on ? LiveOp::Watch : LiveOp::Unwatch)};
    Result<> done = requestOk(Kind::Live, payload);
    if (done)
        m_watching = on;
    return done;
}

Result<> HubClient::beginSession(std::string_view name)
{
    return requestOk(Kind::Live, encodeSessionBegin(name));
}

Result<> HubClient::endSession(bool ok, std::string_view message)
{
    return requestOk(Kind::Live, encodeSessionEnd(ok, message));
}

Result<bool> HubClient::setBleEcho(bool on)
{
    const std::uint8_t payload[] = {static_cast<std::uint8_t>(on ? 1 : 0)};
    const Result<Bytes> answer = request(Kind::EchoBle, payload);
    if (!answer)
        return fail(answer.error());
    m_echoing = !answer->empty() && answer->front() != 0;
    return m_echoing.load();
}

Result<> HubClient::remoteDefine(const std::vector<RemoteDefinition>& definitions)
{
    if (Result<> supported = checkSupport(Kind::Remote); !supported)
        return supported;
    std::vector<Bytes> entries;
    for (const RemoteDefinition& definition : definitions)
    {
        if (!isRemoteName(definition.name))
            return fail(errors::kBadAnswer, fmt::format("REMOTE: bad name \"{}\"", definition.name));
        entries.push_back(encodeRemoteDefinition(definition));
    }
    {
        // Before the hub knows them: its program may set one at once.
        const std::lock_guard lock(m_mutex);
        for (const RemoteDefinition& definition : definitions)
            m_controlTypes[definition.id] = definition.type;
    }
    for (const Bytes& payload : packRemote(RemoteOp::Define, entries))
    {
        if (Result<> done = requestOk(Kind::Remote, payload); !done)
            return done;
    }
    return {};
}

Result<> HubClient::remoteSet(const std::vector<RemoteEntry>& values)
{
    std::vector<Bytes> entries;
    for (const RemoteEntry& value : values)
        entries.push_back(encodeRemoteEntry(value));
    for (const Bytes& payload : packRemote(RemoteOp::Set, entries))
    {
        if (Result<> done = requestOk(Kind::Remote, payload); !done)
            return done;
    }
    return {};
}

Result<> HubClient::remoteStream(const std::vector<RemoteEntry>& values)
{
    if (Result<> supported = checkSupport(Kind::Remote); !supported)
        return supported;
    std::vector<Bytes> entries;
    for (const RemoteEntry& value : values)
        entries.push_back(encodeRemoteEntry(value));
    for (const Bytes& payload : packRemote(RemoteOp::Set, entries))
    {
        // The hub finds out by the number which one is newer.
        std::uint8_t sequence = 0;
        {
            const Exchange number(*this, Kind::Remote);
            sequence = number.sequence;
        }
        const bool fast =
            m_transport->hasFastWrite() && makeFrame(Kind::Remote, 0, 0, payload).size() <= m_transport->maxPayload();
        if (Result<> sent = send(Kind::Remote, sequence, flags::kNoAck, payload, fast); !sent)
            return sent;
    }
    return {};
}

Result<> HubClient::remoteClear(const std::vector<std::uint8_t>& ids)
{
    {
        const std::lock_guard lock(m_mutex);
        if (ids.empty())
            m_controlTypes.clear();
        for (const std::uint8_t id : ids)
            m_controlTypes.erase(id);
    }
    Bytes payload{static_cast<std::uint8_t>(RemoteOp::Clear)};
    append(payload, ids);
    return requestOk(Kind::Remote, payload);
}

void HubClient::handleRemote(const RemoteEvent& event)
{
    {
        const std::lock_guard lock(m_mutex);
        if (const auto* defined = std::get_if<RemoteDefined>(&event))
        {
            for (const RemoteDefinition& definition : defined->definitions)
            {
                // The hub only defines messages, so this slot is no control any more.
                m_messageTypes[definition.id] = definition.type;
                m_controlTypes.erase(definition.id);
            }
        }
        else if (const auto* cleared = std::get_if<RemoteCleared>(&event))
        {
            if (cleared->ids.empty())
                m_messageTypes.clear();
            for (const std::uint8_t id : cleared->ids)
                m_messageTypes.erase(id);
        }
    }
    tell(false, &HubListener::onRemote, event);
}

// ── What arrives ─────────────────────────────────────────────────────────────────────────

void HubClient::received(ByteView bytes)
{
    const Clock::time_point now = Clock::now();
    if (m_parser.insideFrame() && now - m_frameStarted > kLongestFrame)
        m_parser.giveUp();
    {
        const std::lock_guard lock(m_mutex);
        if (m_current) // old data is no sign of life
            m_heard = now;
    }
    m_parser.feed(bytes);
    if (m_parser.started() != m_frame)
    {
        m_frame = m_parser.started();
        m_frameStarted = now;
    }
}

void HubClient::programStarted(const std::string& path)
{
    // Newer firmware reports the start besides answering the request.
    const std::lock_guard lock(m_ending);
    if (m_running.exchange(true) && m_program == path)
        return;
    m_program = path;
    tell(false, &HubListener::onProgramStart, path);
}

void HubClient::programEnded(bool ok, const std::string& message)
{
    // The hub reports the end, and so does the answer to a stop request. The listener hears of
    // it once, and before stopProgram() returns.
    const std::lock_guard lock(m_ending);
    if (m_running.exchange(false))
        tell(false, &HubListener::onProgramEnd, ok, message);
}

void HubClient::dispatch(const Frame& frame)
{
    if (!m_current)
    {
        // The first answer to us is the first thing that is certainly new. Nothing is missed:
        // whether a program runs is reported again after HELLO.
        const std::lock_guard lock(m_mutex);
        if (static_cast<Kind>(frame.kind) != Kind::Ok || !m_exchanges.contains(frame.sequence))
            return;
        m_current = true;
        m_heard = Clock::now();
    }
    if (frame.flags & flags::kEcho)
    {
        // Its number belongs to somebody else.
        tell(false, &HubListener::onEcho, frame);
        return;
    }
    switch (static_cast<Kind>(frame.kind))
    {
    case Kind::Stdout:
    case Kind::Stderr:
        tell(false, &HubListener::onOutput,
             static_cast<Kind>(frame.kind) == Kind::Stdout ? OutputStream::Output : OutputStream::Error,
             asText(frame.payload));
        return;
    case Kind::ProgStart:
        programStarted(std::string(asText(frame.payload)));
        return;
    case Kind::ProgEnd: {
        const ByteView payload = frame.payload;
        programEnded(!payload.empty() && payload[0] != 0,
                     payload.size() > 1 ? std::string(asText(payload.subspan(1))) : "");
        return;
    }
    case Kind::Remote: {
        std::optional<RemoteEvent> event;
        {
            const std::lock_guard lock(m_mutex);
            RemoteTypes types = m_controlTypes; // these win
            types.insert(m_messageTypes.begin(), m_messageTypes.end());
            event = decodeRemote(frame.payload, types);
        }
        if (event)
            handleRemote(*event);
        return;
    }
    case Kind::Net:
        if (const std::optional<NetEvent> event = decodeNet(frame.payload))
            tell(false, &HubListener::onNet, *event);
        return;
    case Kind::Live:
        if (const std::optional<LiveFrame> live = decodeLive(frame.payload))
            tell(true, &HubListener::onLive, *live);
        return;
    case Kind::Hello:
        if (m_greeted)
        {
            m_watching = m_echoing = false;
            m_running = false;
            tell(true, &HubListener::onRestart);
        }
        return;
    default:
        break;
    }

    // An answer, if somebody still waits for it.
    bool started = false;
    std::string path;
    {
        const std::lock_guard lock(m_mutex);
        const auto exchange = m_exchanges.find(frame.sequence);
        if (exchange == m_exchanges.end())
            return;
        if (exchange->second->kind == Kind::Run && static_cast<Kind>(frame.kind) == Kind::Ok)
        {
            started = true;
            path = exchange->second->path;
        }
    }
    if (started)
    {
        // Before the one who waits goes on, and before the program's first output.
        programStarted(path);
    }
    {
        const std::lock_guard lock(m_mutex);
        const auto exchange = m_exchanges.find(frame.sequence);
        if (exchange != m_exchanges.end())
            exchange->second->frames.push_back(frame);
    }
    m_changed.notify_all();
}

} // namespace b2op::device
