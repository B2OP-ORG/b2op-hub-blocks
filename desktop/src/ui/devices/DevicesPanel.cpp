#include "DevicePanels.h"

#include "device/ErrorKeys.h"

#include "i18n/Translations.h"
#include "ui/Icons.h"
#include "ui/Look.h"

#include <fmt/format.h>
#include <imgui_internal.h>

#include <algorithm>
#include <ctime>

namespace b2op::ui
{

using device::DeviceManager;
using device::KnownDevice;
using device::Part;
using device::Session;
using i18n::tr;

namespace
{

/// Date and time in the order that sorts; understood everywhere.
std::string formatTime(long long seconds)
{
    const auto time = static_cast<std::time_t>(seconds);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &time);
#else
    localtime_r(&time, &local);
#endif
    return fmt::format("{:04}-{:02}-{:02} {:02}:{:02}", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
                       local.tm_hour, local.tm_min);
}

bool menuItem(const char* icon, const std::string& label, bool enabled = true)
{
    return ImGui::MenuItem((std::string(icon) + "  " + label).c_str(), nullptr, false, enabled);
}

} // namespace

std::string DevicesPanel::title() const
{
    return tr("sidebar.tabs.devices");
}

const char* DevicesPanel::icon() const
{
    return icons::kUsb;
}

void DevicesPanel::draw()
{
    DeviceManager& manager = m_ui.manager;
    ImGui::Dummy({0, px(3)});
    ImGui::SetCursorPosX(px(8));
    const bool connecting = manager.connecting() > 0;
    if (button(tr(connecting ? "devices.connecting" : "devices.connect") + "##connect",
               {.kind = ButtonKind::Primary, .icon = icons::kPlug, .small = true, .enabled = !connecting}))
        m_ui.connect();
    if (connecting)
    {
        ImGui::SameLine();
        spinner();
        ImGui::SameLine();
        if (button(tr("common.cancel"), {.kind = ButtonKind::Muted, .small = true}))
            manager.cancelConnecting();
    }

    ImGui::BeginChild("list", {0, 0}, ImGuiChildFlags_NavFlattened);
    if (manager.connectError())
    {
        ImGui::Indent(px(8));
        warningBox(DeviceUi::explain(*manager.connectError()));
        // Firmware that is too old for this app: the way out.
        if (m_ui.updateFirmware && manager.connectError()->key == device::errors::kHubTooOld)
        {
            if (button(tr("desktop.firmware.menu"), {.kind = ButtonKind::Primary, .small = true}))
                m_ui.updateFirmware({});
            ImGui::SameLine();
        }
        if (button(tr("desktop.notices.dismiss"), {.kind = ButtonKind::Muted, .small = true}))
            manager.clearConnectError();
        ImGui::Unindent(px(8));
    }
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    // The list may change while it is drawn.
    std::vector<std::string> keys;
    for (const std::unique_ptr<Session>& session : manager.sessions())
        keys.push_back(session->key());
    for (const std::string& key : keys)
    {
        if (const Session* session = manager.find(key))
            drawSession(*session);
    }
    std::vector<KnownDevice> away = manager.known().all();
    std::erase_if(away, [&](const KnownDevice& known) { return manager.find(known.key) != nullptr; });
    if (!away.empty())
    {
        ImGui::Dummy({0, px(8)});
        ImGui::SetCursorPosX(px(8));
        sectionTitle(tr("devices.seenBefore"));
        ImGui::Dummy({0, px(3)});
        for (const KnownDevice& known : away)
            drawKnown(known);
    }
    else if (keys.empty())
    {
        // Connecting is the button above; this is for when that does not work.
        if (emptyNote(tr("devices.noneConnected"), icons::kUsb, m_ui.checkSetup ? tr("desktop.setup.command") : std::string()))
            m_ui.checkSetup();
    }
    ImGui::PopStyleVar();
    ImGui::EndChild();
}

