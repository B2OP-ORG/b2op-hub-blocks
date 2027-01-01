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
    const ImGuiWindow& outline = windowOf("outline");
    const ImGuiWindow& devices = windowOf("devices");
    const ImGuiWindow& files = windowOf("deviceFiles");
    const ImGuiWindow& console = windowOf("console");
    // Activity bar, then the primary sidebar with the explorer above the outline.
    CHECK(explorer.Pos.x == doctest::Approx(42));
    CHECK(outline.Pos.x == explorer.Pos.x);
    CHECK(outline.Pos.y > explorer.Pos.y + explorer.Size.y);
    // The secondary sidebar on the right: devices above the hub's files.
    CHECK(devices.Pos.x + devices.Size.x == doctest::Approx(1280));
    CHECK(files.Pos.x == devices.Pos.x);
    CHECK(files.Pos.y > devices.Pos.y + devices.Size.y);
    // The panel below the editors, between the sidebars.
    CHECK(console.Pos.x > explorer.Pos.x + explorer.Size.x);
    CHECK(console.Pos.x + console.Size.x < devices.Pos.x);
    CHECK(console.Pos.y > 500);
    for (const ImGuiWindow* window : {&explorer, &outline, &devices, &files, &console})
        CHECK(window->Active);
    // Behind another container: not drawn yet.
    for (const char* id : {"inspector", "problems", "projects"})
        CHECK_FALSE(ImGui::FindWindowByID(ImHashStr((std::string("###panel:") + id).c_str())));
    const ui::ShellRects& rects = h.main.panels().rects();
    CHECK(rects.editors.x0 == rects.primary.x1);
    CHECK(rects.editors.x1 == rects.secondary.x0);
    CHECK(rects.editors.y1 == rects.panel.y0);
}

TEST_CASE("Panels close, open again and are reset")
{
    MainUiHarness h;
    h.main.commands().run("view.panel.console");
    h.ui.frames(3);
    CHECK_FALSE(h.main.panels().isOpen("console"));
    CHECK_FALSE(windowOf("console").Active);
    // The problems take the place of the console.
    CHECK(windowOf("problems").Active);
    h.main.commands().run("view.panel.console");
    h.main.panels().setOpen("devices", false);
    h.ui.frames(3);
    CHECK(windowOf("console").Active);
    CHECK_FALSE(windowOf("devices").Active);
    CHECK(windowOf("deviceFiles").Active);

    // Move a panel elsewhere, then back to the default.
    h.main.panels().model().newContainer("inspector", ui::ShellArea::Panel, 0);
    h.ui.frames(3);
    CHECK(windowOf("inspector").Pos.y > 500);
    h.main.commands().run("view.resetLayout");
    h.ui.frames(5);
    CHECK(h.main.panels().model().findContainer("inspector")->first == ui::ShellArea::Secondary);
    CHECK(h.main.panels().isOpen("devices"));
}

TEST_CASE("Sidebars and the panel are shown and hidden")
{
    MainUiHarness h;
    const float left = windowOf("console").Pos.x;
    h.main.commands().run("view.togglePrimary");
    h.ui.frames(3);
    CHECK_FALSE(windowOf("explorer").Active);
    CHECK(windowOf("console").Pos.x < left);
    // A click on the active icon of the activity bar does the same.
    h.ui.click({21, 60});
    h.ui.frames(3);
    CHECK(windowOf("explorer").Active);
    h.ui.click({21, 60});
    h.ui.frames(3);
    CHECK_FALSE(windowOf("explorer").Active);
    // Another icon opens its container.
    h.ui.click({21, 100});
    h.ui.frames(3);
    CHECK(windowOf("projects").Active);

    h.main.commands().run("view.toggleSecondary");
    h.main.commands().run("view.togglePanel");
    h.ui.frames(3);
    CHECK_FALSE(windowOf("devices").Active);
    CHECK_FALSE(windowOf("console").Active);
    CHECK(h.main.panels().rects().editors.y1 == doctest::Approx(800));
    // Showing a panel brings its area back.
    h.main.panels().show("console");
    h.ui.frames(3);
    CHECK(windowOf("console").Active);

    h.main.commands().run("view.maximisePanel");
    h.ui.frames(3);
    CHECK(h.main.panels().rects().editors.height() == 0);
    CHECK(windowOf("console").Pos.y < 100);
    h.main.commands().run("view.maximisePanel");
    h.ui.frames(3);
    CHECK(windowOf("console").Pos.y > 500);
}

