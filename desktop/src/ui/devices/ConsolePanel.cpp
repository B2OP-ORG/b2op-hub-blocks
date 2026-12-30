#include "DevicePanels.h"

#include "base/Strings.h"
#include "i18n/Translations.h"
#include "ui/Icons.h"
#include "ui/Look.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>

namespace b2op::ui
{

using device::ConsoleKind;
using device::DeviceManager;
using device::HubClient;
using device::Part;
using device::Session;
using i18n::tr;

std::string ConsolePanel::title() const
{
    return tr("desktop.panels.console");
}

const char* ConsolePanel::icon() const
{
    return icons::kTerminal;
}

void ConsolePanel::draw()
{
    DeviceManager& manager = m_ui.manager;
    if (!manager.find(m_ui.consoleDevice))
        m_ui.consoleDevice.clear();

    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
    if (focused &&
        ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_F, ImGuiInputFlags_RouteOverActive | ImGuiInputFlags_RouteFocused))
    {
        m_search = true;
        m_focusSearch = true;
    }
    if (focused &&
        ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_L, ImGuiInputFlags_RouteOverActive | ImGuiInputFlags_RouteFocused))
        manager.console().clear();

    drawToolbar();
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    const float output = ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeight() - px(6) - spacing;
    ImGui::BeginChild("output", {0, std::max(px(20), output)}, ImGuiChildFlags_NavFlattened);
    if (manager.console().lines().empty())
    {
        emptyNote(tr("desktop.panels.consoleEmpty"), icons::kTerminal);
        if (ImGui::IsWindowHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
            m_focusInput = true;
    }
    else
    {
        ConsoleView::Options options{.device = m_ui.consoleDevice, .times = m_ui.consoleTimes};
        options.openSource = m_ui.openSource;
        if (manager.sessions().size() > 1 && m_ui.consoleDevice.empty())
            options.name = [&manager](const std::string& key) { return manager.label(key); };
        if (m_view.draw(options))
            m_focusInput = true;
    }
    ImGui::EndChild();
    drawInput();
}

void ConsolePanel::drawToolbar()
{
    DeviceManager& manager = m_ui.manager;
    beginToolbar("toolbar");
    if (manager.sessions().size() > 1)
    {
        std::vector<Option> options{{"", tr("console.allHubs")}};
        for (const std::unique_ptr<Session>& session : manager.sessions())
            options.push_back({session->key(), manager.label(session->key())});
        ImGui::SetNextItemWidth(px(150));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {px(6), px(2)});
        selectField("##device", m_ui.consoleDevice, options);
        ImGui::PopStyleVar();
        tooltip(tr("console.filterTitle"));
        toolbarSeparator();
    }
    if (iconButton("search", icons::kSearch, tr("desktop.console.search") + " (Ctrl+F)", {.active = m_search}))
    {
        m_search = !m_search;
        m_focusSearch = m_search;
    }
    if (m_search)
    {
        ImGui::SetNextItemWidth(std::clamp(ImGui::GetContentRegionAvail().x * 0.4f, px(90), px(220)));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {px(6), px(2)});
        if (std::exchange(m_focusSearch, false))
            ImGui::SetKeyboardFocusHere();
        const bool entered =
            ImGui::InputTextWithHint("##query", tr("desktop.console.search").c_str(), &m_query,
                                     ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (entered)
        {
            m_view.showMatch(ImGui::GetIO().KeyShift ? 1 : -1);
            m_focusSearch = true;
        }
        const bool closed = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Escape);
        ImGui::PopStyleVar();
        m_view.setQuery(m_query);
        if (iconButton("previous", icons::kChevronUp, tr("desktop.console.previousMatch"),
                       {.enabled = m_view.matches() > 0}))
            m_view.showMatch(-1);
        if (iconButton("next", icons::kChevronDown, tr("desktop.console.nextMatch"), {.enabled = m_view.matches() > 0}))
            m_view.showMatch(1);
        if (!m_query.empty())
        {
            ImGui::AlignTextToFramePadding();
            const std::string count = m_view.matches() == 0 ? tr("desktop.console.noMatches")
                                                            : tr("desktop.console.matches",
                                                                 {{"index", static_cast<int>(m_view.currentMatch())},
                                                                  {"count", static_cast<int>(m_view.matches())}});
            ImGui::TextDisabled("%s", count.c_str());
        }
        if (closed)
            m_search = false;
    }
    if (!m_search)
        m_view.setQuery({});

    const bool away = !m_view.isAtEnd() && !manager.console().lines().empty();
    toolbarRight(static_cast<float>(away ? 4 : 3) * (iconButtonWidth() + px(4)) - px(4));
    if (away && iconButton("end", icons::kArrowDown, tr("desktop.console.followEnd"), {.active = true}))
        m_view.goToEnd();
    if (iconButton("times", icons::kHistory, tr("desktop.console.timestamps"), {.active = m_ui.consoleTimes}))
        m_ui.consoleTimes = !m_ui.consoleTimes;
    const bool any = !manager.console().lines().empty();
    if (iconButton("copy", icons::kCopy, tr("desktop.console.copyAll"), {.enabled = any}))
        ImGui::SetClipboardText(m_view.text().c_str());
    if (iconButton("clear", icons::kTrash2, tr("console.clearTitle"), {.enabled = any}))
        manager.console().clear();
    endToolbar();
}

