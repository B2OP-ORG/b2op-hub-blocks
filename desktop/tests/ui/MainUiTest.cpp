#include "ui/MainUi.h"

#include "MainUiHarness.h"
#include "i18n/Translations.h"
#include "ui/Look.h"

#include <imgui_internal.h>

#include <doctest/doctest.h>

#include <cmath>

using namespace b2op;
using test::MainUiHarness;

namespace
{

const ImGuiWindow& windowOf(const char* id)
{
    const ImGuiWindow* window = ImGui::FindWindowByID(ImHashStr((std::string("###panel:") + id).c_str()));
    REQUIRE(window);
    return *window;
}

} // namespace

TEST_CASE("Default layout")
{
    MainUiHarness h;
    const ImGuiWindow& explorer = windowOf("explorer");
    const ImGuiWindow& devices = windowOf("devices");
    const ImGuiWindow& console = windowOf("console");
    const ImGuiWindow& inspector = windowOf("inspector");
    const ImGuiWindow& outline = windowOf("outline");
    CHECK(explorer.Pos.x == 0);
    CHECK(outline.Pos.x == 0);
    CHECK(outline.Pos.y > explorer.Pos.y);
    CHECK(console.Pos.x > explorer.Pos.x);
    CHECK(console.Pos.y > 400);
    // Devices, inspector and files share the whole right side; the first is in front.
    CHECK(devices.Pos.x > console.Pos.x);
    CHECK(devices.DockNode == inspector.DockNode);
    CHECK(devices.DockNode == windowOf("deviceFiles").DockNode);
    CHECK(devices.Pos.y == explorer.Pos.y);
    for (const ImGuiWindow* window : {&explorer, &outline, &console, &devices})
        CHECK(window->DockTabIsVisible);
    for (const ImGuiWindow* window : {&explorer, &devices, &console, &inspector})
        CHECK(window->DockIsActive);
}

TEST_CASE("Panels close, open again and are reset")
{
    MainUiHarness h;
    h.main.commands().run("view.panel.console");
    h.ui.frames(3);
    CHECK_FALSE(h.main.panels().isOpen("console"));
    CHECK_FALSE(windowOf("console").Active);
    h.main.commands().run("view.panel.console");
    h.main.panels().setOpen("devices", false);
    h.ui.frames(3);
    CHECK(windowOf("console").Active);
    CHECK(windowOf("console").DockIsActive);

    // Pull a panel out of its place, then back to the default.
    ImGui::DockBuilderDockWindow("###panel:inspector", 0);
    h.ui.frames(3);
    CHECK_FALSE(windowOf("inspector").DockIsActive);
    h.main.commands().run("view.resetLayout");
    h.ui.frames(5);
    CHECK(windowOf("inspector").DockIsActive);
    CHECK(h.main.panels().isOpen("devices"));
}

TEST_CASE("Panel tabs have a close button only when the setting asks for it")
{
    MainUiHarness h;
    h.ui.frames(3);
    CHECK_FALSE(windowOf("console").HasCloseButton);
    h.settings.settings().set(settings::kPanelCloseButtons, true);
    h.ui.frames(2);
    CHECK(windowOf("console").HasCloseButton);
}

TEST_CASE("The menu bar is the title bar")
{
    MainUiHarness h({1000, 600}, 1, false, {}, true);
    CHECK(h.main.ownTitleBar());
    CHECK(h.main.windowTitle() == "B2OP Hub Editor");
    const ImGuiWindow* window = ImGui::FindWindowByName("##MainMenuBar");
    REQUIRE(window);
    const ImRect bar = window->MenuBarRect();
    const float y = bar.GetCenter().y;
    const float button = std::round(bar.GetHeight() * 1.5f);
    const ImVec2 minimise{bar.Max.x - 2.5f * button, y};
    const ImVec2 maximise{bar.Max.x - 1.5f * button, y};
    const ImVec2 close{bar.Max.x - 0.5f * button, y};

    // The empty part moves the window, not the menus, the buttons or anything below.
    CHECK(h.main.movesWindow({bar.GetCenter().x + 100, y}));
    CHECK_FALSE(h.main.movesWindow({bar.Min.x + 10, y}));
    CHECK_FALSE(h.main.movesWindow(close));
    CHECK_FALSE(h.main.movesWindow({bar.GetCenter().x, bar.Max.y + 20}));

    h.ui.click(minimise);
    CHECK(h.minimised == 1);
    h.ui.click(maximise);
    h.ui.frames(2);
    CHECK(h.maximised);
    h.ui.click(maximise);
    h.ui.frames(2);
    CHECK_FALSE(h.maximised);
    h.ui.click(close);
    h.ui.frames(3);
    CHECK(h.hasQuit);

    // With the system's title bar, the menu bar is only a menu bar.
    h.settings.settings().set(settings::kSystemTitleBar, true);
    h.ui.frames(2);
    CHECK_FALSE(h.main.ownTitleBar());
    CHECK_FALSE(h.main.movesWindow({bar.GetCenter().x + 100, y}));
}