TEST_CASE("The sides of the sidebars and the place of the panel are settings")
{
    MainUiHarness h;
    h.settings.settings().set(settings::kSidebarSide, "right");
    h.ui.frames(3);
    CHECK(windowOf("explorer").Pos.x + windowOf("explorer").Size.x == doctest::Approx(1280 - 42));
    CHECK(windowOf("devices").Pos.x == 0);
    h.settings.settings().set(settings::kPanelPosition, "left");
    h.ui.frames(3);
    const ImGuiWindow& console = windowOf("console");
    CHECK(console.Pos.x > windowOf("devices").Size.x);
    CHECK(console.Pos.y < 100);
    h.settings.settings().set(settings::kPanelPosition, "bottom");
    h.settings.settings().set(settings::kPanelAlignment, "justify");
    h.ui.frames(3);
    CHECK(console.Pos.x == 0);
    CHECK(windowOf("devices").Pos.y + windowOf("devices").Size.y < console.Pos.y);
}

TEST_CASE("Panel tabs have a close button only when the setting asks for it")
{
    MainUiHarness h;
    const ImGuiWindow& console = windowOf("console");
    const ui::ShellBox panel = h.main.panels().rects().panel;
    const float tabs = panel.y0 + 4 + 15;
    const auto clickAlong = [&] {
        float x = panel.x0 + 4;
        for (; x < panel.x0 + 250 && h.main.panels().isOpen("console"); x += 4)
        {
            h.ui.click({x, tabs});
            h.ui.frames(2);
        }
        return x;
    };
    // Without the setting, no click on the tab hides the console.
    clickAlong();
    CHECK(h.main.panels().isOpen("console"));
    h.settings.settings().set(settings::kPanelCloseButtons, true);
    h.ui.frames(3);
    // The × is at the right end of the first tab.
    const float x = clickAlong();
    const bool hidden = !h.main.panels().isOpen("console");
    CHECK(hidden);
    CHECK(x > panel.x0 + 60);
    CHECK_FALSE(console.Active);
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

TEST_CASE("Tabs of the panel show names while they fit, and labels are settings")
{
    MainUiHarness h;
    h.main.panels().setLabel("explorer", ui::PanelLabel::Name);
    h.main.panels().setLabel("outline", ui::PanelLabel::IconOnly);
    h.ui.frames(3);
    CHECK(h.settings.settings().json()["panelLabels"].dump() == R"({"explorer":"name","outline":"icon"})");
    h.main.panels().setLabel("explorer", ui::PanelLabel::Auto);
    h.main.panels().setLabel("outline", ui::PanelLabel::Auto);
    CHECK_FALSE(h.settings.settings().isSet("panelLabels"));

    // Right-click on a tab of the panel opens its menu.
    const ui::ShellBox panel = h.main.panels().rects().panel;
    h.ui.click({panel.x0 + 30, panel.y0 + 4 + 15}, ImGuiMouseButton_Right);
    h.ui.frames(2);
    CHECK(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1);
}

TEST_CASE("Containers move by their menus")
{
    MainUiHarness h;
    // Right-click on the explorer's icon: its menu, with "Move down".
    h.ui.click({21, 60}, ImGuiMouseButton_Right);
    h.ui.frames(2);
    REQUIRE(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1);
    h.ui.key(ImGuiKey_Escape);
    h.ui.frames(2);
    ui::ShellModel& model = h.main.panels().model();
    model.moveContainerBy("explorer", 1);
    CHECK(model.area(ui::ShellArea::Primary).containers[0].id == "projects");
    model.moveContainer("inspector", ui::ShellArea::Primary, 0);
    h.ui.frames(3);
    CHECK(windowOf("inspector").Active);
    CHECK(windowOf("inspector").Pos.x == doctest::Approx(42));
    model.moveView("outline", "console", 1);
    h.ui.frames(3);
    h.main.panels().show("console");
    h.ui.frames(3);
    // Side by side in the panel at the bottom.
    CHECK(windowOf("outline").Pos.y == windowOf("console").Pos.y);
    CHECK(windowOf("outline").Pos.x > windowOf("console").Pos.x);
}

TEST_CASE("The layout is saved and loaded")
{
    std::string saved;
    float width = 0;
    {
        MainUiHarness h;
        h.main.panels().setOpen("devices", false);
        // Drag the border between explorer and editors.
        const float edge = h.main.panels().rects().primary.x1;
        h.ui.drag({edge - 2, 300}, {edge + 98, 300});
        h.ui.frames(5);
        width = h.main.panels().rects().primary.width();
        CHECK(width > edge - 42 + 50);
        saved = h.main.layout().save();
    }
    MainUiHarness h;
    REQUIRE(h.main.layout().load(saved));
    h.ui.frames(5);
    CHECK(h.main.panels().rects().primary.width() == doctest::Approx(width).epsilon(0.02));
    CHECK_FALSE(h.main.panels().isOpen("devices"));
}

TEST_CASE("Dragging a sidebar's edge far enough collapses it")
{
    MainUiHarness h;
    const float edge = h.main.panels().rects().primary.x1;
    h.ui.drag({edge - 2, 300}, {60, 300});
    h.ui.frames(3);
    CHECK_FALSE(h.main.panels().isAreaShown(ui::ShellArea::Primary));
    h.main.commands().run("view.togglePrimary");
    h.ui.frames(3);
    CHECK(h.main.panels().rects().primary.x1 == doctest::Approx(edge));
}

TEST_CASE("Layouts of other versions are not used")
{
    MainUiHarness h;
    CHECK_FALSE(h.main.layout().load(""));
    CHECK_FALSE(h.main.layout().load("; b2op-layout 99\n; closed console\n"));
    CHECK_FALSE(h.main.layout().load("; b2op-layout 2\n; closed console\n"));
    CHECK_FALSE(h.main.layout().load("[Window][x]\nPos=1,1\n"));
    CHECK(h.main.panels().isOpen("console"));
    // Right header, but nothing useful behind it.
    CHECK(h.main.layout().load("; b2op-layout 3\n; shell nonsense\n"));
    h.ui.frames(5);
    CHECK(windowOf("console").Active);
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
    h.ui.key(ImGuiKey_K); // needs Ctrl
    CHECK(h.main.settingsWindow().isRecording());
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Q); // quits otherwise
    CHECK_FALSE(h.hasQuit);
    CHECK(h.main.settingsWindow().isRecording());
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_K);
    CHECK_FALSE(h.main.settingsWindow().isRecording());
    h.ui.frames(2);
    CHECK(h.main.commands().shortcut(newText) == (ImGuiMod_Ctrl | ImGuiKey_K));
    CHECK(h.settings.settings().shortcuts().at("file.newText") == "Ctrl+K");
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_K);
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

