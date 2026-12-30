#include "HardwareTestDialog.h"

#include "device/ErrorKeys.h"
#include "i18n/Translations.h"
#include "ui/FramePacer.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/RichText.h"
#include "ui/Widgets.h"

#include <fmt/format.h>
#include <imgui_internal.h>

#include <algorithm>

namespace b2op::ui
{

using namespace std::chrono_literals;
using device::Session;
using hwtest::HardwareTests;
using hwtest::State;
using i18n::tr;

namespace
{

/// A restart takes a few seconds, and over Bluetooth it takes longer until the hub is found.
constexpr auto kReturnLimit = 75s;
/// The system keeps a Bluetooth connection for a moment after it was closed.
constexpr auto kRest = 3s;
constexpr auto kRetry = 5s;

/// A button at the right edge of a row that was just drawn, while the mouse is over it.
struct HoverRow
{
    ImVec2 start = ImGui::GetCursorScreenPos();
    float right = start.x + ImGui::GetContentRegionAvail().x;

    /// Whether the mouse is on the first line, or down to the current position.
    bool isHovered(bool firstLine) const
    {
        const float gap = ImGui::GetStyle().ItemSpacing.y / 2;
        const float bottom =
            firstLine ? start.y + ImGui::GetTextLineHeight() + gap : ImGui::GetCursorScreenPos().y - gap;
        return ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
               ImGui::IsMouseHoveringRect({start.x, start.y - gap}, {right, bottom});
    }
    bool button(const char* icon, const std::string& tip) const
    {
        if (!isHovered(false))
            return false;
        const ImVec2 after = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos({right - iconButtonWidth(), start.y + ImGui::GetTextLineHeight() / 2 - px(12)});
        const bool pressed = iconButton("again", icon, tip);
        // The empty item ends where the row did, so nothing below it moves.
        ImGui::SetCursorScreenPos({after.x, after.y - ImGui::GetStyle().ItemSpacing.y});
        ImGui::Dummy({0, 0});
        return pressed;
    }
};

} // namespace

HardwareTestDialog::~HardwareTestDialog()
{
    m_stop.request_stop();
}

void HardwareTestDialog::open(const std::string& key)
{
    if (m_open)
        return;
    // Another hub may still be busy with the end of its tests. Then that is what there is to see.
    if (m_phase == Phase::Idle && m_key != key)
    {
        m_key = key;
        m_tests.reset();
    }
    m_name = m_ui.manager.label(m_key);
    m_open = true;
    m_shown = -1;
    m_ui.dialogs.custom(
        tr("desktop.hwTests.title", {{"device", m_name}}), 660, [this] { return draw(); },
        [this] {
            m_open = false;
            stop();
        });
}

// ── The run ──────────────────────────────────────────────────────────────────────────────

bool HardwareTestDialog::canStart() const
{
    return m_phase == Phase::Idle && m_ui.manager.find(m_key) != nullptr;
}

void HardwareTestDialog::start()
{
    if (!canStart())
        return;
    m_stop = {};
    m_shown = -1;
    m_options.stubs = resourcesPath() / "stubs";
    m_tests = std::make_shared<HardwareTests>(m_options);
    // An empty job is enough to wake the window.
    m_tests->changed = [&queue = m_ui.queue] { queue.post([] {}); };
    go(*m_ui.manager.find(m_key));
}

void HardwareTestDialog::startAgain(std::set<std::size_t> indices)
{
    if (!canStart() || indices.empty())
        return;
    m_stop = {};
    m_shown = -1;
    m_tests->again(std::move(indices));
    go(*m_ui.manager.find(m_key));
}

void HardwareTestDialog::startAgain(std::initializer_list<State> states)
{
    std::set<std::size_t> indices;
    const std::vector<hwtest::Entry> entries = m_tests->entries();
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        if (std::ranges::find(states, entries[i].state) != states.end())
            indices.insert(i);
    }
    startAgain(std::move(indices));
}

void HardwareTestDialog::stop()
{
    if (m_phase != Phase::Idle)
        m_stop.request_stop();
}

void HardwareTestDialog::go(Session& session)
{
    m_phase = Phase::Testing;
    m_session = session.number();
    session.run<HardwareTests::Next>(
        [tests = m_tests, stop = m_stop](device::HubClient& client, const std::stop_token& ending) mutable {
            // The session also ends when the link breaks, and the tests can go on after that.
            const std::stop_callback ended(ending, [&] {
                if (!tests->hasLostHub())
                    stop.request_stop();
            });
            return base::Result<HardwareTests::Next>(tests->run(client, stop.get_token()));
        },
        [self = std::weak_ptr(m_self)](const base::Result<HardwareTests::Next>& next) {
            if (const auto alive = self.lock())
                (*alive)->went(next);
        },
        {Session::Lane::Commands, Session::Activity::Busy});
}