int ConsolePanel::editCallback(ImGuiInputTextCallbackData* data)
{
    auto& self = *static_cast<ConsolePanel*>(data->UserData);
    const std::size_t count = self.m_history.size();
    std::size_t target = std::min(self.m_browsing, count);
    if (data->EventKey == ImGuiKey_UpArrow && target > 0)
        --target;
    else if (data->EventKey == ImGuiKey_DownArrow && target < count)
        ++target;
    if (target == self.m_browsing)
        return 0;
    if (self.m_browsing == count)
        self.m_draft.assign(data->Buf, static_cast<std::size_t>(data->BufTextLen));
    self.m_browsing = target;
    const std::string& text = target == count ? self.m_draft : self.m_history[target];
    data->DeleteChars(0, data->BufTextLen);
    data->InsertChars(0, text.data(), text.data() + text.size());
    return 0;
}

void ConsolePanel::drawInput()
{
    DeviceManager& manager = m_ui.manager;
    Session* session = manager.find(m_ui.consoleDevice);
    if (!session)
        session = manager.active();
    // A live program reads typed lines with input().
    const bool live = session && m_ui.isLive && m_ui.isLive(session->key());
    const bool running = session && session->isRunning() && !m_running && !live;
    const bool possible = session && !running && !session->isClosing();
    std::string hint;
    if (!session)
        hint = tr("console.connectHub");
    else if (live)
        hint = tr("desktop.live.inputHint");
    else if (running)
        hint = tr("console.programRunning");
    else if (manager.sessions().size() > 1)
        hint = tr("console.inputOnDevice", {{"device", manager.label(session->key())}});
    else
        hint = tr("console.input");

    ImGui::SetCursorPos({px(8), ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y + px(3)});
    const std::string send = tr("console.send");
    const std::string stop = tr("common.stop");
    const float buttonSize = std::max(buttonWidth(send, {.small = true}), buttonWidth(stop, {.small = true}));
    ImGui::PushFont(fonts().code, kSmallTextSize);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(palette().dimText), live ? " > " : ">>>");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - buttonSize - px(16));
    ImGui::BeginDisabled(!possible);
    if (std::exchange(m_focusInput, false) && possible)
        ImGui::SetKeyboardFocusHere();
    const bool entered =
        ImGui::InputTextWithHint("##input", hint.c_str(), &m_input,
                                 ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_EscapeClearsAll |
                                     ImGuiInputTextFlags_CallbackHistory,
                                 editCallback, this);
    ImGui::EndDisabled();
    ImGui::PopFont();
    ImGui::SameLine();
    if (m_running)
    {
        // The hub goes on with it until it is told to stop.
        if (button(stop + "##input", {.icon = nullptr, .small = true}))
        {
            manager.stopProgram(m_runningOn);
            m_running->request_stop();
        }
    }
    else
    {
        const bool pressed = button(send + "##input", {.small = true, .enabled = possible && !m_input.empty()});
        if ((entered || pressed) && possible && live)
        {
            // As typed, spaces too: a line for the program.
            m_focusInput = true;
            m_ui.manager.console().append(ConsoleKind::Input, m_input + "\n", session->key());
            m_ui.liveInput(session->key(), m_input);
            m_input.clear();
        }
        else if ((entered || pressed) && possible)
            submit(*session);
    }
}

void ConsolePanel::submit(Session& session)
{
    m_focusInput = true; // keep typing
    const std::string code(base::trim(m_input));
    if (code.empty())
        return;
    if (m_history.empty() || m_history.back() != code)
        m_history.push_back(code);
    m_browsing = m_history.size();
    m_draft.clear();
    m_input.clear();
    m_view.goToEnd();

    device::ConsoleLog& console = m_ui.manager.console();
    const std::string key = session.key();
    console.append(ConsoleKind::Input, ">>> " + code + "\n", key);
    m_runningOn = key;
    m_running =
        session.run<void>([code](HubClient& client, const std::stop_token& stop) { return client.execute(code, stop); },
                          [this, key](const base::Result<>& result) {
                              m_running.reset();
                              if (result || device::errors::isCancelled(result.error()))
                                  return;
                              // The hub's own message is a Python error, which speaks for itself.
                              const bool python = result.error().key == device::errors::kHub;
                              std::string text = python ? result.error().detail : tr(result.error());
                              if (!text.ends_with('\n'))
                                  text += '\n';
                              m_ui.manager.console().append(ConsoleKind::Error, text, key);
                          });
}

} // namespace b2op::ui
