#include "DevicePanels.h"

#include "i18n/Translations.h"
#include "ui/Icons.h"
#include "ui/Look.h"

#include <fmt/format.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>

namespace b2op::ui
{

using device::BoardProfile;
using device::LiveFrame;
using device::LiveSection;
using device::Part;
using device::Session;
using i18n::tr;

namespace
{

/// Group with a title and a line above it.
void beginSection(const char* title, bool first)
{
    if (!first)
    {
        ImGui::Dummy({0, px(4)});
        ImGui::Separator();
    }
    ImGui::Dummy({0, px(2)});
    sectionTitle(tr(title));
}

void drawBattery(const std::optional<LiveFrame::Battery>& battery)
{
    const LiveFrame::Battery shown = battery.value_or(LiveFrame::Battery{});
    const float share = std::clamp(static_cast<float>(shown.percent) / 100, 0.0f, 1.0f);
    const ImU32 colour = mix(palette().danger, palette().okText, std::min(share * 1.6f, 1.0f));
    const std::string percent = tr("desktop.devices.battery", {{"percent", shown.percent}});
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    ImGui::TextUnformatted(fmt::format("{:.2f} V", shown.millivolts / 1000.0).c_str());
    ImGui::SameLine(right - ImGui::CalcTextSize(percent.c_str()).x);
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(colour), "%s", percent.c_str());
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float height = px(7);
    ImGui::Dummy({width, height});
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(at, {at.x + width, at.y + height}, mix(palette().inputBg, palette().dimText, 0.25f), height / 2);
    if (share > 0)
        draw.AddRectFilled(at, {at.x + std::max(width * share, height), at.y + height}, colour, height / 2);
}

void drawButtons(const BoardProfile& profile, std::uint8_t held)
{
    const auto isHeld = [&](std::size_t index) { return (held >> index & 1) != 0; };
    const float size = px(26);
    const float gap = px(4);
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const auto drawOne = [&](ImVec2 at, const std::string& name, bool pressed) {
        const ImVec2 to(at.x + size, at.y + size);
        const bool centre = name == "center";
        const float radius = centre ? size / 2 : px(5);
        draw.AddRectFilled(at, to, pressed ? palette().accent : palette().surface, radius);
        draw.AddRect(at, to, pressed ? palette().accent : palette().border, radius);
        const char* const icon = name == "up"      ? icons::kArrowUp
                                 : name == "down"  ? icons::kArrowDown
                                 : name == "left"  ? icons::kArrowLeft
                                 : name == "right" ? icons::kArrowRight
                                                   : nullptr;
        if (icon)
        {
            const ImVec2 text = ImGui::CalcTextSize(icon);
            draw.AddText({std::floor(at.x + (size - text.x) / 2), std::floor(at.y + (size - text.y) / 2)},
                         pressed ? palette().accentText : palette().dimText, icon);
        }
    };

    // The five of the hub are arranged as on the hub.
    constexpr std::pair<const char*, ImVec2> cross[] = {
        {"up", {1, 0}}, {"left", {0, 1}}, {"center", {1, 1}}, {"right", {2, 1}}, {"down", {1, 2}}};
    const bool isCross =
        profile.buttons.size() == std::size(cross) && std::ranges::all_of(cross, [&](const auto& place) {
            return std::ranges::find(profile.buttons, place.first) != profile.buttons.end();
        });
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    if (isCross)
    {
        const float whole = 3 * size + 2 * gap;
        const float left = std::floor(origin.x + (ImGui::GetContentRegionAvail().x - whole) / 2);
        for (const auto& [name, place] : cross)
        {
            const auto index =
                static_cast<std::size_t>(std::ranges::find(profile.buttons, name) - profile.buttons.begin());
            drawOne({left + place.x * (size + gap), origin.y + place.y * (size + gap)}, name, isHeld(index));
        }
        ImGui::Dummy({whole, whole});
        return;
    }
    for (std::size_t i = 0; i < profile.buttons.size(); ++i)
    {
        drawOne({origin.x + static_cast<float>(i) * (size + gap), origin.y}, profile.buttons[i], isHeld(i));
    }
    ImGui::Dummy({0, size});
}

void drawOrientation(const device::Orientation& orientation)
{
    const std::tuple<const char*, float> axes[] = {{"device.pitchShort", orientation.pitch},
                                                   {"device.yawShort", orientation.yaw},
                                                   {"device.rollShort", orientation.roll}};
    const ImVec2 origin = ImGui::GetCursorPos();
    const float step = ImGui::GetContentRegionAvail().x / 3;
    for (int i = 0; i < 3; ++i)
    {
        const auto& [label, value] = axes[i];
        ImGui::SetCursorPos({origin.x + static_cast<float>(i) * step, origin.y});
        ImGui::TextDisabled("%s", tr(label).c_str());
        ImGui::SameLine(0, px(6));
        ImGui::TextUnformatted(fmt::format("{:.1f}°", value).c_str());
    }
}

/// "Medium Angular", or the number of a type nobody knows.
std::string deviceTypeName(std::uint16_t type)
{
    const std::string key = fmt::format("device.types.{}", type);
    const std::string& name = tr(key);
    return name == key ? fmt::format("0x{:04x}", type) : name;
}

void drawPorts(const BoardProfile& profile, const LiveFrame& live)
{
    if (!ImGui::BeginTable("ports", 3, ImGuiTableFlags_SizingFixedFit))
        return;
    ImGui::TableSetupColumn("port");
    ImGui::TableSetupColumn("device", ImGuiTableColumnFlags_WidthStretch, 1.2f);
    ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 1);
    for (const device::PortInfo& port : profile.ports)
    {
        const auto type = live.portTypes.find(port.index);
        const bool connected = type != live.portTypes.end() && type->second != 0;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::PushFont(fonts().bold, 0);
        ImGui::TextUnformatted(port.name.c_str());
        ImGui::PopFont();
        ImGui::TableNextColumn();
        if (connected)
        {
            const std::string name = deviceTypeName(type->second);
            ImGui::TextUnformatted(fitText(name, ImGui::GetContentRegionAvail().x).c_str());
            tooltip(name);
        }
        else
        {
            ImGui::TextDisabled("–");
        }
        ImGui::TableNextColumn();
        for (const LiveFrame::PortValue& value : live.portValues)
        {
            if (value.port != port.index || value.values.empty() || !connected)
                continue;
            std::string text;
            for (const float number : value.values)
                text += fmt::format("{}{:.4g}", text.empty() ? "" : "  ", number);
            ImGui::TextUnformatted(text.c_str());
            tooltip(fmt::format("{}: {}", tr("device.portMode"), value.mode));
        }
    }
    ImGui::EndTable();
}

} // namespace