void HardwareTestDialog::went(const base::Result<HardwareTests::Next>& next)
{
    if (!next)
        m_tests->giveUp(next.error());
    if (!next || *next == HardwareTests::Next::Finished)
    {
        m_phase = Phase::Idle;
        return;
    }
    m_phase = Phase::Closing;
    m_deadline = Clock::now() + kReturnLimit;
    if (*next == HardwareTests::Next::Disconnect)
        m_ui.manager.disconnect(m_key);
}

void HardwareTestDialog::update()
{
    if (m_phase != Phase::Closing && m_phase != Phase::Connecting)
        return;
    wantFrameIn(0.2);
    device::DeviceManager& manager = m_ui.manager;
    Session* session = manager.find(m_key);
    const bool isNew = session && session->number() != m_session;
    if (m_phase == Phase::Closing && (!session || isNew))
    {
        m_phase = Phase::Connecting;
        m_tryAt = Clock::now() + kRest;
    }
    if (m_phase == Phase::Connecting && isNew)
    {
        // Also after a stop request: there is something to clean up.
        manager.clearConnectError();
        go(*session);
        return;
    }
    if (Clock::now() > m_deadline)
    {
        m_tests->giveUp(base::fail(device::errors::kHubNotFound, "The hub has not come back").error());
        m_phase = Phase::Idle;
        return;
    }
    // Usually it connects by itself, but not if the settings or the tests do not want that.
    if (m_phase == Phase::Connecting && Clock::now() > m_tryAt && !manager.isAwaited(m_key) &&
        manager.connecting() == 0)
    {
        m_tryAt = Clock::now() + kRetry;
        (void)manager.reconnect(m_key);
    }
}

// ── The dialog ───────────────────────────────────────────────────────────────────────────

bool HardwareTestDialog::draw()
{
    if (m_phase == Phase::Idle)
        drawOptions();
    if (m_tests)
    {
        drawResults();
        drawQuestion();
    }
    return drawButtons();
}

void HardwareTestDialog::drawOptions()
{
    if (!m_tests)
        helpText(tr("desktop.hwTests.intro"));
    ImGui::Dummy({0, px(2)});
    const auto option = [](const char* key, const char* help, bool& value) {
        checkField((tr(key) + "##" + key).c_str(), value);
        const float indent = ImGui::GetFrameHeight() + px(2);
        ImGui::Indent(indent);
        helpText(tr(help));
        ImGui::Unindent(indent);
        ImGui::Dummy({0, px(2)});
    };
    option("desktop.hwTests.withUser", "desktop.hwTests.withUserHelp", m_options.interactive);
    option("desktop.hwTests.withRestart", "desktop.hwTests.withRestartHelp", m_options.restart);
}

