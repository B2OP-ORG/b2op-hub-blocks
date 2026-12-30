#pragma once

#include "device/Messages.h"
#include "device/Transport.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace b2op::device
{

/// A hub that exists only in memory, for tests and for working without hardware. Answers like
/// the firmware, and can misbehave on request. It keeps its files and settings between
/// connections. Ported from src/device/sim/mockHub.ts. Every function may be called from any
/// thread.
class MockHub
{
  public:
    struct Options
    {
        std::string name = "Mock Hub";
        std::string chipId = "000000000001";
        ProtocolVersion version{1, 9, 0};
        std::string board{kB2opHubModel};
        std::string firmware = "v1.1.0";
        std::map<std::string, std::string> files;
        /// Something to look at: changing live values, devices on the ports.
        bool animated = false;
    };
    explicit MockHub(Options options);

    /// What is wrong with the link or the hub. Takes effect at once.
    struct Faults
    {
        /// Both directions; 0 for no limit.
        std::size_t bytesPerSecond = 0;
        /// Breaks the link after the hub has sent this much.
        std::optional<std::size_t> breakAfter;
        /// Changes one byte in so many that the hub sends; 0 for none.
        std::size_t corruptEvery = 0;
        /// Every writeFast() disappears.
        bool loseFastWrites = false;
        /// Receives, but never answers.
        bool silent = false;
        /// HELLO without features and pins, whatever the version.
        bool withoutCaps = false;
        /// Pieces of a transfer come only when letTransfers() allows them.
        bool holdTransfers = false;
        /// Abort requests wait until this is off again.
        bool holdAborts = false;
        /// Sent again and again at the beginning of a connection, until the hub answers
        /// something: what a USB-serial converter does.
        Bytes replayed;
        /// Bluetooth's limit for one write; 0 if the system does not tell.
        std::size_t maxPayload = 182;
    };
    void setFaults(const Faults& faults);
    Faults faults() const;
    void letTransfers(std::size_t pieces);

    // ── What the hub knows ───────────────────────────────────────────────────────────────

    std::optional<std::string> file(const std::string& path) const;
    void setFile(const std::string& path, std::string content);
    std::vector<TrashItem> trash() const;
    /// Files a program on the hub has open.
    void setOpenFiles(std::set<std::string> paths);
    std::string name() const;
    /// As if new firmware had been written (HELLO says it from the next connection).
    void setFirmware(std::string version);
    bool isWatched() const;
    bool echoesBle() const;
    bool isRunning() const;
    std::optional<std::string> session() const;
    std::optional<std::uint64_t> clock() const;
    std::size_t transfersHeld() const;

    struct Slot
    {
        RemoteType type = RemoteType::Int;
        std::string name;
        RemoteValue value;
        bool ofProgram = false;
    };
    std::map<std::uint8_t, Slot> remoteSlots() const;

    /// Every frame that arrived.
    std::vector<Frame> received() const;
    /// The sizes of all writeFast() calls.
    std::vector<std::size_t> fastWrites() const;

    /// Output of the next program.
    void setOutput(std::string text);
    /// Answers EVAL requests. An exception's text is the hub's error.
    std::function<std::string(const std::string& expression)> evaluate;
    /// Replaces the small built-in Python, which only knows print("…").
    std::function<std::string(const std::string& code)> execute;

    // ── What the hub does on its own ─────────────────────────────────────────────────────

    /// Any frame, or garbage.
    void emit(Bytes bytes);
    void emit(Kind kind, ByteView payload) { emit(makeFrame(kind, kUnsolicited, 0, payload)); }
    /// Only while somebody watches.
    void emitLive(const LiveFrame& frame);
    void emitOutput(std::string_view text, bool error = false);
    /// remote.create_message() and remote.send(). False if the hub refuses.
    bool programCreates(std::uint8_t id, const std::string& name, RemoteType type);
    bool programSends(std::uint8_t id, const RemoteValue& value);
    void programEnds(bool ok = true, std::string_view message = {});
    /// As if it was switched off and on, but the link stays. Firmware before 1.7.1 does not
    /// tell.
    void restart(bool tells = true);
    /// The link breaks: switched off, out of range, unplugged.
    void breakLink();

    // ── For MockTransport ────────────────────────────────────────────────────────────────

    /// False if somebody else is connected.
    bool attach();
    void detach();
    void hostWrites(ByteView bytes, bool fast);
    /// Waits for the next bytes to the computer. Nothing after a stop request, a broken link
    /// or detach().
    std::optional<Bytes> next(const std::stop_token& stop);

  private:
    using Clock = std::chrono::steady_clock;

    struct Upload
    {
        std::uint8_t sequence;
        std::string path;
        std::string content;
        std::size_t size;
        std::size_t reported = 0;
        /// Pieces that came too early.
        std::map<std::size_t, std::string> early;
    };
    struct Download
    {
        std::uint8_t sequence;
        std::string content;
        std::size_t sent = 0;
    };

    /// A request of the trash that takes some time.
    struct TrashJob
    {
        std::uint8_t sequence;
        Frame request;
    };
    struct Trashed
    {
        TrashItem item;
        /// By what comes after the item's path: empty for a file itself, else "/…".
        std::map<std::string, std::string> files;
        std::set<std::string> folders;
    };

    // With the mutex locked:
    void handle(const Frame& frame);
    void send(Bytes frame) { m_out.push_back(std::move(frame)); }
    void reply(const Frame& request, Kind kind, ByteView payload = {});
    void replyError(const Frame& request, std::string_view text);
    void replyOkOr(const Frame& request, const std::optional<std::string>& error);
    Bytes helloPayload() const;
    bool isTransferring() const { return m_upload || m_download || m_trashJob; }
    void uploadPiece(const Frame& frame);
    void startProgram(const std::string& path);
    void endProgram(bool ok, std::string_view message);
    std::string runPython(const std::string& code) const;
    void endSession(bool ok);
    void abort(const Frame& frame);
    void store(const std::string& path, std::string content);
    std::vector<DirEntry> list(const std::string& path) const;
    void sendFolder(const Frame& frame);
    std::optional<std::string> remove(const std::string& path);
    bool isOpen(const std::string& path) const;
    void handleTrash(const Frame& frame);
    /// Does the job; the text of the answer, or of the error.
    std::expected<std::string, std::string> workOnTrash(const Frame& frame);
    std::optional<std::string> makeFolder(std::string path);
    std::optional<std::string> handleRemote(const Frame& frame);
    void handleLive(const Frame& frame);
    void handleCommand(const Frame& frame);
    void defineSlot(std::uint8_t id, RemoteType type, const std::string& name, bool ofProgram);
    LiveFrame snapshot() const;
    bool hasMinor(int minor) const { return m_options.version.minor >= minor; }
    /// Something that happens by itself, if it is time for it.
    bool step(Clock::time_point now);

    mutable std::mutex m_mutex;
    std::condition_variable_any m_changed;
    Options m_options;
    Faults m_faults;
    BoardCaps m_caps;
    std::map<std::string, std::string> m_files;
    std::set<std::string> m_folders;
    std::string m_output;
    bool m_attached = false;
    bool m_broken = false;
    bool m_replaying = false;
    FrameParser m_parser;
    std::deque<Bytes> m_out;
    std::size_t m_sent = 0;
    std::size_t m_piecesAllowed = 0;
    std::optional<Upload> m_upload;
    std::optional<Download> m_download;
    std::optional<TrashJob> m_trashJob;
    std::vector<Trashed> m_trash;
    int m_trashNumber = 0;
    std::set<std::string> m_openFiles;
    std::vector<Frame> m_heldAborts;
    /// A program that goes on until it is stopped.
    std::optional<std::string> m_program;
    int m_programStep = 0;
    Clock::time_point m_nextProgramStep;
    std::optional<std::string> m_session;
    bool m_watched = false;
    Clock::time_point m_nextAnimation;
    Clock::time_point m_started = Clock::now();
    bool m_bleEcho = false;
    std::optional<std::uint64_t> m_clock;
    std::map<std::uint8_t, int> m_gpio;
    std::map<std::uint8_t, Slot> m_slots;
    std::optional<std::uint8_t> m_lastRemoteSet;
    std::vector<Frame> m_received;
    std::vector<std::size_t> m_fastWrites;
};

class MockTransport final : public Transport
{
  public:
    explicit MockTransport(std::shared_ptr<MockHub> hub) : m_hub(std::move(hub)) {}
    ~MockTransport() override { close(); }

    LinkKind kind() const override { return LinkKind::Simulated; }
    std::string name() const override { return m_hub->name(); }
    base::Result<> open(Callbacks callbacks, std::stop_token stop) override;
    void close() override;
    base::Result<> write(ByteView bytes) override;
    bool hasFastWrite() const override { return true; }
    bool mayReplay() const override { return !m_hub->faults().replayed.empty(); }
    base::Result<> writeFast(ByteView bytes) override;
    std::size_t maxPayload() const override
    {
        const std::size_t told = m_maxPayload;
        return told ? told : m_hub->faults().maxPayload;
    }
    void setMaxPayload(std::size_t bytes) override { m_maxPayload = bytes; }

  private:
    std::shared_ptr<MockHub> m_hub;
    std::atomic<bool> m_open = false;
    std::atomic<std::size_t> m_maxPayload = 0;
    std::jthread m_thread;
};

} // namespace b2op::device