namespace
{

std::vector<std::string> containerIds(MainUiHarness& h, ui::ShellArea area)
{
    std::vector<std::string> ids;
    for (const ui::ShellContainer& c : h.main.panels().model().area(area).containers)
        ids.push_back(c.id);
    return ids;
}

std::vector<std::string> viewIds(MainUiHarness& h, std::string_view container)
{
    std::vector<std::string> ids;
    for (const ui::ShellView& v : h.main.panels().model().container(container)->views)
        ids.push_back(v.id);
    return ids;
}

} // namespace

TEST_CASE("Activity icons are dragged into another order")
{
    MainUiHarness h;
    const ui::ShellBox bar = h.main.panels().rects().activity;
    h.ui.drag({21, bar.y0 + 4 + 20}, {21, bar.y0 + 4 + 40 + 30});
    h.ui.frames(3);
    CHECK_FALSE(h.main.panels().isDragging());
    const std::vector<std::string> ids = containerIds(h, ui::ShellArea::Primary);
    REQUIRE(ids.size() >= 2);
    CHECK(ids[0] == "projects");
    CHECK(ids[1] == "explorer");
    // A drag is no click: the sidebar stays open.
    CHECK(h.main.panels().isAreaShown(ui::ShellArea::Primary));
}

TEST_CASE("A panel is dragged by its header into another area")
{
    MainUiHarness h;
    const ImGuiWindow& outline = windowOf("outline");
    const ui::ShellBox panel = h.main.panels().rects().panel;
    h.ui.drag({outline.Pos.x + 60, outline.Pos.y - 12}, {panel.x1 - 150, panel.y0 + 4 + 15});
    h.ui.frames(3);
    CHECK(containerIds(h, ui::ShellArea::Panel) == std::vector<std::string>{"console", "problems", "c.outline"});
    CHECK(viewIds(h, "explorer") == std::vector<std::string>{"explorer"});
    CHECK(windowOf("outline").Pos.y > 500);
    CHECK(windowOf("outline").Active);
}

TEST_CASE("A container dropped on another one's panels joins them")
{
    MainUiHarness h;
    const ui::ShellBox secondary = h.main.panels().rects().secondary;
    const ImGuiWindow& outline = windowOf("outline");
    h.ui.drag({secondary.x0 + 20, secondary.y0 + 15}, {outline.Pos.x + 60, outline.Pos.y + 5});
    h.ui.frames(3);
    CHECK_FALSE(h.main.panels().model().container("devices"));
    CHECK(viewIds(h, "explorer") == std::vector<std::string>{"explorer", "devices", "deviceFiles", "outline"});
    CHECK(windowOf("devices").Pos.x < 400);
    CHECK(containerIds(h, ui::ShellArea::Secondary) == std::vector<std::string>{"inspector"});
}

TEST_CASE("Hidden areas take drops at the edge of the window")
{
    MainUiHarness h;
    h.main.commands().run("view.toggleSecondary");
    h.ui.frames(3);
    const ui::ShellBox panel = h.main.panels().rects().panel;
    h.ui.drag({panel.x0 + 20, panel.y0 + 4 + 15}, {1270, 300});
    h.ui.frames(3);
    CHECK(h.main.panels().isAreaShown(ui::ShellArea::Secondary));
    CHECK(h.main.panels().model().findContainer("console")->first == ui::ShellArea::Secondary);
    CHECK(windowOf("console").Pos.x > 900);
}