void HardwareTestDialog::drawResults()
{
    const std::vector<hwtest::Entry> entries = m_tests->entries();
    const auto count = [&](State state) {
        return static_cast<int>(std::ranges::count(entries, state, &hwtest::Entry::state));
    };
    const int failed = count(State::Failed);
    const HardwareTests::Progress progress = m_tests->progress();
    // While the mouse is over a test or a title, a button there runs it again.
    const bool again = canStart() && m_tests->isFinished();
    std::set<std::size_t> chosen;
    const auto running = std::ranges::find(entries, State::Running, &hwtest::Entry::state);
    const int current = running == entries.end() ? -1 : static_cast<int>(running - entries.begin());

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(10), px(6)});
    ImGui::BeginChild("results", {0, std::min(px(360), ImGui::GetMainViewport()->WorkSize.y * 0.45f)},
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened);
    ImGui::PopStyleVar();
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        const hwtest::Entry& entry = entries[i];
        if (i == 0 || entries[i - 1].group != entry.group)
        {
            if (i > 0)
                ImGui::Dummy({0, px(4)});
            const HoverRow row;
            sectionTitle(tr(std::string(hwtest::kTexts) + entry.group + ".title"));
            ImGui::PushID(entry.group.c_str());
            if (again && row.button(icons::kRotateCw, tr("desktop.hwTests.againGroup")))
            {
                for (std::size_t k = i; k < entries.size() && entries[k].group == entry.group; ++k)
                    chosen.insert(k);
            }
            ImGui::PopID();
        }
        const HoverRow row;
        const float space = again && row.isHovered(true) ? iconButtonWidth() + px(4) : 0;
        drawEntry(entry, space);
        // A single test that runs again is usually in sight already.
        const bool inSight = progress.total < static_cast<int>(entries.size()) && ImGui::IsItemVisible();
        if (static_cast<int>(i) == current && m_shown != current && !inSight)
            ImGui::SetScrollHereY(0.7f);
        ImGui::PushID(static_cast<int>(i));
        if (again && row.button(icons::kRotateCw, tr("desktop.hwTests.againTest")))
            chosen.insert(i);
        ImGui::PopID();
    }
    m_shown = current;
    ImGui::EndChild();

    ImGui::Dummy({0, px(1)});
    const float fraction =
        progress.total == 0 ? 0 : static_cast<float>(progress.done) / static_cast<float>(progress.total);
    progressBar(fraction, ImGui::GetContentRegionAvail().x);
    if (m_tests->isFinished())
    {
        std::string summary = tr("desktop.hwTests.passed", {{"count", count(State::Passed)}});
        for (const auto& [key, number] :
             {std::pair("desktop.hwTests.failed", failed), std::pair("desktop.hwTests.skipped", count(State::Skipped))})
        {
            if (number > 0)
                summary += " · " + tr(key, {{"count", number}});
        }
        const std::optional<base::Error> ending = m_tests->ending();
        if (ending && !device::errors::isCancelled(*ending))
            warningBox(hwtest::describe(*ending));
        if (failed == 0 && !ending)
            summary = tr("desktop.hwTests.allGood") + " " + summary;
        richText(summary, {.colour = failed > 0 ? palette().danger : ending ? palette().dimText : palette().okText});
        startAgain(std::move(chosen));
        return;
    }
    const char* const text = m_stop.stop_requested()     ? "desktop.hwTests.stopping"
                             : m_phase == Phase::Testing ? nullptr
                                                         : "desktop.hwTests.reconnecting";
    helpText(text ? tr(text) : tr("desktop.hwTests.progress", {{"done", progress.done}, {"total", progress.total}}));
}

void HardwareTestDialog::drawEntry(const hwtest::Entry& entry, float reserved)
{
    const Palette& p = palette();
    const float icon = px(24);
    const float start = ImGui::GetCursorPosX();
    const auto sign = [&](const char* text, ImU32 colour) {
        ImGui::PushStyleColor(ImGuiCol_Text, colour);
        ImGui::TextUnformatted(text);
        ImGui::PopStyleColor();
    };
    switch (entry.state)
    {
    case State::Waiting:
        sign(icons::kCircle, withAlpha(p.dimText, 0.5f));
        break;
    case State::Running:
        spinner();
        break;
    case State::Passed:
        sign(icons::kCircleCheck, p.okText);
        break;
    case State::Failed:
        sign(icons::kCircleX, p.danger);
        break;
    case State::Skipped:
        sign(icons::kMinus, p.dimText);
        break;
    }
    ImGui::SameLine(start + icon);
    const bool pale = entry.state == State::Waiting || entry.state == State::Skipped;
    const std::string& name = tr(std::string(hwtest::kTexts) + entry.group + "." + entry.name);
    sign(name.c_str(), pale ? p.dimText : p.text);

    if (entry.state == State::Failed)
    {
        ImGui::PushFont(nullptr, kSmallTextSize);
        ImGui::SetCursorPosX(start + icon);
        ImGui::PushStyleColor(ImGuiCol_Text, p.danger);
        ImGui::PushTextWrapPos(0);
        // The hub's words, which may look like tags.
        ImGui::TextUnformatted(hwtest::describe(*entry.problem).c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::PopFont();
        return;
    }
    std::string note = entry.problem ? hwtest::describe(*entry.problem) : entry.note;
    if (note.empty() && entry.state == State::Passed && entry.seconds >= 0.1)
        note = fmt::format("{:.1f} s", entry.seconds);
    if (note.empty())
        return;
    // At the right edge, as much as fits.
    ImGui::SameLine(0, px(16));
    ImGui::PushFont(nullptr, kSmallTextSize);
    const float space = ImGui::GetContentRegionAvail().x - reserved;
    const std::string shown = fitText(note, space);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, space - ImGui::CalcTextSize(shown.c_str()).x));
    sign(shown.c_str(), p.dimText);
    if (shown != note)
        tooltip(note);
    ImGui::PopFont();
}

