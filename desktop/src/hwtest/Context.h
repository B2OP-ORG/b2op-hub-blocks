#pragma once

#include "base/Result.h"
#include "device/Board.h"
#include "device/HubClient.h"
#include "hwtest/HardwareTests.h"

#include <fmt/format.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace b2op::hwtest
{

using Clock = std::chrono::steady_clock;

/// Ends a test. The only place in this program where errors are thrown: a test is a long list of
/// steps that make sense only if all before them worked.
struct Failure
{
    base::Error error;
    bool skipped = false;
};

/// Something is not as it should be; the detail says what.
inline constexpr const char* kUnexpected = "desktop.hwTests.problem.unexpected";

using Values = std::vector<std::pair<std::string, std::string>>;

/// What the tests work with: the hub, and everything it has reported.
class Context final : public device::HubListener
{
  public:
    explicit Context(HardwareTests& tests) : m_tests(tests) {}

    // ── For HardwareTests ────────────────────────────────────────────────────────────────

    /// Takes over the hub: stops its program and makes the folder for the tests.
    base::Result<> begin(device::HubClient& client, std::stop_token stop);
    /// Leaves the hub as it was. After this, the client is not used any more.
    void end();
    /// Same, when the tests go on later.
    void pause();
    /// After each test, whatever it did: stops its program, and with it motors and sounds. An
    /// error means that the hub cannot run anything else.
    base::Result<> tidy();
    bool isLost() const;
    /// Since the last call. Waits until the hub can be used again.
    bool hasRestarted();
    /// Until it answers, restarts or is lost, but not for ever.
    void waitForHub() { (void)answersWithin(std::chrono::seconds(15)); }
    /// What a test has asked for.
    HardwareTests::Next wanted = HardwareTests::Next::Finished;

    // ── The hub ──────────────────────────────────────────────────────────────────────────

    device::HubClient& hub() { return *m_client; }
    const device::BoardProfile& board() const { return m_board; }
    const std::stop_token& stop() const { return m_stop; }
    bool isSimulated() const;
    const Options& options() const { return m_tests.options(); }
    /// Folder for the tests.
    const std::string& folder() const { return m_folder; }
    std::string path(std::string_view name) const { return m_folder + "/" + std::string(name); }

    // ── Steps. All of them end the test if something goes wrong. ─────────────────────────

    template <class... Args>
    [[noreturn]] void fail(fmt::format_string<Args...> format, Args&&... args)
    {
        throw Failure{{kUnexpected, fmt::format(format, std::forward<Args>(args)...), {}}};
    }
    template <class... Args>
    void check(bool good, fmt::format_string<Args...> format, Args&&... args)
    {
        if (!good)
            fail(format, std::forward<Args>(args)...);
    }
    /// `reason` is a key below "desktop.hwTests.skip.".
    [[noreturn]] static void skip(std::string_view reason, Values values = {});

    template <class T>
    T need(base::Result<T> result)
    {
        if (!result)
            give(std::move(result.error()));
        if constexpr (!std::is_void_v<T>)
            return std::move(*result);
    }
    /// The hub has to refuse a request, and to say why.
    template <class T>
    std::string refused(const base::Result<T>& result, std::string_view what, std::string_view reason = {})
    {
        check(!result.has_value(), "{} was not refused", what);
        check(result.error().detail.contains(reason), "{}: \"{}\" instead of \"{}\"", what, result.error().detail,
              reason);
        return result.error().detail;
    }
    void sleep(std::chrono::milliseconds time);
    /// Waits until something is true that the hub reports.
    bool waitFor(const std::function<bool()>& condition, std::chrono::milliseconds limit);

    /// Runs several lines of Python in the console and returns what they print. At most about
    /// 1800 bytes: the hub takes only whole frames of 2 KiB.
    std::string python(std::string_view code, std::chrono::milliseconds limit = std::chrono::seconds(15));
    /// repr() of an expression.
    std::string value(std::string_view expression, std::chrono::milliseconds limit = std::chrono::seconds(10));
    /// Console input as the user types it. The error is the hub's.
    base::Result<> execute(std::string_view code, std::chrono::milliseconds limit = std::chrono::seconds(15));
    /// Whether the hub's Python has this, e.g. ("hub", "i2c").
    bool has(std::string_view module, std::string_view name);

    struct Ending
    {
        bool ok = false;
        std::string message;
        /// Everything it printed, up to its end.
        std::string output;
    };
    /// Uploads a program and starts it.
    void startProgram(std::string_view code);
    /// Waits until the running program prints this, and returns everything so far.
    std::string waitForOutput(std::string_view text, std::chrono::milliseconds limit = std::chrono::seconds(8));
    Ending waitForEnd(std::chrono::milliseconds limit = std::chrono::seconds(15));
    Ending runProgram(std::string_view code, std::chrono::milliseconds limit = std::chrono::seconds(15));
    /// For programs that check things themselves, with assert: they must end without an error.
    /// Returns what they print.
    std::string checkProgram(std::string_view code, std::chrono::milliseconds limit = std::chrono::seconds(15));
    /// Stops it and waits until the hub is ready for the next one.
    void stopProgram();

    // ── The person at the hub. A test that nobody answers is skipped. ────────────────────

    /// `question` is a key below "desktop.hwTests.ask.".
    void confirm(std::string_view question, Values values = {});
    void ready(std::string_view instruction, Values values = {});
    /// Waits until the hub notices what was asked for.
    void waitForUser(std::string_view instruction, Values values, const std::function<bool()>& done);

    // ── What the hub has reported ────────────────────────────────────────────────────────

    std::string takeOutput();
    std::string output() const;
    device::LiveFrame live() const;
    int liveMessages() const;
    void forgetLive();
    /// Paths of started programs and live sessions.
    std::vector<std::string> started() const;
    std::vector<Ending> ended() const;
    std::vector<device::RemoteEvent> remoteEvents() const;
    std::vector<device::NetEvent> netEvents() const;
    void forgetEvents();

    // ── For tests that build on each other ───────────────────────────────────────────────

    std::string bigContent;
    /// Two pins that the user has connected with a wire, and a third, free one.
    struct Wire
    {
        int from = 0;
        int to = 0;
        int other = -1;
    };
    std::optional<Wire> wire;
    /// Port of the motor that the user lets turn; 0xFF while there is none.
    std::optional<std::uint8_t> motorAllowed;
    float motorZero = 0;
    std::string nameBefore;

  private:
    void onOutput(device::OutputStream stream, std::string_view text) override;
    void onProgramStart(const std::string& path) override;
    void onProgramEnd(bool ok, const std::string& message) override;
    void onRemote(const device::RemoteEvent& event) override;
    void onNet(const device::NetEvent& event) override;
    void onLive(const device::LiveFrame& frame) override;
    void onRestart() override;
    void onLost() override;

    [[noreturn]] void give(base::Error error) const;
    /// Ends the test because of a Python error.
    [[noreturn]] void failed(std::string_view traceback);
    /// Without external memory, some things are simply too much for the hub.
    bool isSmall();
    void stopRunning();
    void removeFolder(const std::string& path);
    /// Waits until the hub accepts Python again after the end of a program.
    void settle();
    bool answersWithin(std::chrono::milliseconds limit);

    HardwareTests& m_tests;
    device::HubClient* m_client = nullptr;
    device::BoardProfile m_board;
    std::stop_token m_stop;
    std::string m_folder;
    /// The user's program, to start it again.
    std::optional<std::string> m_before;
    std::optional<bool> m_small;
    bool m_wasWatching = false;
    bool m_wasEchoing = false;

    mutable std::mutex m_mutex; // for everything below
    std::string m_output;
    std::vector<std::string> m_started;
    std::vector<Ending> m_ended;
    device::LiveFrame m_live;
    int m_liveMessages = 0;
    std::vector<device::RemoteEvent> m_remote;
    std::vector<device::NetEvent> m_net;
    bool m_restarted = false;
    bool m_lost = false;
};

} // namespace b2op::hwtest
