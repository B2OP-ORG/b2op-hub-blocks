#include "ui/MainUi.h"

#include "base/BuildInfo.h"
#include "devices/DevicePanels.h"
#include "devices/HardwareTestDialog.h"
#include "i18n/Translations.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/RichText.h"
#include "ui/Widgets.h"

#include <imgui_internal.h>

#include <cmath>
#include <utility>

namespace b2op::ui
{

using i18n::tr;

namespace
{

/// Has its place and its title already; the content comes with the feature.
class EmptyPanel final : public Panel
{
  public:
    struct Description
    {
        const char* id;
        const char* titleKey;
        const char* icon;
        PanelPlace place;
        const char* noteKey;
    };
    explicit EmptyPanel(const Description& description) : m_description(description) {}

    std::string id() const override { return m_description.id; }
    std::string title() const override { return tr(m_description.titleKey); }
    const char* icon() const override { return m_description.icon; }
    PanelPlace place() const override { return m_description.place; }
    void draw() override { emptyNote(tr(m_description.noteKey), m_description.icon); }

  private:
    Description m_description;
};

constexpr EmptyPanel::Description kPanels[] = {
    {"explorer", "sidebar.tabs.explorer", icons::kFolder, PanelPlace::Left, "desktop.panels.explorerEmpty"},
};

} // namespace

struct MainUi::Devices
{
    DeviceUi ui;
    ConnectDialog connectDialog{ui};
    HardwareTestDialog testDialog{ui};
};

MainUi::MainUi(Needs needs)
    : m_needs(std::move(needs)), m_builtInPicker(m_dialogs, m_needs.paths.documents.parent_path()),
      m_tools(m_needs.queue, m_needs.paths.tools),
      m_settingsWindow({m_needs.settings.settings(), m_commands, m_picker, m_tools,
                        [this] {
                            const std::string code = resolvedLanguage(i18n::kAutomatic);
                            for (const i18n::Language& language : i18n::translations().languages())
                            {
                                if (language.code == code)
                                    return language.name;
                            }
                            return code;
                        },
                        [this] { return tr(m_needs.rendererKey()); }}),
      m_gallery(m_dialogs, m_notices),
      m_devices(std::make_unique<Devices>(DeviceUi{.manager = m_needs.devices,
                                                   .queue = m_needs.queue,
                                                   .settings = m_needs.settings.settings(),
                                                   .dialogs = m_dialogs,
                                                   .notices = m_notices,
                                                   .picker = m_picker,
                                                   .editors = m_editors,
                                                   .panels = m_panels,
                                                   .connect = [this] { m_devices->connectDialog.open(); }}))
{
    m_devices->ui.testHardware = [this](const std::string& key) { m_devices->testDialog.open(key); };
    addPanels();
    addCommands();
    addDeviceCommands();
}

MainUi::~MainUi() = default;

void MainUi::addPanels()
{
    for (const EmptyPanel::Description& description : kPanels)
        m_panels.add(std::make_unique<EmptyPanel>(description));
    DeviceUi& devices = m_devices->ui;
    m_panels.add(std::make_unique<DevicesPanel>(devices));
    m_panels.add(std::make_unique<ConsolePanel>(devices));
    m_panels.add(std::make_unique<InspectorPanel>(devices));
    m_panels.add(std::make_unique<DeviceFilesPanel>(devices));
}

void MainUi::addDeviceCommands()
{
    device::DeviceManager& manager = m_needs.devices;
    const auto active = [&manager] { return manager.active(); };
    m_commands.add({.id = "hub.connect",
                    .title = text("desktop.commands.connect"),
                    .icon = icons::kPlug,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_D},
                    .run = [this] { m_devices->ui.connect(); }});
    m_commands.add({.id = "hub.stop",
                    .title = text("desktop.commands.stopProgram"),
                    .icon = icons::kSquare,
                    .shortcuts = {ImGuiMod_Shift | ImGuiKey_F5},
                    .run = [&manager, active] { manager.stopProgram(active()->key()); },
                    .enabled = [active] { return active() && active()->isRunning(); }});
    m_commands.add({.id = "hub.disconnect",
                    .title = text("desktop.commands.disconnect"),
                    .icon = icons::kPower,
                    .run = [&manager, active] { manager.disconnect(active()->key()); },
                    .enabled = [active] { return active() && !active()->isClosing(); }});
    m_commands.add({.id = "view.clearConsole",
                    .title = text("desktop.commands.clearConsole"),
                    .icon = icons::kEraser,
                    .run = [&manager] { manager.console().clear(); },
                    .enabled = [&manager] { return !manager.console().lines().empty(); }});
}