void DevicesPanel::drawSession(const Session& session)
{
    DeviceManager& manager = m_ui.manager;
    const std::string& key = session.key();
    const bool active = manager.active() == &session;
    const char* const status = session.isTransferring() ? "devices.status.transferring"
                               : session.isBusy()       ? "devices.status.busy"
                               : session.isRunning()    ? "devices.status.running"
                                                        : "devices.status.idle";
    std::string detail = tr(status);
    if (session.live().battery && session.live().battery->percent > 0)
        detail += " · " + tr("desktop.devices.battery", {{"percent", session.live().battery->percent}});
    detail += " · " + session.hello().boardName;
    const std::string runs = m_ui.runsFile ? m_ui.runsFile(key) : std::string();
    if (!runs.empty())
        detail += " · " + tr("desktop.explorer.runsFile", {{"file", runs}});

    // Run, stop, more: what applies now.
    enum class Action
    {
        Run,
        Stop,
        More,
    };
    std::vector<RowAction> actions;
    std::vector<Action> meaning;
    const bool canRun = m_ui.runProject && session.has(Part::Program) && !session.isBusy() && !runs.empty();
    if (canRun && !session.isRunning())
    {
        actions.push_back({icons::kPlay, tr("desktop.devices.runHere", {{"file", runs}})});
        meaning.push_back(Action::Run);
    }
    if (session.isRunning())
    {
        actions.push_back({icons::kSquare, tr("common.stop"), !session.isBusy()});
        meaning.push_back(Action::Stop);
    }
    actions.push_back({icons::kEllipsis, tr("common.more")});
    meaning.push_back(Action::More);
    const std::string label = manager.label(key);
    const RowEvents events = listRow(key.c_str(), label,
                                     {.icon = linkIcon(session.link()),
                                      .iconColour = session.isRunning() ? palette().okText : palette().dimText,
                                      .detail = detail,
                                      .selected = active,
                                      .actions = actions,
                                      .keepActions = true});
    if (events.clicked)
        manager.setActive(key);
    const std::optional<Action> action =
        events.action < 0 ? std::nullopt : std::optional(meaning[static_cast<std::size_t>(events.action)]);
    if (action == Action::Run)
        m_ui.runProject(key);
    if (action == Action::Stop)
        manager.stopProgram(key);
    if (m_ui.transfer)
    {
        if (const std::optional<float> done = m_ui.transfer(key))
        {
            ImGui::SetCursorPosX(px(34));
            progressBar(*done < 0 ? std::nullopt : std::optional(*done), ImGui::GetContentRegionAvail().x - px(8));
        }
    }

    ImGui::PushID(key.c_str());
    if (events.menu || action == Action::More)
        ImGui::OpenPopup("menu");
    if (ImGui::BeginPopup("menu"))
    {
        const bool busy = session.isBusy();
        if (menuItem(icons::kPlug, tr("devices.makeActive"), !active))
            manager.setActive(key);
        if (m_ui.runProject && session.has(Part::Program))
        {
            if (menuItem(icons::kPlay, tr("desktop.devices.runHere", {{"file", runs.empty() ? "main.py" : runs}}),
                         canRun && !session.isRunning()))
                m_ui.runProject(key);
            if (menuItem(icons::kRotateCw, tr("desktop.devices.reload"), !busy && !runs.empty()))
                m_ui.reloadProject(key);
            if (menuItem(icons::kFileCode, tr("desktop.devices.chooseFile")))
                m_ui.chooseFile(key);
        }
        if (session.has(Part::Program) && menuItem(icons::kSquare, tr("common.stop"), session.isRunning() && !busy))
            manager.stopProgram(key);
        ImGui::Separator();
        if (menuItem(icons::kPencil, tr("common.renameEllipsis"), session.has(Part::Naming) && !busy))
            m_ui.rename(key);
        if (menuItem(icons::kSlidersHorizontal, tr("devices.openInInspector")))
        {
            m_ui.pinned = active ? "" : key;
            m_ui.panels.show("inspector");
        }
        if (menuItem(icons::kInfo, tr("devices.details")))
            m_ui.showDetails(key);
        if (session.has(Part::Program) && menuItem(icons::kWrench, tr("desktop.hwTests.menu"), !busy))
            m_ui.testHardware(key);
        if (m_ui.updateFirmware && session.link() == device::LinkKind::Serial && menuItem(icons::kDownload, tr("desktop.firmware.menu"), !busy))
            m_ui.updateFirmware(key);
        ImGui::Separator();
        if (menuItem(icons::kPower, tr("devices.disconnect"), !session.isClosing()))
            manager.disconnect(key);
        ImGui::EndPopup();
    }
    ImGui::PopID();
}

void DevicesPanel::drawKnown(const KnownDevice& known)
{
    DeviceManager& manager = m_ui.manager;
    const bool free = manager.connecting() == 0;
    const RowAction actions[] = {{icons::kX, tr("devices.forget")}};
    const RowEvents events = listRow(
        known.key.c_str(), manager.label(known.key),
        {.icon = linkIcon(known.link),
         .detail = manager.isAwaited(known.key) ? tr("devices.reconnectsWhenFound") : formatTime(known.lastSeen),
         .actions = actions,
         .dim = true});
    ImGui::PushID(known.key.c_str());
    if (events.menu)
        ImGui::OpenPopup("menu");
    bool forget = events.action == 0;
    bool reconnect = events.clicked && events.action < 0;
    if (ImGui::BeginPopup("menu"))
    {
        reconnect = menuItem(icons::kRotateCw, tr("devices.reconnect"), free) || reconnect;
        forget = menuItem(icons::kX, tr("devices.forget")) || forget;
        ImGui::EndPopup();
    }
    ImGui::PopID();
    if (forget)
        manager.forget(known.key);
    else if (reconnect && free)
        m_ui.reconnect(known.key);
}

} // namespace b2op::ui
