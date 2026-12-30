#pragma once

#include "base/Result.h"
#include "device/HubClient.h"

#include <condition_variable>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace b2op::hwtest
{

class Context;
struct Test;

/// Beginning of the translation keys of all texts. A group's title is "<group>.title", a test
/// is "<group>.<name>".
inline constexpr std::string_view kTexts = "desktop.hwTests.";

struct Options
{
    /// Also tests that need somebody at the hub: to press buttons, look and listen, plug
    /// something in. Motors and pins are only used here.
    bool interactive = false;
    /// Also tests that break the connection and restart the hub.
    bool restart = false;
    /// Only these groups ("files") and tests ("files.upload"); empty for all.
    std::set<std::string, std::less<>> only;
    /// The app's folder of stubs, to compare the hub's Python modules with.
    std::filesystem::path stubs;
};

enum class State
{
    Waiting,
    Running,
    Passed,
    Failed,
    /// Does not apply to this hub, or somebody chose to leave it out.
    Skipped,
};

struct Entry
{
    std::string group;
    std::string name;
    State state = State::Waiting;
    double seconds = 0;
    /// What was measured, in technical English.
    std::string note;
    /// Why it failed or was skipped.
    std::optional<base::Error> problem;
};

/// Something for the person at the hub.
struct Question
{
    enum class Kind
    {
        /// Is it so?
        YesNo,
        /// Tell me when you are ready.
        Continue,
        /// The test notices by itself when it is done.
        Wait,
    };
    /// Different for every question.
    int number = 0;
    Kind kind = Kind::YesNo;
    /// A translated sentence, see i18n::tr(Error).
    base::Error text;
};
/// Why a test failed or was skipped, with the technical detail where it helps. Main thread only.
std::string describe(const base::Error& problem);

enum class Answer
{
    Yes,
    No,
    Skip,
};

/// Tries everything a hub can do, one test after the other. It stops the program that runs on
/// the hub and starts it again at the end, and works in a folder of its own that it deletes.
///
/// run() belongs to a thread that may be held up; all other functions may be called from any
/// thread.
class HardwareTests
{
  public:
    explicit HardwareTests(Options options);
    ~HardwareTests();
    HardwareTests(const HardwareTests&) = delete;
    HardwareTests& operator=(const HardwareTests&) = delete;

    enum class Next
    {
        /// The end.
        Finished,
        /// The connection broke. Connect the hub again and call run() with the new client.
        Reconnect,
        /// Same, but the connection is still there and has to be closed first.
        Disconnect,
    };
    /// Goes on where the last call ended. A stop request ends the tests; what they left on the
    /// hub is cleaned up before this returns.
    Next run(device::HubClient& client, const std::stop_token& stop);
    /// The link of the running tests has broken. The end of a session looks the same otherwise.
    bool hasLostHub() const;
    /// Instead of run(): the hub has not come back.
    void giveUp(const base::Error& error);
    /// Once they are finished: gets some tests ready for another run(), and those that have to
    /// run before them. The results of all others stay.
    void again(std::set<std::size_t> indices);

    const Options& options() const { return m_options; }
    std::vector<Entry> entries() const;
    /// How many entries are in this state.
    int count(State state) const;
    struct Progress
    {
        int done = 0;
        int total = 0;
    };
    /// Of the tests of this run.
    Progress progress() const;
    /// The hub has been cleaned up, too.
    bool isFinished() const;
    /// Why they ended before the last test, if they did.
    std::optional<base::Error> ending() const;

    std::optional<Question> question() const;
    /// Ignored if the question has gone in the meantime.
    void answer(int question, Answer answer);

    /// Something looks different now. Called from the thread of run(). Set it before.
    std::function<void()> changed;

    /// All results as text. Main thread only, like all translations.
    std::string report() const;

  private:
    friend class Context;

    std::optional<std::size_t> nextIndex() const;
    void runOne(Context& context, std::size_t index);
    void update(std::size_t index, const std::function<void(Entry& entry)>& change);
    void skipRest(const base::Error& why);
    void finish();
    void notify() const;
    /// Shows a question and waits for the answer, or until `done` is true, which counts as Yes.
    Answer ask(Question::Kind kind, base::Error text, const std::function<bool()>& done, const std::stop_token& stop);

    const Options m_options;
    std::vector<const Test*> m_tests;
    /// Lives as long as the tests: it remembers what they need over a lost connection.
    std::unique_ptr<Context> m_context;
    /// Times that the hub has gone or restarted although nobody asked for it.
    int m_crashes = 0;

    mutable std::mutex m_mutex; // for everything below
    std::condition_variable_any m_answered;
    std::vector<Entry> m_entries;
    int m_total = 0;
    std::string m_hub;
    std::optional<Question> m_question;
    std::optional<Answer> m_answer;
    int m_questions = 0;
    bool m_finished = false;
    std::optional<base::Error> m_ending;
};

} // namespace b2op::hwtest