TEST_CASE("Escape ends a drag without a change")
{
    MainUiHarness h;
    const ui::ShellBox bar = h.main.panels().rects().activity;
    h.ui.moveMouse({21, bar.y0 + 24});
    h.ui.press();
    for (float y = bar.y0 + 30; y < bar.y0 + 120; y += 10)
        h.ui.moveMouse({21, y});
    CHECK(h.main.panels().isDragging());
    h.ui.key(ImGuiKey_Escape);
    CHECK_FALSE(h.main.panels().isDragging());
    h.ui.release();
    h.ui.frames(3);
    CHECK(containerIds(h, ui::ShellArea::Primary).front() == "explorer");
    // Section headers still collapse with a click.
    const ImGuiWindow& outline = windowOf("outline");
    h.ui.click({outline.Pos.x + 60, outline.Pos.y - 12});
    h.ui.frames(3);
    CHECK(h.main.panels().model().view("outline")->collapsed);
}

TEST_CASE("A panel dragged onto the editors floats, and its title bar docks it again")
{
    MainUiHarness h;
    const ImGuiWindow& outline = windowOf("outline");
    const ui::ShellBox editors = h.main.panels().rects().editors;
    const ImVec2 centre{(editors.x0 + editors.x1) / 2, (editors.y0 + editors.y1) / 2};
    h.ui.drag({outline.Pos.x + 60, outline.Pos.y - 12}, centre);
    h.ui.frames(3);
    REQUIRE(h.main.panels().model().view("outline")->floating);
    CHECK((outline.Flags & ImGuiWindowFlags_NoTitleBar) == 0);
    CHECK(outline.Pos.x > editors.x0);
    CHECK(std::abs(outline.Pos.y - centre.y) < 40);
    // The explorer has the sidebar to itself.
    CHECK(windowOf("explorer").Size.y > 600);

    // Closed with its ×, it comes back floating.
    h.main.panels().setOpen("outline", false);
    h.ui.frames(3);
    CHECK_FALSE(outline.Active);
    h.main.panels().show("outline");
    h.ui.frames(3);
    CHECK(outline.Active);
    CHECK((outline.Flags & ImGuiWindowFlags_NoTitleBar) == 0);

    // Its title bar dragged onto the projects' place in the activity bar: a container of its own.
    const ImRect title = outline.TitleBarRect();
    const ui::ShellBox bar = h.main.panels().rects().activity;
    h.ui.drag({title.Min.x + 80, title.GetCenter().y}, {21, bar.y0 + 4 + 40 + 30});
    h.ui.frames(3);
    CHECK_FALSE(h.main.panels().model().view("outline")->floating);
    CHECK(containerIds(h, ui::ShellArea::Primary)[2] == "c.outline");
    CHECK((outline.Flags & ImGuiWindowFlags_NoTitleBar) != 0);
}

TEST_CASE("Floating panels keep their place in the saved layout")
{
    std::string saved;
    ImVec2 place;
    {
        MainUiHarness h;
        h.main.panels().floatView("console");
        h.ui.frames(3);
        place = windowOf("console").Pos;
        saved = h.main.layout().save();
    }
    MainUiHarness h;
    REQUIRE(h.main.layout().load(saved));
    h.ui.frames(3);
    CHECK(windowOf("console").Pos.x == doctest::Approx(place.x).epsilon(0.01));
    CHECK(windowOf("console").Pos.y == doctest::Approx(place.y).epsilon(0.01));
    // Dock from its menu.
    h.main.panels().dockView("console");
    h.ui.frames(3);
    CHECK(windowOf("console").Pos.y > 500);
}

TEST_CASE("Focus commands give a panel the keyboard")
{
    MainUiHarness h;
    const auto focused = [] {
        const ImGuiWindow* nav = ImGui::GetCurrentContext()->NavWindow;
        return nav ? std::string(nav->RootWindow->Name) : std::string();
    };
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_GraveAccent);
    h.ui.frames(2);
    CHECK(focused().ends_with("###panel:console"));
    h.ui.key(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_E);
    h.ui.frames(2);
    CHECK(focused().ends_with("###panel:explorer"));
    h.main.commands().run("view.togglePrimary");
    h.main.commands().run("view.focus.inspector");
    h.ui.frames(2);
    CHECK(focused().ends_with("###panel:inspector"));
    h.main.commands().run("view.focusPrimary");
    h.ui.frames(2);
    CHECK(h.main.panels().isAreaShown(ui::ShellArea::Primary));
    CHECK(focused().ends_with("###panel:explorer"));
}
