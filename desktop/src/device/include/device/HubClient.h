#pragma once

#include "base/Result.h"
#include "device/Messages.h"
#include "device/Protocol.h"
#include "device/Transport.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace b2op::device
{

enum class OutputStream
{
    Output,
    Error,
};

/// What a hub reports on its own. Called from the transport's thread, which must not be held
/// up: no requests from here.
class HubListener
{
  public:
    virtual ~HubListener() = default;

    /// Output of the program. May end in the middle of a character.
    virtual void onOutput(OutputStream, std::string_view) {}
    virtual void onProgramStart(const std::string& /*path*/) {}
    /// `message` is the traceback, the name of the session, or empty.
    virtual void onProgramEnd(bool /*ok*/, const std::string& /*message*/) {}
    virtual void onRemote(const RemoteEvent&) {}
    virtual void onNet(const NetEvent&) {}
    virtual void onLive(const LiveFrame&) {}
    virtual void onEcho(const Frame&) {}
    /// The hub started again while the link stayed: it has forgotten what it was told, and runs
    /// no program.
    virtual void onRestart() {}
    /// The link broke. Nothing else is reported after this.
    virtual void onLost() {}
};

/// The hub protocol as ordinary functions that block until the hub has answered. Every
/// function may be called from any thread except the transport's, also at the same time:
/// answers find their way by number.
///
/// Without a sign of life from the hub for `timeout`, a request fails. Anything that arrives
/// counts, so a slow transfer is no problem. A stop request ends a transfer properly: the hub
/// is told, and the function returns when the hub has confirmed it.
class HubClient
{
  public:
    using Progress = std::function<void(std::size_t done, std::size_t total)>;

    HubClient(std::unique_ptr<Transport> transport, HubListener& listener);
    ~HubClient();
    HubClient(const HubClient&) = delete;
    HubClient& operator=(const HubClient&) = delete;

    /// Opens the link and gets to know the hub. On an error the link is closed again.
    base::Result<> connect(std::stop_token stop = {});
    /// The link alone, without a word to the hub. For tests.
    base::Result<> openLink(std::stop_token stop = {});

    struct Closing
    {
        bool stopProgram = false;
        /// For each of the last requests.
        std::chrono::milliseconds timeout = std::chrono::seconds(1);
    };
    /// Says goodbye and closes the link. Requests in other threads fail.
    void close(Closing closing);
    void close() { close(Closing{}); }

    const Transport& transport() const { return *m_transport; }
    /// After connect() this does not change.
    const Hello& hello() const { return m_hello; }
    /// Before the hub said hello, everything is allowed.
    bool supports(Kind kind) const;
    bool supports(Command command) const;
    bool supports(Capability capability) const;
    bool isProgramRunning() const { return m_running; }
    /// Path of the running program, or of the last one.
    std::string program() const;
    bool isWatching() const { return m_watching; }
    bool isEchoing() const { return m_echoing; }

    /// Lends the hub to somebody who does things with it that nobody else should see, such as
    /// the hardware tests. Until this is called with null, output, programs, messages and
    /// controller values are reported to the guest only; live values, restarts and the loss of
    /// the link to both. When it returns, the former guest is not called any more.
    void setGuest(HubListener* guest);

    // ── Requests ─────────────────────────────────────────────────────────────────────────

    base::Result<> ping();
    base::Result<Hello> requestHello();
    base::Result<std::size_t> requestMtu();

    base::Result<> run(std::string_view path);
    base::Result<> stopProgram();
    /// Without waiting for the answer.
    base::Result<> stopProgramNow();
    /// Runs Python code as in an interactive session. What it prints comes as output. Waits
    /// as long as it takes; the code goes on after a stop request, see stopProgram().
    base::Result<> execute(std::string_view code, std::stop_token stop = {});
    /// One expression; returns its repr().
    base::Result<std::string> evaluate(std::string_view expression, std::stop_token stop = {});

    /// Without the hub's trash folders.
    base::Result<std::vector<DirEntry>> listFolder(std::string_view path);
    base::Result<Bytes> readFile(std::string_view path, std::stop_token stop = {}, const Progress& progress = {});
    base::Result<> writeFile(std::string_view path, ByteView content, std::stop_token stop = {},
                             const Progress& progress = {});
    base::Result<> move(std::string_view from, std::string_view to);
    base::Result<> copy(std::string_view from, std::string_view to, std::stop_token stop = {});
    /// A file or an empty folder, also with firmware that cannot remove folders on the card.
    base::Result<> remove(std::string_view path);
    /// With all folders above it.
    base::Result<> makeFolder(std::string_view path);

    // The trash: Kind::Trash says whether the hub has one.
    /// A file, or a folder with everything in it. Returns the item's id.
    base::Result<std::string> moveToTrash(std::string_view path, std::stop_token stop = {},
                                          const Progress& progress = {});
    /// The oldest items first.
    base::Result<std::vector<TrashItem>> listTrash();
    /// Back to where it was, or to `path`, but never over something else: kNameTaken. Returns
    /// the path.
    base::Result<std::string> restoreFromTrash(std::string_view id, std::string_view path = {},
                                               std::stop_token stop = {}, const Progress& progress = {});
    /// For good.
    base::Result<> deleteFromTrash(std::string_view id);
    /// All items, for good. What is deleted when it is stopped stays deleted.
    base::Result<> emptyTrash(std::stop_token stop = {});

    /// Ends all transfers of this link.
    base::Result<> abortTransfers();

    /// Hardware command with its arguments. Returns the data of the answer, if any.
    base::Result<Bytes> command(ByteView payload);
    base::Result<> watchLive(bool on);
    base::Result<> beginSession(std::string_view name);
    base::Result<> endSession(bool ok = true, std::string_view message = {});
    /// Copies of the Bluetooth traffic on this USB link. Returns the state after it.
    base::Result<bool> setBleEcho(bool on);

    base::Result<> remoteDefine(const std::vector<RemoteDefinition>& definitions);
    /// Waits for the hub's confirmation.
    base::Result<> remoteSet(const std::vector<RemoteEntry>& values);
    /// For values that change all the time: no confirmation, and a late one is dropped.
    base::Result<> remoteStream(const std::vector<RemoteEntry>& values);
    /// No ids: all controls.
    base::Result<> remoteClear(const std::vector<std::uint8_t>& ids = {});

    /// For tests.
    void setTimeout(std::chrono::milliseconds timeout) { m_timeout = timeout; }
    static constexpr std::chrono::milliseconds kTimeout{3000};

  private:
    using Clock = std::chrono::steady_clock;

    /// A request that waits for its answer: receives every frame with its number.
    class Exchange
    {
      public:
        Exchange(HubClient& client, Kind kind);
        ~Exchange();
        Exchange(const Exchange&) = delete;
        Exchange& operator=(const Exchange&) = delete;

        HubClient& client;
        const Kind kind;
        std::uint8_t sequence = 0;
        /// What a started program is called.
        std::string path;
        std::deque<Frame> frames;
        Clock::time_point started;
    };
    /// The hub does one transfer at a time for each link; the others wait here.
    class Transfer;

    base::Result<> checkSupport(Kind kind) const;
    base::Result<> send(Kind kind, std::uint8_t sequence, std::uint8_t flags, ByteView payload, bool fast = false);
    /// The next frame for the request. `forever` for requests that may take any time.
    base::Result<Frame> wait(Exchange& exchange, const std::stop_token& stop = {}, bool forever = false);
    /// A frame that is already there.
    std::optional<Frame> take(Exchange& exchange);
    /// Request with a single answer, which is Ok or Data.
    base::Result<Bytes> request(Kind kind, ByteView payload = {}, std::uint8_t flags = 0,
                                const std::stop_token& stop = {}, bool forever = false);
    base::Result<> requestOk(Kind kind, ByteView payload = {});
    /// Ends a transfer that went wrong here, or because of a stop request. Returns the error
    /// to give back. `last` gets the frame that ended it: Ok if it was too late.
    std::unexpected<base::Error> abandon(Exchange& exchange, base::Error error, std::optional<Frame>* last = nullptr);
    /// Work that takes the hub some time, with the text of its answer.
    base::Result<std::string> longRequest(Kind kind, ByteView payload, const std::stop_token& stop,
                                          const Progress& progress = {});
    base::Result<Bytes> download(std::string_view path, const std::stop_token& stop, const Progress& progress);
    base::Result<> upload(std::string_view path, ByteView content, const std::stop_token& stop,
                          const Progress& progress, bool fast);

    void received(ByteView bytes);
    void dispatch(const Frame& frame);
    void linkLost();
    void programStarted(const std::string& path);
    void programEnded(bool ok, const std::string& message);
    void handleRemote(const RemoteEvent& event);
    /// Calls the listener, the guest, or both.
    template <class... Parameters, class... Arguments>
    void tell(bool both, void (HubListener::*what)(Parameters...), const Arguments&... arguments);
    base::Result<> handshake(const std::stop_token& stop);

    std::unique_ptr<Transport> m_transport;
    HubListener& m_listener;
    std::mutex m_visiting; // the guest
    HubListener* m_guest = nullptr;
    std::atomic<std::chrono::milliseconds> m_timeout{kTimeout};

    /// Transport thread only.
    FrameParser m_parser;
    unsigned m_frame = 0;
    Clock::time_point m_frameStarted;

    Hello m_hello;
    std::atomic<const Features*> m_features = nullptr;
    std::atomic<bool> m_greeted = false;
    /// What arrives is from now, see Transport::mayReplay().
    std::atomic<bool> m_current = true;
    std::atomic<bool> m_running = false;
    std::atomic<bool> m_watching = false;
    std::atomic<bool> m_echoing = false;
    std::atomic<bool> m_fastWritesWork = true;

    std::mutex m_writing;
    mutable std::mutex m_ending; // start and end of programs
    std::string m_program;

    std::mutex m_mutex; // for everything below
    std::condition_variable_any m_changed;
    std::map<std::uint8_t, Exchange*> m_exchanges;
    /// Starts anywhere, so that an old answer is not taken for one to our first request.
    std::uint8_t m_nextSequence = static_cast<std::uint8_t>(std::random_device{}() % kUnsolicited);
    Clock::time_point m_heard;
    bool m_open = false;
    bool m_transferring = false;
    RemoteTypes m_controlTypes;
    RemoteTypes m_messageTypes;
};

} // namespace b2op::device