void MainUi::addCommands()
{
    settings::Settings& s = m_needs.settings.settings();
    const auto hasEditor = [this] { return m_editors.active() != nullptr; };
    const auto severalEditors = [this] { return m_editors.count() > 1; };

    m_commands.add({.id = "file.newText",
                    .title = text("desktop.commands.newText"),
                    .icon = icons::kFilePlus,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_N},
                    .run = [this] { m_editors.open(std::make_unique<TextDocument>(m_nextUntitled++)); }});
    m_commands.add({.id = "editor.close",
                    .title = text("desktop.commands.closeEditor"),
                    .icon = icons::kX,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_W},
                    .run = [this] { m_editors.close(m_editors.active()->id()); },
                    .enabled = hasEditor});
    m_commands.add({.id = "editor.next",
                    .title = text("desktop.commands.nextEditor"),
                    .icon = icons::kArrowRight,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_PageDown},
                    .run = [this] { m_editors.activateNext(1); },
                    .enabled = severalEditors});
    m_commands.add({.id = "editor.previous",
                    .title = text("desktop.commands.previousEditor"),
                    .icon = icons::kArrowLeft,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_PageUp},
                    .run = [this] { m_editors.activateNext(-1); },
                    .enabled = severalEditors});
    m_commands.add({.id = "app.settings",
                    .title = text("desktop.commands.settings"),
                    .icon = icons::kSettings,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_Comma},
                    .run = [this] { m_settingsWindow.open(); }});
    m_commands.add({.id = "app.quit",
                    .title = text("desktop.commands.quit"),
                    .icon = icons::kLogOut,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_Q},
                    .run = [this] { requestQuit(); }});

    m_commands.add({.id = "view.palette",
                    .title = text("desktop.commands.palette"),
                    .icon = icons::kCommand,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_P},
                    .run = [this] { m_palette.open(); }});
    for (const PanelRegistry::Entry& entry : m_panels.all())
    {
        const Panel& panel = *entry.panel;
        m_commands.add({.id = "view.panel." + panel.id(),
                        .title = [&panel] { return tr("desktop.commands.togglePanel", {{"panel", panel.title()}}); },
                        .icon = panel.icon(),
                        .run = [this, id = panel.id()] { m_panels.setOpen(id, !m_panels.isOpen(id)); },
                        .checked = [this, id = panel.id()] { return m_panels.isOpen(id); }});
    }
    m_commands.add({.id = "view.resetLayout",
                    .title = text("desktop.commands.resetLayout"),
                    .icon = icons::kPanelsTopLeft,
                    .run = [this] { m_layout.reset(); }});
    m_commands.add({.id = "view.zoomIn",
                    .title = text("desktop.commands.zoomIn"),
                    .icon = icons::kZoomIn,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_Equal, ImGuiMod_Ctrl | ImGuiKey_KeypadAdd},
                    .run = [this] { zoomBy(1); }});
    m_commands.add({.id = "view.zoomOut",
                    .title = text("desktop.commands.zoomOut"),
                    .icon = icons::kZoomOut,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_Minus, ImGuiMod_Ctrl | ImGuiKey_KeypadSubtract},
                    .run = [this] { zoomBy(-1); }});
    m_commands.add({.id = "view.zoomReset",
                    .title = text("desktop.commands.zoomReset"),
                    .icon = icons::kSearch,
                    .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_0, ImGuiMod_Ctrl | ImGuiKey_Keypad0},
                    .run = [&s] { s.reset(settings::kZoom.path); }});
    m_commands.add({.id = "view.darkMode",
                    .title = text("desktop.commands.darkMode"),
                    .icon = icons::kMoon,
                    .run = [&s] { s.set(settings::kDarkMode, !s.get(settings::kDarkMode)); },
                    .checked = [&s] { return s.get(settings::kDarkMode); }});
    m_commands.add({.id = "help.about", .title = text("desktop.commands.about"), .icon = icons::kInfo, .run = [this] {
                        showAbout();
                    }});
}

std::string MainUi::resolvedLanguage(std::string_view setting) const
{
    return i18n::resolveLanguage(setting, m_needs.systemLanguages, i18n::translations().languages());
}

void MainUi::zoomBy(double steps)
{
    settings::Settings& s = m_needs.settings.settings();
    s.set(settings::kZoom, s.get(settings::kZoom) + steps * settings::kZoom.step);
}

void MainUi::applySettings()
{
    const settings::Settings& s = m_needs.settings.settings();
    if (m_appliedRevision == s.revision())
        return;
    m_appliedRevision = s.revision();
    i18n::translations().setLanguage(resolvedLanguage(s.get(settings::kLanguage)));
    m_commands.loadShortcuts(s);
    m_needs.devices.setOptions({.autoReconnect = s.get(settings::kAutoReconnect),
                                .bleEchoOverUsb = s.get(settings::kBleEchoOverUsb),
                                .simulatedHubs = m_needs.simulatedHubs || s.get(settings::kSimulatedHubs)});
}

