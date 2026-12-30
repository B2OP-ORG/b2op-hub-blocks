#include "device/MockHub.h"

#include "base/Strings.h"
#include "device/ErrorKeys.h"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <stdexcept>

namespace b2op::device
{

using namespace std::chrono_literals;

namespace
{

constexpr int kMtu = 185;
constexpr std::size_t kProgressEvery = 4096;
constexpr std::size_t kReadChunk = 512;
constexpr std::size_t kEarlyPieces = 32;
/// Bytes of a folder's list in one answer.
constexpr std::size_t kFolderPage = 1024;
constexpr std::size_t kFolderLimit = 2048;
constexpr std::size_t kMaxName = 29;

/// What was before the "/" at the end, if any.
std::string withoutSlash(std::string path)
{
    while (path.size() > 1 && path.ends_with('/'))
        path.pop_back();
    return path;
}

std::string prefixOf(const std::string& folder)
{
    return folder.ends_with('/') ? folder : folder + "/";
}

} // namespace

MockHub::MockHub(Options options)
    : m_options(std::move(options)), m_parser([this](const Frame& frame) { handle(frame); })
{
    const std::span<const BoardProfile> boards = builtInBoards();
    const auto board = std::ranges::find(boards, m_options.board, &BoardProfile::model);
    if (board != boards.end())
        m_caps = {board->features, board->pins};
    if (hasMinor(7))
        m_caps.features.emplace_back("live");
    if (std::ranges::find(m_caps.features, "sd") != m_caps.features.end())
        m_folders.insert("/sd");
    for (const auto& [path, content] : m_options.files)
        store(path, content);
}

// ── Access from outside ──────────────────────────────────────────────────────────────────

void MockHub::setFaults(const Faults& faults)
{
    {
        const std::lock_guard lock(m_mutex);
        m_faults = faults;
        if (!faults.holdAborts)
        {
            for (const Frame& frame : std::exchange(m_heldAborts, {}))
                abort(frame);
        }
    }
    m_changed.notify_all();
}

MockHub::Faults MockHub::faults() const
{
    const std::lock_guard lock(m_mutex);
    return m_faults;
}

void MockHub::letTransfers(std::size_t pieces)
{
    {
        const std::lock_guard lock(m_mutex);
        m_piecesAllowed += pieces;
    }
    m_changed.notify_all();
}

std::optional<std::string> MockHub::file(const std::string& path) const
{
    const std::lock_guard lock(m_mutex);
    const auto found = m_files.find(path);
    return found == m_files.end() ? std::nullopt : std::optional(found->second);
}

void MockHub::setFile(const std::string& path, std::string content)
{
    const std::lock_guard lock(m_mutex);
    store(path, std::move(content));
}

std::vector<TrashItem> MockHub::trash() const
{
    const std::lock_guard lock(m_mutex);
    std::vector<TrashItem> items;
    for (const Trashed& trashed : m_trash)
        items.push_back(trashed.item);
    return items;
}

void MockHub::setOpenFiles(std::set<std::string> paths)
{
    const std::lock_guard lock(m_mutex);
    m_openFiles = std::move(paths);
}

std::string MockHub::name() const
{
    const std::lock_guard lock(m_mutex);
    return m_options.name;
}

bool MockHub::isWatched() const
{
    const std::lock_guard lock(m_mutex);
    return m_watched;
}

bool MockHub::echoesBle() const
{
    const std::lock_guard lock(m_mutex);
    return m_bleEcho;
}

bool MockHub::isRunning() const
{
    const std::lock_guard lock(m_mutex);
    return m_program.has_value();
}

void MockHub::setFirmware(std::string version)
{
    const std::lock_guard lock(m_mutex);
    m_options.firmware = std::move(version);
}

std::optional<std::string> MockHub::session() const
{
    const std::lock_guard lock(m_mutex);
    return m_session;
}

std::optional<std::uint64_t> MockHub::clock() const
{
    const std::lock_guard lock(m_mutex);
    return m_clock;
}

std::size_t MockHub::transfersHeld() const
{
    const std::lock_guard lock(m_mutex);
    return (m_upload ? 1 : 0) + (m_download ? 1 : 0) + (m_trashJob ? 1 : 0);
}

std::map<std::uint8_t, MockHub::Slot> MockHub::remoteSlots() const
{
    const std::lock_guard lock(m_mutex);
    return m_slots;
}

std::vector<Frame> MockHub::received() const
{
    const std::lock_guard lock(m_mutex);
    return m_received;
}

std::vector<std::size_t> MockHub::fastWrites() const
{
    const std::lock_guard lock(m_mutex);
    return m_fastWrites;
}

void MockHub::setOutput(std::string text)
{
    const std::lock_guard lock(m_mutex);
    m_output = std::move(text);
}

void MockHub::emit(Bytes bytes)
{
    {
        const std::lock_guard lock(m_mutex);
        if (m_attached)
            send(std::move(bytes));
    }
    m_changed.notify_all();
}

void MockHub::emitLive(const LiveFrame& frame)
{
    if (isWatched())
        emit(Kind::Live, encodeLive(frame));
}

void MockHub::emitOutput(std::string_view text, bool error)
{
    emit(error ? Kind::Stderr : Kind::Stdout, asBytes(text));
}

void MockHub::programEnds(bool ok, std::string_view message)
{
    {
        const std::lock_guard lock(m_mutex);
        // A live session ends the same way (the hub's own stop button).
        if (m_session)
            endSession(ok);
        else
            endProgram(ok, message);
    }
    m_changed.notify_all();
}

void MockHub::restart(bool tells)
{
    {
        const std::lock_guard lock(m_mutex);
        m_program.reset();
        m_session.reset();
        m_upload.reset();
        m_download.reset();
        m_watched = m_bleEcho = false;
        m_slots.clear();
        if (tells)
            send(makeFrame(Kind::Hello, kUnsolicited, 0, helloPayload()));
    }
    m_changed.notify_all();
}

void MockHub::breakLink()
{
    {
        const std::lock_guard lock(m_mutex);
        m_broken = true;
    }
    m_changed.notify_all();
}

// ── The link ─────────────────────────────────────────────────────────────────────────────

bool MockHub::attach()
{
    const std::lock_guard lock(m_mutex);
    if (m_attached)
        return false;
    m_attached = true;
    m_broken = false;
    m_out.clear();
    m_sent = 0;
    m_parser.reset();
    m_replaying = !m_faults.replayed.empty();
    if (m_replaying)
        return true;
    send(makeFrame(Kind::Hello, kUnsolicited, 0, helloPayload()));
    if (m_program)
        send(makeFrame(Kind::ProgStart, kUnsolicited, 0, asBytes(*m_program)));
    return true;
}

void MockHub::detach()
{
    {
        const std::lock_guard lock(m_mutex);
        m_attached = false;
        m_watched = m_bleEcho = false;
        m_upload.reset();
        m_download.reset();
        m_heldAborts.clear();
        m_session.reset();
    }
    m_changed.notify_all();
}

void MockHub::hostWrites(ByteView bytes, bool fast)
{
    std::size_t speed = 0;
    {
        const std::lock_guard lock(m_mutex);
        speed = m_faults.bytesPerSecond;
        if (fast)
            m_fastWrites.push_back(bytes.size());
        if (!fast || !m_faults.loseFastWrites)
            m_parser.feed(bytes);
    }
    m_changed.notify_all();
    if (speed)
        std::this_thread::sleep_for(std::chrono::duration<double>(static_cast<double>(bytes.size()) / speed));
}

std::optional<Bytes> MockHub::next(const std::stop_token& stop)
{
    std::unique_lock lock(m_mutex);
    while (true)
    {
        if (stop.stop_requested() || m_broken || !m_attached)
            return std::nullopt;
        if (!m_out.empty() || step(Clock::now()))
        {
            if (m_out.empty())
                continue;
            Bytes bytes = std::move(m_out.front());
            m_out.pop_front();
            for (std::uint8_t& byte : bytes)
            {
                ++m_sent;
                if (m_faults.corruptEvery && m_sent % m_faults.corruptEvery == 0)
                    byte ^= 0x55;
            }
            if (m_faults.breakAfter && m_sent >= *m_faults.breakAfter)
            {
                m_broken = true;
                return std::nullopt;
            }
            const std::size_t speed = m_faults.bytesPerSecond;
            lock.unlock();
            if (speed)
                std::this_thread::sleep_for(std::chrono::duration<double>(static_cast<double>(bytes.size()) / speed));
            return bytes;
        }
        // Programs and live values move on by themselves.
        m_changed.wait_for(lock, stop, 20ms, [&] {
            return !m_out.empty() || m_broken || !m_attached ||
                   ((m_download || m_trashJob) && (!m_faults.holdTransfers || m_piecesAllowed > 0));
        });
    }
}

bool MockHub::step(Clock::time_point now)
{
    if (m_replaying)
    {
        send(m_faults.replayed);
        return true;
    }
    if (m_download && (!m_faults.holdTransfers || m_piecesAllowed > 0))
    {
        if (m_piecesAllowed > 0)
            --m_piecesAllowed;
        Download& download = *m_download;
        if (download.sent < download.content.size())
        {
            const std::string_view piece = std::string_view(download.content).substr(download.sent, kReadChunk);
            Bytes payload;
            appendBig(payload, download.sent, 4);
            append(payload, asBytes(piece));
            download.sent += piece.size();
            send(makeFrame(Kind::Data, download.sequence, 0, payload));
        }
        else
        {
            send(makeFrame(Kind::Ok, download.sequence, 0));
            m_download.reset();
        }
        return true;
    }
    if (m_trashJob && (!m_faults.holdTransfers || m_piecesAllowed > 0))
    {
        if (m_piecesAllowed > 0)
            --m_piecesAllowed;
        const TrashJob job = std::move(*m_trashJob);
        m_trashJob.reset();
        const std::expected<std::string, std::string> done = workOnTrash(job.request);
        reply(job.request, done ? Kind::Ok : Kind::Err, asBytes(done ? *done : done.error()));
        return true;
    }
    if (m_program && now >= m_nextProgramStep)
    {
        m_nextProgramStep = now + 500ms;
        send(makeFrame(Kind::Stdout, kUnsolicited, 0, asBytes(fmt::format("step {}\n", ++m_programStep))));
        return true;
    }
    if (m_watched && m_options.animated && now >= m_nextAnimation)
    {
        m_nextAnimation = now + 50ms;
        send(makeFrame(Kind::Live, kUnsolicited, 0, encodeLive(snapshot())));
        return true;
    }
    return false;
}

// ── Answers ──────────────────────────────────────────────────────────────────────────────

void MockHub::reply(const Frame& request, Kind kind, ByteView payload)
{
    if (!(request.flags & flags::kNoAck))
        send(makeFrame(kind, request.sequence, 0, payload));
}

void MockHub::replyError(const Frame& request, std::string_view text)
{
    reply(request, Kind::Err, asBytes(text));
}

void MockHub::replyOkOr(const Frame& request, const std::optional<std::string>& error)
{
    if (error)
        replyError(request, *error);
    else
        reply(request, Kind::Ok);
}

Bytes MockHub::helloPayload() const
{
    Hello hello{.version = m_options.version,
                .boardName = m_options.board,
                .boardVersion = "1.0.0",
                .firmware = m_options.firmware,
                .deviceName = m_options.name,
                .chipId = m_options.chipId};
    if (!m_faults.withoutCaps)
        hello.caps = m_caps;
    return encodeHello(hello);
}

void MockHub::handle(const Frame& frame)
{
    m_received.push_back(frame);
    if (m_faults.silent)
        return;
    m_replaying = false;
    const std::string text(asText(frame.payload));
    switch (static_cast<Kind>(frame.kind))
    {
    case Kind::HelloReq:
        m_lastRemoteSet.reset(); // somebody new, who counts from the beginning
        if (frame.payload.size() >= 8)
            m_clock = static_cast<std::uint64_t>(readBig32(frame.payload, 0)) << 32 | readBig32(frame.payload, 4);
        reply(frame, Kind::Ok, helloPayload());
        return;
    case Kind::Ping:
        reply(frame, Kind::Ok);
        return;
    case Kind::MtuReq: {
        Bytes payload;
        appendBig(payload, kMtu, 2);
        reply(frame, Kind::Ok, payload);
        return;
    }
    case Kind::Run:
        if (!m_files.contains(text))
        {
            replyError(frame, "no such file: " + text);
            return;
        }
        reply(frame, Kind::Ok);
        startProgram(text);
        return;
    case Kind::Stop:
        reply(frame, Kind::Ok);
        if (m_program)
            endProgram(true, "");
        if (m_session)
            endSession(true);
        return;
    case Kind::Exec:
        try
        {
            if (frame.flags & flags::kEval)
            {
                reply(frame, Kind::Ok, asBytes(evaluate ? evaluate(text) : std::string("None")));
                return;
            }
            constexpr std::string_view rmdir = "import os; os.rmdir(";
            if (text.starts_with(rmdir))
            {
                const std::string path =
                    nlohmann::json::parse(text.substr(rmdir.size(), text.size() - rmdir.size() - 1));
                if (!list(path).empty() || m_folders.erase(path) == 0)
                    throw std::runtime_error("OSError: " + path);
                reply(frame, Kind::Ok);
                return;
            }
            const std::string output = execute ? execute(text) : runPython(text);
            for (std::size_t at = 0; at < output.size(); at += kReadChunk)
                send(makeFrame(Kind::Stdout, kUnsolicited, 0, asBytes(output.substr(at, kReadChunk))));
            reply(frame, Kind::Ok);
        }
        catch (const std::exception& error)
        {
            replyError(frame, error.what());
        }
        return;
    case Kind::Upload: {
        std::size_t at = 0;
        const std::optional<RemoteValue> path = readRemoteValue(frame.payload, at, RemoteType::Text);
        if (!path || at + 4 > frame.payload.size())
        {
            replyError(frame, "UPLOAD: bad header");
            return;
        }
        if (isTransferring())
        {
            replyError(frame, "busy");
            return;
        }
        const std::size_t size = readBig32(frame.payload, at);
        reply(frame, Kind::Ack);
        if (size > 0)
        {
            m_upload = Upload{frame.sequence, std::get<std::string>(*path), {}, size};
            return;
        }
        store(std::get<std::string>(*path), {});
        reply(frame, Kind::Ok);
        return;
    }
    case Kind::Data:
        uploadPiece(frame);
        return;
    case Kind::Read: {
        const auto file = m_files.find(text);
        if (file == m_files.end())
        {
            replyError(frame, "read: no such file: " + text);
            return;
        }
        if (isTransferring())
        {
            replyError(frame, "busy");
            return;
        }
        Bytes size;
        appendBig(size, file->second.size(), 4);
        reply(frame, Kind::Ack, size);
        m_download = Download{frame.sequence, file->second};
        return;
    }
    case Kind::Abort:
        if (m_faults.holdAborts)
            m_heldAborts.push_back(frame);
        else
            abort(frame);
        return;
    case Kind::Ls:
        sendFolder(frame);
        return;
    case Kind::Mv:
    case Kind::Cp: {
        const bool copies = static_cast<Kind>(frame.kind) == Kind::Cp;
        const auto paths = decodeTwoPaths(frame.payload);
        if (!paths)
        {
            replyError(frame, copies ? "CP: bad payload" : "MV: bad payload");
            return;
        }
        if (copies && isTransferring())
        {
            replyError(frame, "busy");
            return;
        }
        const auto& [from, to] = *paths;
        if (hasMinor(9) && ((!copies && isOpen(from)) || isOpen(to)))
        {
            replyError(frame, fmt::format("{}: {} -> {}: EBUSY", copies ? "cp" : "mv", from, to));
            return;
        }
        if (!copies && m_folders.contains(from))
        {
            // A folder moves with everything in it.
            const auto moved = [&](const std::string& path) { return to + path.substr(from.size()); };
            std::map<std::string, std::string> files;
            for (auto& [path, content] : m_files)
                files[path.starts_with(from + "/") ? moved(path) : path] = std::move(content);
            m_files = std::move(files);
            std::set<std::string> folders;
            for (const std::string& path : m_folders)
                folders.insert(path == from || path.starts_with(from + "/") ? moved(path) : path);
            m_folders = std::move(folders);
            reply(frame, Kind::Ok);
            return;
        }
        if (!m_files.contains(from))
        {
            replyError(frame, "no such file: " + from);
            return;
        }
        if (copies)
            reply(frame, Kind::Ack);
        std::string content = m_files[from];
        if (!copies)
            m_files.erase(from);
        store(to, std::move(content));
        reply(frame, Kind::Ok);
        return;
    }
    case Kind::Rm:
        replyOkOr(frame, remove(text));
        return;
    case Kind::Trash:
        handleTrash(frame);
        return;
    case Kind::Mkdir:
        replyOkOr(frame, makeFolder(text));
        return;
    case Kind::EchoBle: {
        if (!frame.payload.empty())
            m_bleEcho = frame.payload[0] != 0;
        const std::uint8_t state[] = {static_cast<std::uint8_t>(m_bleEcho ? 1 : 0)};
        reply(frame, Kind::Ok, state);
        return;
    }
    case Kind::Remote:
        replyOkOr(frame, handleRemote(frame));
        return;
    case Kind::Cmd:
        handleCommand(frame);
        return;
    case Kind::Live:
        handleLive(frame);
        return;
    default:
        replyError(frame, fmt::format("unknown kind: {:#x}", frame.kind));
    }
}

// ── Programs ─────────────────────────────────────────────────────────────────────────────

std::string MockHub::runPython(const std::string& code) const
{
    std::string output;
    constexpr std::string_view print = "print(\"";
    for (const std::string_view line : base::splitLines(code))
    {
        const std::size_t begin = line.find(print);
        const std::size_t end = line.rfind("\")");
        if (begin != std::string_view::npos && end != std::string_view::npos && end >= begin + print.size())
            output.append(line.substr(begin + print.size(), end - begin - print.size())) += '\n';
    }
    return output;
}

void MockHub::startProgram(const std::string& path)
{
    const std::string code = m_files[path];
    const std::string output = std::exchange(m_output, {}) + runPython(code);
    if (!output.empty())
        send(makeFrame(Kind::Stdout, kUnsolicited, 0, asBytes(output)));
    m_program = path;
    m_programStep = 0;
    m_nextProgramStep = Clock::now() + 500ms;
    if (!code.contains("while True"))
        endProgram(true, "");
}

void MockHub::endProgram(bool ok, std::string_view message)
{
    m_program.reset();
    Bytes payload{static_cast<std::uint8_t>(ok ? 1 : 0)};
    append(payload, asBytes(message));
    send(makeFrame(Kind::ProgEnd, kUnsolicited, 0, payload));
    if (std::erase_if(m_slots, [](const auto& slot) { return slot.second.ofProgram; }) > 0)
    {
        const std::uint8_t clear[] = {static_cast<std::uint8_t>(RemoteOp::Clear)};
        send(makeFrame(Kind::Remote, kUnsolicited, 0, clear));
    }
}

void MockHub::endSession(bool ok)
{
    const std::string name = *std::exchange(m_session, std::nullopt);
    Bytes payload{static_cast<std::uint8_t>(ok ? 1 : 0)};
    append(payload, asBytes(name));
    send(makeFrame(Kind::ProgEnd, kUnsolicited, 0, payload));
}

// ── Files ────────────────────────────────────────────────────────────────────────────────

void MockHub::uploadPiece(const Frame& frame)
{
    if (!m_upload || m_upload->sequence != frame.sequence)
    {
        replyError(frame, "DATA: no active upload");
        return;
    }
    Upload& upload = *m_upload;
    if (frame.payload.size() < 4)
    {
        m_upload.reset();
        replyError(frame, "UPLOAD: bad chunk");
        return;
    }
    upload.early[readBig32(frame.payload, 0)] = asText(ByteView(frame.payload).subspan(4));
    for (auto piece = upload.early.begin(); piece != upload.early.end() && piece->first <= upload.content.size();
         piece = upload.early.erase(piece))
    {
        if (piece->first == upload.content.size())
            upload.content += piece->second;
    }
    if (upload.early.size() > kEarlyPieces)
    {
        m_upload.reset();
        replyError(frame, "UPLOAD: reorder window full");
        return;
    }
    const bool complete = upload.content.size() >= upload.size;
    if (!complete && upload.content.size() - upload.reported < kProgressEvery)
        return;
    upload.reported = upload.content.size();
    Bytes progress;
    appendBig(progress, std::min(upload.content.size(), upload.size), 4);
    appendBig(progress, upload.size, 4);
    send(makeFrame(Kind::Progress, frame.sequence, 0, progress));
    if (complete)
    {
        store(upload.path, upload.content.substr(0, upload.size));
        m_upload.reset();
        send(makeFrame(Kind::Ok, frame.sequence, 0));
    }
}

void MockHub::abort(const Frame& frame)
{
    bool found = false;
    const auto end = [&](auto& transfer) {
        if (!transfer || (!frame.payload.empty() && frame.payload[0] != transfer->sequence))
            return;
        send(makeFrame(Kind::Err, transfer->sequence, 0, asBytes("aborted")));
        transfer.reset();
        found = true;
    };
    end(m_upload);
    end(m_download);
    end(m_trashJob);
    if (!found && !frame.payload.empty())
        replyError(frame, "ABORT: no such stream");
    else
        reply(frame, Kind::Ok);
}

void MockHub::store(const std::string& path, std::string content)
{
    for (std::size_t slash = path.find('/', 1); slash != std::string::npos; slash = path.find('/', slash + 1))
        m_folders.insert(path.substr(0, slash));
    m_files[path] = std::move(content);
}

void MockHub::sendFolder(const Frame& frame)
{
    // Since 1.8: path, 0, number of the first entry wanted.
    ByteView path = frame.payload;
    std::size_t start = 0;
    const bool paged = hasMinor(8) && path.size() >= 3 && path[path.size() - 3] == 0;
    if (paged)
    {
        start = readBig16(path, path.size() - 2);
        path = path.first(path.size() - 3);
    }
    const std::vector<DirEntry> entries = list(std::string(asText(path)));
    Bytes answer;
    if (paged)
        answer.push_back(0);
    for (std::size_t i = start; i < entries.size(); ++i)
    {
        const Bytes entry = encodeFolder({entries[i]});
        if (answer.size() + entry.size() > (paged ? kFolderPage : kFolderLimit))
        {
            if (paged)
                answer[0] = 1; // there is more
            break;
        }
        append(answer, entry);
    }
    reply(frame, Kind::Data, answer);
}

std::vector<DirEntry> MockHub::list(const std::string& path) const
{
    const std::string prefix = prefixOf(path);
    std::map<std::string, bool> found;
    const auto add = [&](const std::string& full, bool isFolder) {
        if (!full.starts_with(prefix) || full.size() == prefix.size())
            return;
        const std::string rest = full.substr(prefix.size());
        const std::size_t slash = rest.find('/');
        bool& entry = found[rest.substr(0, slash)];
        entry = entry || isFolder || slash != std::string::npos;
    };
    for (const auto& [file, content] : m_files)
        add(file, false);
    for (const std::string& folder : m_folders)
        add(folder, true);
    // The real hub does not hide it either.
    if (!m_trash.empty())
        add(m_folders.contains("/sd") ? "/sd/.trash" : "/.trash", true);
    std::vector<DirEntry> entries;
    for (const auto& [name, isFolder] : found)
        entries.push_back({name, isFolder});
    return entries;
}

std::optional<std::string> MockHub::remove(const std::string& path)
{
    if (hasMinor(9) && isOpen(path))
        return "rm: " + path + ": EBUSY";
    if (m_files.erase(path) > 0)
        return std::nullopt;
    if (m_folders.contains(path) && path.starts_with("/sd") && m_options.version < ProtocolVersion{1, 7, 1})
        return "rm: " + path + ": EISDIR";
    if (!list(path).empty())
        return "rm: " + path + ": EACCES";
    if (m_folders.erase(path) > 0)
        return std::nullopt;
    return "no such file: " + path;
}

std::optional<std::string> MockHub::makeFolder(std::string path)
{
    path = withoutSlash(std::move(path));
    if (!path.starts_with('/'))
        return "bad path";
    for (std::size_t end = path.find('/', 1);; end = path.find('/', end + 1))
    {
        const std::string folder = path.substr(0, end);
        if (m_files.contains(folder))
            return "not a directory: " + folder;
        if (folder.size() > 1)
            m_folders.insert(folder);
        if (end == std::string::npos)
            return std::nullopt;
    }
}

// ── Trash ────────────────────────────────────────────────────────────────────────────────

/// A file, or a folder with a file in it, that a program has open.
bool MockHub::isOpen(const std::string& path) const
{
    return std::ranges::any_of(
        m_openFiles, [&](const std::string& open) { return open == path || open.starts_with(prefixOf(path)); });
}

void MockHub::handleTrash(const Frame& frame)
{
    if (!hasMinor(9))
    {
        replyError(frame, "unknown kind: 0x1e");
        return;
    }
    if (frame.payload.empty())
    {
        replyError(frame, "TRASH: truncated");
        return;
    }
    const std::string argument(asText(ByteView(frame.payload).subspan(1)));
    const auto find = [&] {
        return std::ranges::find(m_trash, argument, [](const Trashed& trashed) { return trashed.item.id; });
    };
    switch (static_cast<TrashOp>(frame.payload[0]))
    {
    case TrashOp::List: {
        TrashPage page;
        std::size_t size = 32;
        for (auto trashed = argument.empty() ? m_trash.begin() : find(); trashed != m_trash.end(); ++trashed)
        {
            size += 11 + trashed->item.id.size() + trashed->item.path.size();
            if (size > kFolderPage)
            {
                page.next = trashed->item.id;
                break;
            }
            page.items.push_back(trashed->item);
        }
        reply(frame, Kind::Ack);
        reply(frame, Kind::Data, encodeTrashPage(page));
        return;
    }
    case TrashOp::Delete:
        if (const auto trashed = find(); trashed != m_trash.end())
        {
            m_trash.erase(trashed);
            reply(frame, Kind::Ok);
        }
        else
        {
            replyError(frame, "trash: ENOENT");
        }
        return;
    case TrashOp::Put:
    case TrashOp::Restore:
    case TrashOp::Empty:
        if (isTransferring())
        {
            replyError(frame, "busy");
            return;
        }
        reply(frame, Kind::Ack);
        m_trashJob = TrashJob{frame.sequence, frame};
        return;
    }
    replyError(frame, "TRASH: bad op");
}

std::expected<std::string, std::string> MockHub::workOnTrash(const Frame& frame)
{
    const auto isThere = [&](const std::string& path) { return m_files.contains(path) || m_folders.contains(path); };
    switch (static_cast<TrashOp>(frame.payload[0]))
    {
    case TrashOp::Put: {
        const std::string path(asText(ByteView(frame.payload).subspan(1)));
        if (!path.starts_with('/') || path == "/" || path == "/sd" || path.contains("/.trash"))
            return std::unexpected("trash: bad path");
        if (!isThere(path))
            return std::unexpected("trash: ENOENT");
        if (isOpen(path))
            return std::unexpected("trash: EBUSY");
        Trashed trashed{
            .item = {.id = fmt::format("{}{:06}-abc", m_folders.contains("/sd") ? 's' : 'f', ++m_trashNumber),
                     .path = path,
                     .isFolder = m_folders.contains(path),
                     .time = static_cast<std::uint32_t>(m_clock.value_or(0) / 1000)}};
        const auto inside = [&](const std::string& other) { return other == path || other.starts_with(path + "/"); };
        std::erase_if(m_files, [&](auto& file) {
            if (!inside(file.first))
                return false;
            trashed.item.size += static_cast<std::uint32_t>(file.second.size());
            trashed.files[file.first.substr(path.size())] = std::move(file.second);
            return true;
        });
        std::erase_if(m_folders, [&](const std::string& folder) {
            if (!inside(folder))
                return false;
            trashed.folders.insert(folder.substr(path.size()));
            return true;
        });
        m_trash.push_back(std::move(trashed));
        return m_trash.back().item.id;
    }
    case TrashOp::Restore: {
        std::size_t at = 1;
        const std::optional<RemoteValue> id = readRemoteValue(frame.payload, at, RemoteType::Text);
        if (!id)
            return std::unexpected("TRASH: truncated");
        const auto trashed =
            std::ranges::find(m_trash, std::get<std::string>(*id), [](const Trashed& item) { return item.item.id; });
        if (trashed == m_trash.end())
            return std::unexpected("trash: ENOENT");
        std::string path(asText(ByteView(frame.payload).subspan(at)));
        if (path.empty())
            path = trashed->item.path;
        if (isThere(path))
            return std::unexpected("trash: EEXIST");
        if (const std::size_t slash = path.rfind('/'); slash > 0 && makeFolder(path.substr(0, slash)))
            return std::unexpected("trash: ENOTDIR");
        for (const std::string& folder : trashed->folders)
            m_folders.insert(path + folder);
        for (auto& [name, content] : trashed->files)
            m_files[path + name] = std::move(content);
        m_trash.erase(trashed);
        return path;
    }
    default:
        m_trash.clear();
        return std::string();
    }
}

// ── Remote controller ────────────────────────────────────────────────────────────────────

void MockHub::defineSlot(std::uint8_t id, RemoteType type, const std::string& name, bool ofProgram)
{
    // Names and numbers are unique. Messages that have to go are reported.
    Bytes gone{static_cast<std::uint8_t>(RemoteOp::Clear)};
    for (auto slot = m_slots.begin(); slot != m_slots.end();)
    {
        const bool sameName = slot->second.name == name && slot->first != id;
        const bool replaced = slot->first == id && slot->second.ofProgram && !ofProgram;
        if (slot->second.ofProgram && (sameName || replaced))
            gone.push_back(slot->first);
        slot = sameName ? m_slots.erase(slot) : std::next(slot);
    }
    if (gone.size() > 1)
        send(makeFrame(Kind::Remote, kUnsolicited, 0, gone));
    m_slots[id] = {type, name, remoteDefault(type), ofProgram};
}

std::optional<std::string> MockHub::handleRemote(const Frame& frame)
{
    if (!hasMinor(2))
        return "unknown kind: 0x1d";
    const ByteView payload = frame.payload;
    if (payload.empty())
        return "REMOTE: empty";
    std::size_t at = 1;
    switch (static_cast<RemoteOp>(payload[0]))
    {
    case RemoteOp::Define: {
        m_lastRemoteSet.reset();
        const std::optional<RemoteEvent> event = decodeRemote(payload, {});
        for (const RemoteDefinition& definition : std::get<RemoteDefined>(*event).definitions)
        {
            if (!isRemoteName(definition.name))
                return "REMOTE: bad name";
            defineSlot(definition.id, definition.type, definition.name, false);
        }
        return std::nullopt;
    }
    case RemoteOp::Set:
        if (m_lastRemoteSet && static_cast<std::int8_t>(frame.sequence - *m_lastRemoteSet) <= 0)
            return std::nullopt; // overtaken by a newer one
        m_lastRemoteSet = frame.sequence;
        while (at < payload.size())
        {
            const std::uint8_t id = payload[at++];
            const auto slot = m_slots.find(id);
            if (slot == m_slots.end())
                return fmt::format("REMOTE: unknown id {}", id);
            std::optional<RemoteValue> value = readRemoteValue(payload, at, slot->second.type);
            if (!value)
                return "REMOTE: short";
            slot->second.value = std::move(*value);
        }
        return std::nullopt;
    case RemoteOp::Clear:
        m_lastRemoteSet.reset();
        std::erase_if(m_slots, [&](const auto& slot) {
            return !slot.second.ofProgram &&
                   (payload.size() == 1 || std::ranges::find(payload.subspan(1), slot.first) != payload.end());
        });
        return std::nullopt;
    }
    return "REMOTE: bad op";
}

bool MockHub::programCreates(std::uint8_t id, const std::string& name, RemoteType type)
{
    {
        const std::lock_guard lock(m_mutex);
        for (const auto& [other, slot] : m_slots)
        {
            if (slot.ofProgram)
                continue;
            if (other == id)
                return slot.name == name && slot.type == type;
            if (slot.name == name)
                return false;
        }
        defineSlot(id, type, name, true);
        Bytes payload{static_cast<std::uint8_t>(RemoteOp::Define)};
        append(payload, encodeRemoteDefinition({id, type, name}));
        send(makeFrame(Kind::Remote, kUnsolicited, 0, payload));
    }
    m_changed.notify_all();
    return true;
}

bool MockHub::programSends(std::uint8_t id, const RemoteValue& value)
{
    {
        const std::lock_guard lock(m_mutex);
        const auto slot = m_slots.find(id);
        if (slot == m_slots.end())
            return false;
        slot->second.value = convertRemoteValue(value, slot->second.type);
        Bytes payload{static_cast<std::uint8_t>(RemoteOp::Set)};
        append(payload, encodeRemoteEntry({id, slot->second.value}));
        send(makeFrame(Kind::Remote, kUnsolicited, 0, payload));
    }
    m_changed.notify_all();
    return true;
}

// ── Live state and hardware ──────────────────────────────────────────────────────────────

LiveFrame MockHub::snapshot() const
{
    LiveFrame frame;
    const auto has = [&](std::string_view feature) {
        return std::ranges::find(m_caps.features, feature) != m_caps.features.end();
    };
    if (!has("lpf2"))
        return frame;
    if (!m_options.animated)
    {
        frame.buttons = LiveFrame::Buttons{};
        frame.orientation = Orientation{};
        frame.battery = LiveFrame::Battery{8000, 80, 1};
        for (std::uint8_t port = 0; port < 6; ++port)
            frame.portTypes[port] = 0;
        return frame;
    }
    const double t = std::chrono::duration<double>(Clock::now() - m_started).count();
    const auto wave = [&](double size, double seconds) {
        return static_cast<float>(size * std::sin(t * 6.283 / seconds));
    };
    frame.buttons = LiveFrame::Buttons{static_cast<std::uint8_t>(1 << (static_cast<int>(t) % 8)), 0};
    frame.orientation = Orientation{wave(40, 7), static_cast<float>(std::fmod(t * 12, 360) - 180), wave(60, 11)};
    frame.battery = LiveFrame::Battery{7400 + static_cast<int>(wave(300, 40)), 62 + static_cast<int>(wave(20, 40)), 1};
    frame.portTypes = {{0, 48}, {1, 61}, {2, 0}, {3, 62}, {4, 0}, {5, 0}};
    frame.portValues = {{0, 2, {std::floor(wave(180, 9))}},
                        {1, 5, {std::floor(50 + wave(40, 5)), std::floor(60 + wave(30, 6)), 24}},
                        {3, 0, {std::floor(100 + wave(90, 13))}}};
    return frame;
}

void MockHub::handleLive(const Frame& frame)
{
    if (!hasMinor(7))
        return replyError(frame, "unknown kind: 0x37");
    if (frame.payload.empty())
        return replyError(frame, "LIVE: empty");
    switch (static_cast<LiveOp>(frame.payload[0]))
    {
    case LiveOp::Watch:
        m_watched = true;
        reply(frame, Kind::Ok);
        send(makeFrame(Kind::Live, kUnsolicited, 0, encodeLive(snapshot())));
        return;
    case LiveOp::Unwatch:
        m_watched = false;
        return reply(frame, Kind::Ok);
    case LiveOp::SessionBegin: {
        const std::string name(asText(ByteView(frame.payload).subspan(1)));
        if (m_session || m_program)
            return replyError(frame, "busy");
        if (name.empty())
            return replyError(frame, "LIVE: bad name");
        m_session = name;
        reply(frame, Kind::Ok);
        send(makeFrame(Kind::ProgStart, kUnsolicited, 0, asBytes(name)));
        return;
    }
    case LiveOp::SessionEnd:
        if (!m_session)
            return replyError(frame, "LIVE: no session");
        reply(frame, Kind::Ok);
        endSession(frame.payload.size() < 2 || frame.payload[1] != 0);
        return;
    case LiveOp::State:
        break;
    }
    replyError(frame, "LIVE: bad op");
}

void MockHub::handleCommand(const Frame& frame)
{
    const ByteView payload = frame.payload;
    if (payload.empty())
    {
        replyError(frame, "CMD: empty");
        return;
    }
    const LiveFrame state = snapshot();
    const auto argument = [&](std::size_t index) { return payload.size() > index ? payload[index] : std::uint8_t{0}; };
    const bool known = commandName(payload[0]) && Features::of(m_options.version).hasCommand(payload[0]);
    Bytes answer;
    switch (known ? static_cast<Command>(payload[0]) : Command{0xFF})
    {
    case Command::HubGetBattery:
        if (!state.battery)
            break;
        appendBig(answer, static_cast<std::uint64_t>(state.battery->millivolts), 2);
        answer.push_back(static_cast<std::uint8_t>(state.battery->percent));
        reply(frame, Kind::Data, answer);
        return;
    case Command::HubGetButtons:
        answer.push_back(state.buttons ? state.buttons->held : 0);
        reply(frame, Kind::Data, answer);
        return;
    case Command::HubGetOrientation: {
        const Orientation orientation = state.orientation.value_or(Orientation{});
        for (const float angle : {orientation.pitch, orientation.yaw, orientation.roll})
            appendFloat(answer, angle);
        reply(frame, Kind::Data, answer);
        return;
    }
    case Command::HubSetName: {
        const std::string name(base::trim(asText(payload.subspan(1))));
        if (name.size() > kMaxName || std::ranges::any_of(name, [](unsigned char c) { return c < 0x20 || c == 0x7F; }))
        {
            replyError(frame, "CMD: invalid name");
            return;
        }
        m_options.name =
            name.empty() ? m_options.board + " " + m_options.chipId.substr(m_options.chipId.size() - 4) : name;
        reply(frame, Kind::Data, asBytes(m_options.name));
        return;
    }
    case Command::GpioWrite:
        m_gpio[argument(1)] = argument(2) ? 1 : 0;
        reply(frame, Kind::Ok);
        return;
    case Command::GpioRead:
        answer.push_back(static_cast<std::uint8_t>(m_gpio[argument(1)]));
        reply(frame, Kind::Data, answer);
        return;
    case Command::PortGetDeviceType: {
        const auto type = state.portTypes.find(argument(1));
        appendBig(answer, type == state.portTypes.end() ? 0 : type->second, 2);
        reply(frame, Kind::Data, answer);
        return;
    }
    case Command::PortGetValue: {
        const auto value = std::ranges::find(state.portValues, argument(1), &LiveFrame::PortValue::port);
        if (value == state.portValues.end())
            appendFloat(answer, 0);
        else
            for (const float number : value->values)
                appendFloat(answer, number);
        reply(frame, Kind::Data, answer);
        return;
    }
    default:
        if (known)
        {
            reply(frame, Kind::Ok); // motors and lights: nothing to see
            return;
        }
        break;
    }
    replyError(frame, "CMD: unknown");
}

// ── MockTransport ────────────────────────────────────────────────────────────────────────

base::Result<> MockTransport::open(Callbacks callbacks, std::stop_token)
{
    if (!m_hub->attach())
        return base::fail(errors::kPortBusy, "The simulated hub has a connection already", {{"port", name()}});
    m_open = true;
    m_thread = std::jthread([this, callbacks = std::move(callbacks)](const std::stop_token& stop) {
        while (const std::optional<Bytes> bytes = m_hub->next(stop))
            callbacks.data(*bytes);
        if (stop.stop_requested())
            return;
        m_open = false;
        m_hub->detach();
        callbacks.lost();
    });
    return {};
}

void MockTransport::close()
{
    if (m_thread.joinable())
    {
        m_thread.request_stop();
        m_thread.join();
    }
    if (m_open.exchange(false))
        m_hub->detach();
}

base::Result<> MockTransport::write(ByteView bytes)
{
    if (!m_open)
        return base::fail(errors::kLost, "Not connected");
    m_hub->hostWrites(bytes, false);
    return {};
}

base::Result<> MockTransport::writeFast(ByteView bytes)
{
    if (!m_open)
        return base::fail(errors::kLost, "Not connected");
    m_hub->hostWrites(bytes, true);
    return {};
}

} // namespace b2op::device