TEST_CASE("Without window buttons the menu bar never moves the window")
{
    MainUiHarness h;
    CHECK_FALSE(h.main.ownTitleBar());
    const ImGuiWindow* window = ImGui::FindWindowByName("##MainMenuBar");
    REQUIRE(window);
    CHECK_FALSE(h.main.movesWindow(window->MenuBarRect().GetCenter()));
}

TEST_CASE("Editor tabs keep their names and scroll when they do not fit")
{
    MainUiHarness h({700, 600});
    for (int i = 0; i < 14; ++i)
    {
        h.main.commands().run("file.newText");
        h.ui.frames(2);
    }
    h.ui.frames(3);
    const ImGuiWindow& first = *ImGui::FindWindowByName("###doc:text:1");
    REQUIRE(first.DockNode);
    REQUIRE(first.DockNode->TabBar);
    ImGuiTabBar& bar = *first.DockNode->TabBar;
    CHECK(bar.WidthAllTabs > bar.BarRect.GetWidth());
    for (const ImGuiTabItem& tab : bar.Tabs)
        CHECK(tab.Width >= tab.ContentWidth);
    // The newest tab is in front, so the tabs are scrolled to the end.
    const float end = bar.WidthAllTabs - bar.BarRect.GetWidth();
    CHECK(bar.ScrollingTarget == doctest::Approx(end));

    // The wheel over the tabs goes back to the start.
    h.ui.moveMouse({bar.BarRect.GetCenter().x, bar.BarRect.GetCenter().y});
    for (int i = 0; i < 40; ++i)
        h.ui.wheel(1);
    h.ui.frames(30);
    CHECK(bar.ScrollingTarget == 0);

    // Dragging the scrollbar at the bottom edge, by its grab at the start, goes to the end again.
    const float y = bar.BarRect.Max.y - 2;
    h.ui.drag({bar.ScrollingRectMinX + 5, y}, {bar.ScrollingRectMaxX + 50, y});
    h.ui.frames(2);
    CHECK(bar.ScrollingTarget == doctest::Approx(end).epsilon(0.02));
}

TEST_CASE("Panel tabs show only the icon where they share a tab bar")
{
    MainUiHarness h;
    h.ui.frames(3);
    // Explorer and projects share the top left by default; the outline is alone.
    const ImGuiWindow& explorer = windowOf("explorer");
    const ImGuiWindow& outline = windowOf("outline");
    REQUIRE(explorer.DockNode);
    REQUIRE(explorer.DockNode->Windows.Size > 1);
    // "<icon>  <title>###panel:…" or "<icon>###panel:…"
    CHECK(std::string_view(explorer.Name).find("  ") == std::string_view::npos);
    CHECK(std::string_view(outline.Name).find("  ") != std::string_view::npos);

    h.main.panels().setLabel("explorer", ui::PanelLabel::Name);
    h.main.panels().setLabel("outline", ui::PanelLabel::IconOnly);
    h.ui.frames(3);
    CHECK(std::string_view(explorer.Name).find("  ") != std::string_view::npos);
    CHECK(std::string_view(outline.Name).find("  ") == std::string_view::npos);
    CHECK(h.settings.settings().json()["panelLabels"].dump() == R"({"explorer":"name","outline":"icon"})");

    // Right-click on the tab.
    const ImRect tab = outline.DC.DockTabItemRect;
    h.ui.click(tab.GetCenter(), ImGuiMouseButton_Right);
    h.ui.frames(2);
    CHECK(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1);

    h.main.panels().setLabel("explorer", ui::PanelLabel::Auto);
    h.main.panels().setLabel("outline", ui::PanelLabel::Auto);
    CHECK_FALSE(h.settings.settings().isSet("panelLabels"));
}