std::string InspectorPanel::title() const
{
    return tr("sidebar.tabs.inspector");
}

const char* InspectorPanel::icon() const
{
    return icons::kSlidersHorizontal;
}

void InspectorPanel::hidden()
{
    m_watch.reset();
    m_watched.clear();
}

void InspectorPanel::draw()
{
    device::DeviceManager& manager = m_ui.manager;
    if (!manager.find(m_ui.pinned))
        m_ui.pinned.clear();
    Session* session = m_ui.inspected();
    if (!session)
    {
        hidden();
        if (emptyNote(tr("desktop.panels.inspectorEmpty"), icons::kSlidersHorizontal, tr("desktop.commands.connect")))
            m_ui.connect();
        return;
    }
    const std::string& key = session->key();
    if (m_watched != key)
    {
        m_watched = key;
        m_watch = session->has(Part::Live) ? session->watchLive() : nullptr;
    }

    beginToolbar("toolbar");
    const float width = ImGui::GetContentRegionAvail().x - iconButtonWidth() - px(6);
    const bool pinned = !m_ui.pinned.empty();
    ImGui::SetNextItemWidth(width);
    std::vector<Option> options;
    for (const std::unique_ptr<Session>& other : manager.sessions())
        options.push_back({other->key(), manager.label(other->key()) +
                                             (other.get() == manager.active() ? tr("inspector.activeSuffix") : "")});
    std::string chosen = key;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {px(6), px(2)});
    if (selectField("##device", chosen, options))
        m_ui.pinned = manager.active() && chosen == manager.active()->key() ? "" : chosen;
    ImGui::PopStyleVar();
    tooltip(tr("inspector.deviceToInspect"));
    if (iconButton("pin", icons::kPin, tr(pinned ? "inspector.unpin" : "inspector.pin"), {.active = pinned}))
        m_ui.pinned = pinned ? "" : key;
    endToolbar();

    const BoardProfile& profile = session->profile();
    if (profile.liveSections.empty())
    {
        emptyNote(tr("device.noLiveData"), icons::kSlidersHorizontal);
        return;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(10), px(4)});
    ImGui::BeginChild("values", {0, 0}, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened);
    ImGui::PopStyleVar();
    const LiveFrame& live = session->live();
    bool first = true;
    for (const LiveSection section : profile.liveSections)
    {
        constexpr const char* titles[] = {"device.battery", "device.buttons", "device.orientation", "device.ports"};
        beginSection(titles[static_cast<int>(section)], std::exchange(first, false));
        switch (section)
        {
        case LiveSection::Battery:
            drawBattery(live.battery);
            break;
        case LiveSection::Buttons:
            drawButtons(profile, live.buttons ? live.buttons->held : 0);
            break;
        case LiveSection::Orientation:
            drawOrientation(live.orientation.value_or(device::Orientation{}));
            break;
        case LiveSection::Ports:
            drawPorts(profile, live);
            break;
        }
    }
    ImGui::EndChild();
}

} // namespace b2op::ui
