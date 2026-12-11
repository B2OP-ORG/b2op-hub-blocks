#include "DeviceUi.h"

#include "i18n/RichText.h"
#include "i18n/Translations.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/Widgets.h"

#include <algorithm>
#include <utility>

namespace b2op::ui
{

using device::LinkKind;
using device::Part;
using device::Session;
using i18n::tr;

const char* linkIcon(LinkKind link)
{
    switch (link)
    {
    case LinkKind::Serial:
        return icons::kUsb;
    case LinkKind::Bluetooth:
        return icons::kBluetooth;
    case LinkKind::Simulated:
        break;
    }
    return icons::kCpu;
}

std::string DeviceUi::explain(const base::Error& error)
{
    std::string text = tr(error);
#ifndef _WIN32
    if (error.key == device::errors::kPortDenied)
    {
        const auto group = std::ranges::find(error.values, "group", &std::pair<std::string, std::string>::first);
        const std::string name = group == error.values.end() || group->second.empty() ? "dialout" : group->second;
        text += "<br/><br/>" +
                tr("desktop.deviceErrors.portDeniedHelp", {{"command", "sudo usermod -aG " + name + " $USER"}});
    }
#endif
    return text;
}

void DeviceUi::reconnect(const std::string& key)
{
    const std::string name = manager.label(key);
    const bool tried = manager.reconnect(key, [this, name](const base::Result<std::string>& connected) {
        if (connected || connected.error().key != device::errors::kHubNotFound)
            return;
        // The panel shows the error; the list helps to find the hub.
        connectHint = tr("desktop.devices.notFound", {{"device", name}});
        connect();
    });
    if (!tried)
    {
        connectHint = tr("desktop.devices.chooseAgain");
        connect();
    }
}

void DeviceUi::rename(const std::string& key)
{
    const Session* session = manager.find(key);
    if (!session)
        return;
    if (!session->has(Part::Naming))
    {
        dialogs.message(tr("devices.cantRename"), tr("devices.cantRenameBody"));
        return;
    }
    dialogs.prompt({.title = tr("devices.renameTitle", {{"device", manager.label(key)}}),
                    .body = tr("devices.renameBody"),
                    .text = session->name(),
                    .confirm = tr("common.rename"),
                    .validate =
                        [](const std::string& name) {
                            constexpr int max = device::DeviceManager::kMaxNameBytes;
                            if (name.size() > max)
                                return tr("devices.maxBytes", {{"max", max}});
                            const auto control = [](unsigned char c) { return c < 0x20 || c == 0x7F; };
                            return std::ranges::any_of(name, control) ? tr("devices.noControlChars") : std::string();
                        }},
                   [this, key](const std::optional<std::string>& name) {
                       if (!name)
                           return;
                       manager.rename(key, *name, [this](const base::Result<std::string>& used) {
                           if (!used)
                               dialogs.message(tr("devices.renameFailed"), tr(used.error()));
                       });
                   });
}

void DeviceUi::showDetails(const std::string& key)
{
    const Session* session = manager.find(key);
    if (!session)
        return;
    const device::Hello& hello = session->hello();
    const auto orElse = [](std::string text, const char* fallback) { return text.empty() ? tr(fallback) : text; };
    std::string features;
    for (const std::string& feature : session->profile().features)
        features += (features.empty() ? "" : ", ") + feature;
    const int pins = static_cast<int>(session->profile().pins.size());
    const char* const links[] = {"devices.usb", "devices.bluetooth", "devices.simulated"};
    std::vector<std::pair<std::string, std::string>> rows{
        {tr("devices.info.name"), orElse(session->name(), "devices.info.none")},
        {tr("devices.info.chipId"), orElse(hello.chipId, "devices.info.unknown")},
        {tr("devices.info.link"), tr("desktop.devices.linkOf", {{"link", tr(links[static_cast<int>(session->link())])},
                                                                {"name", session->linkName()}})},
        {tr("devices.info.board"), hello.boardName + " " + hello.boardVersion},
        {tr("devices.info.firmware"), hello.firmware},
        {tr("devices.info.protocol"), hello.version.toString()},
        {tr("devices.info.features"), orElse(features, "devices.info.none")},
        {tr("devices.info.pins"),
         pins == 0 ? tr("devices.info.none") : tr("devices.info.gpioCount", {{"count", pins}})},
    };
    dialogs.custom(manager.label(key), 440, [rows = std::move(rows)] {
        if (ImGui::BeginTable("details", 2, ImGuiTableFlags_SizingFixedFit))
        {
            ImGui::TableSetupColumn("name");
            ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
            for (const auto& [name, value] : rows)
            {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextDisabled("%s", name.c_str());
                ImGui::TableNextColumn();
                ImGui::TextWrapped("%s", value.c_str());
            }
            ImGui::EndTable();
        }
        ImGui::Dummy({0, px(6)});
        const std::string ok = tr("common.ok");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - buttonWidth(ok));
        const bool pressed = button(ok, {.kind = ButtonKind::Primary});
        if (ImGui::IsWindowAppearing())
            ImGui::SetItemDefaultFocus();
        return !pressed;
    });
}

} // namespace b2op::ui