TEST_CASE("The layout is saved and loaded")
{
    std::string saved;
    float width = 0;
    {
        MainUiHarness h;
        h.main.panels().setOpen("devices", false);
        // Drag the border between explorer and editors.
        const float edge = windowOf("explorer").Size.x;
        h.ui.drag({edge + 1, 300}, {edge + 101, 300});
        h.ui.frames(5);
        width = windowOf("explorer").Size.x;
        CHECK(width > edge + 50);
        saved = h.main.layout().save();
    }
    MainUiHarness h;
    REQUIRE(h.main.layout().load(saved));
    h.ui.frames(5);
    CHECK(windowOf("explorer").Size.x == doctest::Approx(width).epsilon(0.02));
    CHECK_FALSE(h.main.panels().isOpen("devices"));
}

TEST_CASE("Layouts of other versions are not used")
{
    MainUiHarness h;
    CHECK_FALSE(h.main.layout().load(""));
    CHECK_FALSE(h.main.layout().load("; b2op-layout 99\n; closed console\n"));
    CHECK_FALSE(h.main.layout().load("[Window][x]\nPos=1,1\n"));
    CHECK(h.main.panels().isOpen("console"));
    // Right header, but nothing useful behind it.
    CHECK(h.main.layout().load("; b2op-layout 2\nnonsense\n"));
    h.ui.frames(5);
    CHECK(windowOf("console").DockIsActive);
}

TEST_CASE("The language changes while the program runs, and nothing moves")
{
    MainUiHarness h;
    const ImVec2 position = windowOf("console").Pos;
    h.settings.settings().set(settings::kLanguage, "hu");
    h.ui.frames(3);
    CHECK(i18n::tr("common.cancel") == "Mégse");
    CHECK(h.main.commands().find("app.quit")->title() == "Kilépés");
    CHECK(windowOf("console").Active);
    CHECK(windowOf("console").Pos.x == position.x);
    h.settings.settings().set(settings::kLanguage, "auto");
    h.ui.frames(3);
    CHECK(i18n::tr("common.cancel") == "Cancel");
}

TEST_CASE("Zoom and theme")
{
    MainUiHarness h;
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Equal);
    CHECK(ui::scale() == doctest::Approx(1.1f));
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_0);
    CHECK(ui::scale() == 1);
    h.displayScale = 1.5f;
    h.ui.frames(2);
    CHECK(ui::scale() == 1.5f);
    for (int i = 0; i < 40; ++i)
        h.main.commands().run("view.zoomIn");
    h.ui.frames(2);
    CHECK(ui::scale() == 4.5f);

    CHECK(ui::isDark());
    h.main.commands().run("view.darkMode");
    h.ui.frames(2);
    CHECK_FALSE(ui::isDark());
}

TEST_CASE("Editors")
{
    MainUiHarness h;
    ui::EditorHost& editors = h.main.editors();
    ui::Commands& commands = h.main.commands();
    CHECK(editors.active() == nullptr);
    CHECK_FALSE(commands.run("editor.close"));
    commands.run("file.newText");
    h.ui.frames(4);
    commands.run("file.newText");
    h.ui.frames(4);
    REQUIRE(editors.count() == 2);
    CHECK(editors.active()->id() == "text:2");

    h.ui.type("hello");
    CHECK(editors.modifiedCount() == 1);
    h.ui.key(ImGuiKey_Escape); // must not throw the text away
    CHECK(editors.modifiedCount() == 1);

    commands.run("editor.next");
    h.ui.frames(4);
    CHECK(editors.active()->id() == "text:1");
    commands.run("editor.previous");
    h.ui.frames(4);
    CHECK(editors.active()->id() == "text:2");

    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_W);
    h.ui.frames(4);
    CHECK(editors.count() == 2);
    CHECK(h.main.dialogs().isOpen());
    h.ui.key(ImGuiKey_Escape);
    CHECK(editors.count() == 2);
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_W);
    h.ui.frames(4);
    h.ui.key(ImGuiKey_Enter);
    h.ui.frames(4);
    CHECK(editors.count() == 1);
    CHECK(editors.active()->id() == "text:1");
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_W);
    h.ui.frames(4);
    CHECK(editors.count() == 0);
}

