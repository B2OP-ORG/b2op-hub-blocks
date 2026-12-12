#include "hwtest/HardwareTests.h"

#include "Context.h"
#include "TestList.h"
#include "base/BuildInfo.h"
#include "base/Log.h"
#include "device/ErrorKeys.h"
#include "i18n/Translations.h"

#include <algorithm>
#include <exception>

namespace b2op::hwtest
{

using namespace std::chrono_literals;
namespace errors = device::errors;

namespace
{

constexpr const char* kCrashed = "desktop.hwTests.problem.crashed";
constexpr const char* kStuck = "desktop.hwTests.problem.stuck";
/// After this many, the hub is not worth the time.
constexpr int kMaxCrashes = 3;

double secondsSince(Clock::time_point start)
{
    return std::chrono::duration<double>(Clock::now() - start).count();
}

/// Adds the tests without which the chosen ones make no sense.
void addNeeded(const std::vector<const Test*>& tests, std::set<std::size_t>& chosen)
{
    for (std::size_t i = tests.size(); i-- > 0;)
    {
        const Test& test = *tests[i];
        if (!test.needs.after || !chosen.contains(i))
            continue;
        for (std::size_t before = 0; before < i; ++before)
        {
            if (std::string_view(tests[before]->group) == test.group &&
                std::string_view(tests[before]->name) == test.needs.after)
                chosen.insert(before);
        }
    }
}

} // namespace

HardwareTests::HardwareTests(Options options)
    : m_options(std::move(options)), m_context(std::make_unique<Context>(*this))
{
    std::vector<const Test*> all;
    std::set<std::size_t> chosen;
    for (const std::span<const Test> part :
         {connectionTests(), fileTests(), projectTests(), programTests(), pythonTests(), liveTests(), hubTests(), partTests(),
          portTests(), pinTests(), restartTests(), radioTests()})
    {
        for (const Test& test : part)
        {
            if ((test.needs.user && !m_options.interactive) || (test.needs.restart && !m_options.restart))
                continue;
            if (m_options.only.empty() || m_options.only.contains(std::string_view(test.group)) ||
                m_options.only.contains(fmt::format("{}.{}", test.group, test.name)))
                chosen.insert(all.size());
            all.push_back(&test);
        }
    }
    addNeeded(all, chosen);
    for (const std::size_t index : chosen)
    {
        const Test& test = *all[index];
        m_tests.push_back(&test);
        m_entries.push_back({.group = test.group, .name = test.name});
    }
    m_total = static_cast<int>(m_tests.size());
}

HardwareTests::~HardwareTests() = default;

void HardwareTests::again(std::set<std::size_t> indices)
{
    addNeeded(m_tests, indices);
    // Nothing of what was true in the last run has to be true now.
    m_context = std::make_unique<Context>(*this);
    m_crashes = 0;
    const std::lock_guard lock(m_mutex);
    for (const std::size_t index : indices)
        m_entries[index] = {.group = m_tests[index]->group, .name = m_tests[index]->name};
    m_total = static_cast<int>(indices.size());
    m_finished = false;
    m_ending.reset();
}

std::optional<std::size_t> HardwareTests::nextIndex() const
{
    const std::lock_guard lock(m_mutex);
    const auto next = std::ranges::find(m_entries, State::Waiting, &Entry::state);
    if (next == m_entries.end())
        return std::nullopt;
    return static_cast<std::size_t>(next - m_entries.begin());
}

HardwareTests::Next HardwareTests::run(device::HubClient& client, const std::stop_token& stop)
{
    {
        const device::Hello& hello = client.hello();
        const std::lock_guard lock(m_mutex);
        m_hub = fmt::format("{} ({}), {} {}, firmware {}, protocol {}", hello.deviceName, hello.chipId, hello.boardName,
                            hello.boardVersion, hello.firmware, hello.version.toString());
    }
    Context& context = *m_context;
    for (int attempt = 0;; ++attempt)
    {
        const base::Result<> ready = context.begin(client, stop);
        if (ready)
            break;
        const bool lost = context.isLost();
        const bool restarted = !lost && context.hasRestarted();
        context.pause();
        if (!lost && !restarted && attempt == 0)
            continue; // the hub may just have been busy with its start
        if ((!lost && !restarted) || ++m_crashes >= kMaxCrashes)
        {
            skipRest(ready.error());
            finish();
            return Next::Finished;
        }
        if (lost)
            return Next::Reconnect;
    }
    for (std::optional<std::size_t> next; !stop.stop_requested() && (next = nextIndex());)
    {
        const std::size_t index = *next;
        runOne(context, index);
        if (stop.stop_requested())
            break;
        // A test may want to see for itself how the hub comes back, and is called again then.
        if (context.wanted != Next::Finished)
        {
            const Next wanted = context.wanted;
            context.pause();
            return wanted;
        }
        {
            // After a crash it takes a while until the link is lost or the hub is there again.
            const std::optional<base::Error> problem = entries()[index].problem;
            if (problem && problem->key == errors::kNoAnswer)
                context.waitForHub();
        }
        const bool restarted = context.hasRestarted();
        if (restarted || context.isLost())
        {
            ++m_crashes;
            update(index, [&](Entry& entry) {
                entry.state = State::Failed;
                const std::string detail = entry.problem ? entry.problem->detail : std::string();
                entry.problem = base::Error{restarted ? kCrashed : errors::kLost, detail, {}};
            });
            if (m_crashes >= kMaxCrashes)
            {
                skipRest({"desktop.hwTests.problem.tooOften", {}, {}});
                break;
            }
            if (context.isLost())
            {
                context.pause();
                return Next::Reconnect;
            }
            // The link has survived, but nothing else.
            context.pause();
            if (const base::Result<> again = context.begin(client, stop); !again)
            {
                skipRest(again.error());
                break;
            }
            continue;
        }
        if (const base::Result<> tidied = context.tidy(); !tidied && !context.isLost())
        {
            skipRest({kStuck, tidied.error().detail, {}});
            break;
        }
        // Two pings without an answer take six seconds: more than any hub that works.
        if (!client.ping() && !client.ping() && !context.isLost())
        {
            const base::Error silent{errors::kNoAnswer, "No answer to PING", {}};
            update(index, [&](Entry& entry) {
                entry.state = State::Failed;
                entry.problem = silent;
            });
            skipRest(silent);
            break;
        }
    }
    if (stop.stop_requested())
        skipRest({errors::kCancelled, "Cancelled", {}});
    notify();
    context.end();
    finish();
    return Next::Finished;
}

void HardwareTests::runOne(Context& context, std::size_t index)
{
    const Test& test = *m_tests[index];
    update(index, [](Entry& entry) { entry.state = State::Running; });
    const Clock::time_point start = Clock::now();
    Entry result{.state = State::Passed};
    try
    {
        if (test.needs.python && context.isSimulated())
            Context::skip("simulated");
        if (test.needs.feature && !context.board().has(test.needs.feature))
            Context::skip("noPart");
        result.note = test.run(context);
    }
    catch (const Failure& failure)
    {
        const bool cancelled = errors::isCancelled(failure.error);
        result.state = failure.skipped || cancelled ? State::Skipped : State::Failed;
        result.problem = failure.error;
        // Whatever it wanted has not worked.
        context.wanted = Next::Finished;
    }
    catch (const std::exception& error)
    {
        result.state = State::Failed;
        result.problem = base::Error{kUnexpected, error.what(), {}};
        context.wanted = Next::Finished;
    }
    if (result.state == State::Failed)
        base::log::info("Hardware test {}.{} failed: {}", test.group, test.name, result.problem->detail);
    update(index, [&](Entry& entry) {
        entry.state = result.state;
        entry.seconds = secondsSince(start);
        entry.note = result.note;
        entry.problem = result.problem;
    });
}

bool HardwareTests::hasLostHub() const
{
    return m_context->isLost();
}

void HardwareTests::giveUp(const base::Error& error)
{
    skipRest(error);
    finish();
}

void HardwareTests::skipRest(const base::Error& why)
{
    const std::lock_guard lock(m_mutex);
    for (Entry& entry : m_entries)
    {
        if (entry.state != State::Waiting && entry.state != State::Running)
            continue;
        entry.state = State::Skipped;
        entry.problem = why;
    }
    m_question.reset();
    m_ending = why;
}

void HardwareTests::finish()
{
    {
        const std::lock_guard lock(m_mutex);
        m_finished = true;
    }
    notify();
}

void HardwareTests::update(std::size_t index, const std::function<void(Entry&)>& change)
{
    {
        const std::lock_guard lock(m_mutex);
        change(m_entries[index]);
    }
    notify();
}

void HardwareTests::notify() const
{
    if (changed)
        changed();
}

Answer HardwareTests::ask(Question::Kind kind, base::Error text, const std::function<bool()>& done,
                          const std::stop_token& stop)
{
    {
        const std::lock_guard lock(m_mutex);
        m_question = Question{++m_questions, kind, std::move(text)};
        m_answer.reset();
    }
    notify();
    Answer answer = Answer::Yes;
    while (!done())
    {
        std::unique_lock lock(m_mutex);
        if (m_answered.wait_for(lock, stop, 30ms, [&] { return m_answer.has_value(); }))
        {
            answer = *m_answer;
            break;
        }
        if (stop.stop_requested())
        {
            answer = Answer::Skip;
            break;
        }
    }
    {
        const std::lock_guard lock(m_mutex);
        m_question.reset();
    }
    notify();
    if (stop.stop_requested())
        throw Failure{{errors::kCancelled, "Cancelled", {}}, true};
    return answer;
}

void HardwareTests::answer(int question, Answer answer)
{
    {
        const std::lock_guard lock(m_mutex);
        if (!m_question || m_question->number != question)
            return;
        m_answer = answer;
    }
    m_answered.notify_all();
}

std::optional<Question> HardwareTests::question() const
{
    const std::lock_guard lock(m_mutex);
    return m_question;
}

std::vector<Entry> HardwareTests::entries() const
{
    const std::lock_guard lock(m_mutex);
    return m_entries;
}

int HardwareTests::count(State state) const
{
    const std::lock_guard lock(m_mutex);
    return static_cast<int>(std::ranges::count(m_entries, state, &Entry::state));
}

HardwareTests::Progress HardwareTests::progress() const
{
    return {m_total - count(State::Waiting) - count(State::Running), m_total};
}

std::optional<base::Error> HardwareTests::ending() const
{
    const std::lock_guard lock(m_mutex);
    return m_ending;
}

bool HardwareTests::isFinished() const
{
    const std::lock_guard lock(m_mutex);
    return m_finished;
}

std::string HardwareTests::report() const
{
    const std::string prefix(kTexts);
    std::string text;
    {
        const std::lock_guard lock(m_mutex);
        text = fmt::format("{}\nB2OP Hub Editor {}\n", m_hub, base::appVersion());
        if (m_ending)
            text += describe(*m_ending) + "\n";
    }
    std::string group;
    for (const Entry& entry : entries())
    {
        if (entry.group != group)
        {
            group = entry.group;
            text += "\n" + i18n::tr(prefix + group + ".title") + "\n";
        }
        constexpr const char* words[] = {"waiting", "running", "passed", "failed", "skipped"};
        text += fmt::format("  {:<10}{} ({:.1f} s)", i18n::tr(prefix + "state." + words[static_cast<int>(entry.state)]),
                            i18n::tr(prefix + entry.group + "." + entry.name), entry.seconds);
        if (entry.problem)
            text += ": " + describe(*entry.problem);
        else if (!entry.note.empty())
            text += ": " + entry.note;
        text += "\n";
    }
    return text;
}

std::string describe(const base::Error& problem)
{
    // A skipped test or an answer needs no more words. What the hub has said is in both.
    const std::string sentence = i18n::tr(problem);
    if (problem.key == kUnexpected)
        return problem.detail;
    if (problem.detail.empty() || problem.key.starts_with("desktop.hwTests.skip.") ||
        problem.key == "desktop.hwTests.problem.saidNo" || problem.key == errors::kHub || errors::isCancelled(problem))
        return sentence;
    return sentence + " (" + problem.detail + ")";
}

} // namespace b2op::hwtest
