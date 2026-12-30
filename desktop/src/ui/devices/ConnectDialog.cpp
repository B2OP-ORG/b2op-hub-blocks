#include "DevicePanels.h"

#include "base/Strings.h"
#include "i18n/Translations.h"
#include "ui/FramePacer.h"
#include "ui/Icons.h"
#include "ui/Look.h"

#include <imgui_internal.h>

#include <algorithm>
#include <utility>

namespace b2op::ui
{

using device::DeviceManager;
using device::LinkKind;
using i18n::tr;

namespace
{

std::string lower(std::string_view text)
{
    std::string result(text);
    std::ranges::transform(result, result.begin(),
                           [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    return result;
}

/// Four bars, as on a telephone.
void drawSignal(ImVec2 rightCentre, int dbm)
{
    const int bars = dbm >= -60 ? 4 : dbm >= -70 ? 3 : dbm >= -80 ? 2 : 1;
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const float width = px(3);
    const float step = px(5);
    for (int i = 0; i < 4; ++i)
    {
        const float x = rightCentre.x - static_cast<float>(4 - i) * step;
        const float height = px(4 + 3 * static_cast<float>(i));
        const float bottom = rightCentre.y + px(7);
        draw.AddRectFilled({x, bottom - height}, {x + width, bottom},
                           i < bars ? palette().text : withAlpha(palette().dimText, 0.35f));
    }
}

} // namespace

void ConnectDialog::open()
{
    if (m_open)
        return;
    m_open = true;
    m_query.clear();
    m_connectingTo.clear();
    m_ui.manager.clearConnectError();
    m_ui.manager.startScan();
    m_ui.dialogs.custom(
        tr("desktop.connect.title"), 520, [this] { return draw(); },
        [this] {
            m_open = false;
            m_ui.connectHint.clear();
            m_ui.manager.stopScan();
            if (!m_connectingTo.empty())
                m_ui.manager.cancelConnecting();
        });
}

bool ConnectDialog::draw()
{
    DeviceManager& manager = m_ui.manager;
    searchField("search", m_query, tr("desktop.connect.search"), ImGui::IsWindowAppearing());
    if (!m_ui.connectHint.empty())
        helpText(m_ui.connectHint);
    if (manager.connectError())
        warningBox(DeviceUi::explain(*manager.connectError()));

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(2), px(4)});
    ImGui::BeginChild("devices", {0, std::min(px(320), ImGui::GetMainViewport()->WorkSize.y * 0.5f)},
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened);
    ImGui::PopStyleVar();
    drawDevices();
    ImGui::EndChild();
    if (std::exchange(m_toSetup, false))
    {
        m_ui.checkSetup();
        return false;
    }

    helpText(tr("desktop.connect.help"));
    ImGui::Dummy({0, px(2)});
    const bool connecting = !m_connectingTo.empty();
    if (connecting)
    {
        spinner();
        ImGui::SameLine();
        ImGui::TextUnformatted(tr("desktop.connect.connecting", {{"name", m_connectingTo}}).c_str());
        ImGui::SameLine();
    }
    const std::string cancel = tr("common.cancel");
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - buttonWidth(cancel));
    // New values come without any event, e.g. a hub that has gone.
    wantFrameIn(1);
    if (!button(cancel))
        return !(connecting && manager.connecting() == 0 && !manager.connectError());
    if (!connecting)
        return false;
    manager.cancelConnecting();
    m_connectingTo.clear();
    return true;
}

void ConnectDialog::drawDevices()
{
    DeviceManager& manager = m_ui.manager;
    std::vector<DeviceManager::Found> found = manager.found();
    const std::string query = lower(base::trim(m_query));
    const std::size_t all = found.size();
    if (!query.empty())
    {
        std::erase_if(found, [&](const DeviceManager::Found& device) {
            const std::string known = device.knownKey.empty() ? "" : manager.label(device.knownKey);
            return !lower(device.name + "\n" + device.address + "\n" + known).contains(query);
        });
    }
    if (all > 0 && found.empty())
    {
        emptyNote(tr("desktop.connect.noMatch"), icons::kSearch);
        return;
    }
    if (manager.options().simulatedHubs)
        drawGroup("desktop.connect.simulated", LinkKind::Simulated, found, {}, false);
    drawGroup("desktop.connect.usbPorts", LinkKind::Serial, found, query.empty() ? tr("desktop.connect.noPorts") : "",
              false);
    const std::optional<base::Error>& error = manager.scanError();
    drawGroup("desktop.connect.bluetooth", LinkKind::Bluetooth, found,
              error ? tr(*error) : tr("desktop.connect.searching"), !error);
    if (error)
    {
        ImGui::SetCursorPosX(px(10));
        if (button(tr("desktop.connect.again"), {.icon = icons::kRefreshCw, .small = true}))
        {
            manager.stopScan();
            manager.startScan();
        }
        ImGui::SameLine();
        if (button(tr("desktop.setup.command"), {.kind = ButtonKind::Muted, .icon = icons::kWrench, .small = true}))
            m_toSetup = true;
    }
}

void ConnectDialog::drawGroup(const char* title, LinkKind link, const std::vector<DeviceManager::Found>& found,
                              const std::string& note, bool busy)
{
    DeviceManager& manager = m_ui.manager;
    ImGui::Dummy({0, px(1)});
    ImGui::SetCursorPosX(px(10));
    sectionTitle(tr(title));
    if (busy)
    {
        ImGui::SameLine();
        ImGui::PushFont(nullptr, kSmallTextSize);
        spinner();
        ImGui::PopFont();
    }
    bool any = false;
    for (const DeviceManager::Found& device : found)
    {
        if (device.link != link)
            continue;
        any = true;
        const device::Session* session = device.knownKey.empty() ? nullptr : manager.find(device.knownKey);
        RowLook look{.icon = linkIcon(link), .dim = !device.likely || session};
        if (link == LinkKind::Serial)
            look.detail = device.address;
        if (session)
            look.hint = tr("desktop.connect.connected");
        else if (!device.knownKey.empty() && (link == LinkKind::Serial || device.name.empty()))
            look.detail += (look.detail.empty() ? "" : " · ") +
                           tr("desktop.connect.known", {{"name", manager.label(device.knownKey)}});
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const bool clicked =
            listRow((device.address + "##" + title).c_str(), device.name.empty() ? device.address : device.name, look)
                .clicked;
        if (device.signal && !session)
        {
            drawSignal({at.x + width - px(8), (at.y + ImGui::GetCursorScreenPos().y) / 2}, *device.signal);
            if (ImGui::IsMouseHoveringRect({at.x + width - px(34), at.y},
                                           {at.x + width, ImGui::GetCursorScreenPos().y}))
                ImGui::SetTooltip("%s", tr("desktop.connect.signal", {{"dbm", *device.signal}}).c_str());
        }
        if (clicked && !session && manager.connecting() == 0)
        {
            m_connectingTo = device.name.empty() ? device.address : device.name;
            m_ui.connectHint.clear();
            manager.connect(device, [this](const base::Result<std::string>& connected) {
                if (connected)
                    m_ui.manager.setActive(*connected);
                else
                    m_connectingTo.clear();
            });
        }
    }
    if (!any && !note.empty())
    {
        ImGui::SetCursorPosX(px(10));
        helpText(note);
    }
}

} // namespace b2op::ui