void MainUi::prepareFrame(float displayScale)
{
    applySettings();
    const settings::Settings& s = m_needs.settings.settings();
    applyLook(s.get(settings::kDarkMode), displayScale * static_cast<float>(s.get(settings::kZoom)));
}

void MainUi::requestQuit()
{
    m_editors.requestQuit(m_needs.quit);
}

void MainUi::draw()
{
    if (!m_settingsWindow.isRecording())
        m_commands.handleShortcuts();
    drawMenuBar();
    m_layout.draw();
    if (m_editors.count() == 0)
        drawEmptyCentre();
    m_panels.draw();
    m_editors.draw(m_layout.centralNode());
    m_settingsWindow.draw();
    if (m_needs.gallery)
        m_gallery.draw();
    m_palette.draw();
    m_devices->testDialog.update();
    m_dialogs.draw();
    m_notices.draw();
}

void MainUi::drawMenuBar()
{
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {px(8), px(5)});
    const bool visible = ImGui::BeginMainMenuBar();
    ImGui::PopStyleVar();
    if (!visible)
        return;
    const auto menu = [&](const char* key, auto&& content) {
        // The id keeps an open menu open when the language changes.
        if (ImGui::BeginMenu((tr(key) + "###" + key).c_str()))
        {
            content();
            ImGui::EndMenu();
        }
    };
    const auto item = [&](std::string_view id) { m_commands.menuItem(id); };

    menu("desktop.menu.file", [&] {
        item("file.newText");
        item("editor.close");
        ImGui::Separator();
        item("app.settings");
        ImGui::Separator();
        item("app.quit");
    });
    menu("desktop.menu.view", [&] {
        item("view.palette");
        ImGui::Separator();
        menu("desktop.menu.panels", [&] {
            for (const PanelRegistry::Entry& entry : m_panels.all())
            {
                const Panel& panel = *entry.panel;
                const std::string label = std::string(panel.icon()) + "  " + panel.title() + "###" + panel.id();
                if (ImGui::MenuItem(label.c_str(), nullptr, entry.open))
                    m_commands.run("view.panel." + panel.id());
            }
        });
        item("view.resetLayout");
        ImGui::Separator();
        item("editor.next");
        item("editor.previous");
        ImGui::Separator();
        item("view.zoomIn");
        item("view.zoomOut");
        item("view.zoomReset");
        ImGui::Separator();
        item("view.darkMode");
    });
    menu("sidebar.tabs.devices", [&] {
        item("hub.connect");
        ImGui::Separator();
        item("hub.stop");
        item("hub.disconnect");
        ImGui::Separator();
        item("view.clearConsole");
    });
    menu("desktop.menu.help", [&] { item("help.about"); });
    ImGui::EndMainMenuBar();
}

void MainUi::drawEmptyCentre() const
{
    const ImGuiDockNode* node = ImGui::DockBuilderGetNode(m_layout.centralNode());
    if (!node || node->Size.x < px(120) || node->Size.y < px(120))
        return;
    // The dock space lets the background show through where nothing is docked.
    ImDrawList& draw = *ImGui::GetBackgroundDrawList();
    const ImVec2 centre(node->Pos.x + node->Size.x / 2, node->Pos.y + node->Size.y / 2);
    const float size = ImGui::GetFontSize();
    float y = std::floor(centre.y - 2.5f * size);
    const auto centred = [&](const std::string& line, ImU32 colour) {
        const float width = ImGui::CalcTextSize(line.c_str()).x;
        draw.AddText({std::floor(centre.x - width / 2), y}, colour, line.c_str());
        y += std::round(size * 1.6f);
    };
    draw.PushClipRect(node->Pos, {node->Pos.x + node->Size.x, node->Pos.y + node->Size.y});
    centred(tr("desktop.panels.editorsEmpty"), palette().dimText);
    for (const char* id : {"file.newText", "view.palette"})
    {
        const Command& command = *m_commands.find(id);
        const std::string keys = toString(m_commands.shortcut(command));
        centred(command.title() + (keys.empty() ? "" : "   " + keys), withAlpha(palette().dimText, 0.7f));
    }
    draw.PopClipRect();
}

void MainUi::showAbout()
{
    m_dialogs.custom(std::string(base::kAppName), 420, [this] {
        ImGui::TextUnformatted(tr("desktop.about.version", {{"version", std::string(base::appVersion())}}).c_str());
        helpText(tr("desktop.about.drawing", {{"renderer", tr(m_needs.rendererKey())}}));
        ImGui::Dummy({0, px(4)});
        richText(tr("desktop.about.licence"));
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