void HardwareTestDialog::drawQuestion()
{
    const std::optional<hwtest::Question> question = m_tests->question();
    if (!question || m_stop.stop_requested())
        return;
    using Kind = hwtest::Question::Kind;
    const Palette& p = palette();
    ImGui::Dummy({0, px(2)});
    ImGui::PushStyleColor(ImGuiCol_ChildBg, withAlpha(p.accent, 0.12f));
    ImGui::PushStyleColor(ImGuiCol_Border, p.accent);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(12), px(10)});
    ImGui::BeginChild("question", {0, 0},
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_NavFlattened);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
    richText(tr(question->text));
    ImGui::Dummy({0, px(4)});
    // A new question must not take over the click for the one before.
    ImGui::PushID(question->number);
    const auto answer = [&](const char* key, const ButtonLook& look, hwtest::Answer value) {
        if (button(tr(key) + "##" + key, look))
            m_tests->answer(question->number, value);
        ImGui::SameLine();
    };
    if (question->kind == Kind::YesNo)
    {
        answer("desktop.hwTests.yes", {.kind = ButtonKind::Primary, .small = true}, hwtest::Answer::Yes);
        answer("desktop.hwTests.no", {.small = true}, hwtest::Answer::No);
    }
    else if (question->kind == Kind::Continue)
    {
        answer("desktop.hwTests.ready", {.kind = ButtonKind::Primary, .small = true}, hwtest::Answer::Yes);
    }
    else
    {
        spinner();
        ImGui::SameLine();
    }
    answer("desktop.hwTests.skipStep", {.kind = ButtonKind::Muted, .small = true}, hwtest::Answer::Skip);
    ImGui::NewLine();
    ImGui::PopID();
    ImGui::EndChild();
}

bool HardwareTestDialog::drawButtons()
{
    ImGui::Dummy({0, px(4)});
    const bool idle = m_phase == Phase::Idle;
    if (m_tests && m_tests->isFinished())
    {
        const bool justCopied = Clock::now() - m_copied < 2s;
        if (justCopied)
            wantFrameIn(0.5);
        if (button(tr(justCopied ? "desktop.hwTests.copied" : "desktop.hwTests.copyReport") + "##copy",
                   {.icon = justCopied ? icons::kCheck : icons::kClipboardCopy}))
        {
            ImGui::SetClipboardText(m_tests->report().c_str());
            m_copied = Clock::now();
        }
        ImGui::SameLine();
    }
    const std::string close = tr("workspace.close");
    std::string action = tr(!idle     ? "desktop.hwTests.stop"
                            : m_tests ? "desktop.hwTests.again"
                                      : "desktop.hwTests.start");
    // Only if there is something to choose from.
    const bool choice = idle && m_tests && m_tests->count(State::Failed) + m_tests->count(State::Skipped) > 0;
    if (choice)
        action += std::string("  ") + icons::kChevronDown;
    const ButtonLook look{.kind = idle ? ButtonKind::Primary : ButtonKind::Default,
                          .icon = idle ? icons::kPlay : icons::kSquare,
                          .enabled = idle ? canStart() : !m_stop.stop_requested()};
    const float width = buttonWidth(action, look) + (idle ? buttonWidth(close) + ImGui::GetStyle().ItemSpacing.x : 0);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - width);
    bool stay = true;
    if (idle)
    {
        stay = !button(close);
        ImGui::SameLine();
    }
    if (button(action + "##action", look))
    {
        if (choice)
            ImGui::OpenPopup("again");
        else if (idle)
            start();
        else
            stop();
    }
    if (ImGui::IsWindowAppearing())
        ImGui::SetItemDefaultFocus();
    if (choice)
        drawAgainMenu();
    return stay;
}

void HardwareTestDialog::drawAgainMenu()
{
    // Above the button, at its right edge.
    ImGui::SetNextWindowPos({ImGui::GetItemRectMax().x, ImGui::GetItemRectMin().y - px(4)}, ImGuiCond_Always, {1, 1});
    if (!ImGui::BeginPopup("again"))
        return;
    const int failed = m_tests->count(State::Failed);
    const int skipped = m_tests->count(State::Skipped);
    const bool all = ImGui::MenuItem(tr("desktop.hwTests.againAll").c_str());
    const auto item = [](const char* key, int count) {
        return count > 0 && ImGui::MenuItem(tr(key, {{"count", count}}).c_str());
    };
    if (all)
        start();
    else if (item("desktop.hwTests.againFailed", failed))
        startAgain({State::Failed});
    else if (item("desktop.hwTests.againSkipped", skipped))
        startAgain({State::Skipped});
    else if (failed > 0 && item("desktop.hwTests.againBoth", skipped > 0 ? failed + skipped : 0))
        startAgain({State::Failed, State::Skipped});
    ImGui::EndPopup();
}

} // namespace b2op::ui