TEST_CASE("Quitting asks for unsaved files")
{
    MainUiHarness h;
    SUBCASE("nothing open")
    {
        h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Q);
        CHECK(h.hasQuit);
    }
    SUBCASE("something to lose")
    {
        h.main.commands().run("file.newText");
        h.ui.frames(4);
        h.ui.type("x");
        h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Q);
        h.main.requestQuit();
        h.ui.frames(4);
        CHECK_FALSE(h.hasQuit);
        h.ui.key(ImGuiKey_Escape);
        h.ui.frames(4);
        CHECK_FALSE(h.main.dialogs().isOpen()); // asked once, not twice
        h.main.requestQuit();
        h.ui.frames(4);
        h.ui.key(ImGuiKey_Enter);
        CHECK(h.hasQuit);
    }
}

TEST_CASE("The command palette")
{
    MainUiHarness h;
    h.ui.key(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_P);
    h.ui.frames(3);
    h.ui.type("dark");
    h.ui.key(ImGuiKey_Enter);
    h.ui.frames(3);
    CHECK_FALSE(ui::isDark());
    CHECK_FALSE(h.ui.picture().pixels.empty());
}

TEST_CASE("Settings window: shortcut recording")
{
    MainUiHarness h;
    h.main.settingsWindow().open(ui::SettingsWindow::Section::Shortcuts);
    h.ui.frames(5);
    const ui::Command& newText = *h.main.commands().find("file.newText");
    // The first row of the list, at the right.
    for (float y = 150; y < 260 && !h.main.settingsWindow().isRecording(); y += 10)
        h.ui.click({860, y});
    REQUIRE(h.main.settingsWindow().isRecording());
    h.ui.key(ImGuiKey_J); // needs Ctrl
    CHECK(h.main.settingsWindow().isRecording());
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Q); // quits otherwise
    CHECK_FALSE(h.hasQuit);
    CHECK(h.main.settingsWindow().isRecording());
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_J);
    CHECK_FALSE(h.main.settingsWindow().isRecording());
    h.ui.frames(2);
    CHECK(h.main.commands().shortcut(newText) == (ImGuiMod_Ctrl | ImGuiKey_J));
    CHECK(h.settings.settings().shortcuts().at("file.newText") == "Ctrl+J");
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_J);
    CHECK(h.main.editors().count() == 1);
}

TEST_CASE("Settings window: search and every section in every language")
{
    MainUiHarness h;
    using Section = ui::SettingsWindow::Section;
    for (const char* language : {"en", "hu"})
    {
        h.settings.settings().set(settings::kLanguage, language);
        for (int section = 0; section <= static_cast<int>(Section::Tools); ++section)
        {
            h.main.settingsWindow().open(static_cast<Section>(section));
            h.ui.frames(3);
        }
    }
    h.settings.settings().set(settings::kLanguage, "en");
    h.main.settingsWindow().open();
    h.ui.frames(3);
    h.ui.type("dark mode");
    const test::Picture found = h.ui.picture();
    h.ui.type("zzz");
    const test::Picture nothing = h.ui.picture();
    CHECK(test::compare(found, nothing, 10).count > 500);
}

TEST_CASE("Small and large windows")
{
    for (const ImVec2 size : {ImVec2(1366, 768), ImVec2(800, 500), ImVec2(320, 200), ImVec2(3840, 2160)})
    {
        MainUiHarness h(size, size.x > 3000 ? 2.0f : 1.0f);
        h.main.settingsWindow().open();
        h.main.dialogs().message("Title", "Text");
        CHECK(h.ui.picture().width == static_cast<int>(size.x));
    }
}

TEST_CASE("The search for programs reports through the queue")
{
    base::MainQueue queue;
    ui::ToolStatus status(queue, std::nullopt);
    status.search({});
    status.search({{base::Tool::Ty, "/no/such/program"}});
    CHECK(status.isSearching());
    while (status.isSearching())
        queue.run();
    REQUIRE(status.result(base::Tool::Ty));
    CHECK_FALSE(status.result(base::Tool::Ty)->tool.has_value());
}
