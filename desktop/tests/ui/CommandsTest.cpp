#include "ui/Commands.h"

#include "MainUiHarness.h"
#include "UiHarness.h"
#include "ui/CommandPalette.h"

#include <doctest/doctest.h>

#include <set>

using namespace b2op;
using namespace b2op::ui;

TEST_CASE("Shortcuts as text")
{
    for (const char* text : {"Ctrl+S", "Ctrl+Shift+P", "Ctrl+Alt+Shift+F12", "F5", "Ctrl+=", "Ctrl+-", "Ctrl+,",
                             "Ctrl+Num+", "Alt+Left", "Ctrl+PageDown", "Ctrl+0", "Delete", "Ctrl+Space"})
    {
        CAPTURE(std::string(text));
        const std::optional<Shortcut> shortcut = parseShortcut(text);
        REQUIRE(shortcut.has_value());
        CHECK(*shortcut != 0);
        CHECK(toString(*shortcut) == text);
    }
    CHECK(parseShortcut("Ctrl+Shift+P") == (ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_P));
    CHECK(parseShortcut("Shift+Ctrl+P") == parseShortcut("Ctrl+Shift+P"));
    CHECK(parseShortcut("") == 0);
    CHECK(toString(0).empty());
    for (const char* text : {"Ctrl+", "Ctrl", "Hyper+X", "Ctrl+Nonsense", "+", "MouseLeft"})
    {
        CAPTURE(std::string(text));
        CHECK_FALSE(parseShortcut(text).has_value());
    }
}

TEST_CASE("Characters need a modifier")
{
    CHECK(isUsableShortcut(ImGuiMod_Ctrl | ImGuiKey_S));
    CHECK(isUsableShortcut(ImGuiMod_Alt | ImGuiKey_1));
    CHECK(isUsableShortcut(ImGuiKey_F5));
    CHECK_FALSE(isUsableShortcut(ImGuiKey_S));
    CHECK_FALSE(isUsableShortcut(ImGuiMod_Shift | ImGuiKey_S));
    CHECK_FALSE(isUsableShortcut(ImGuiKey_Enter));
}

TEST_CASE("Commands run when they can, by name and by shortcut")
{
    test::UiHarness ui;
    Commands commands;
    int saved = 0;
    int stopped = 0;
    bool running = false;
    commands.add(
        {.id = "save", .title = text("common.ok"), .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_S}, .run = [&] { ++saved; }});
    commands.add({.id = "stop",
                  .title = text("common.stop"),
                  .shortcuts = {ImGuiKey_F6, ImGuiMod_Ctrl | ImGuiKey_Period},
                  .run = [&] { ++stopped; },
                  .enabled = [&] { return running; }});
    CHECK_THROWS(commands.add({.id = "save"}));
    CHECK(commands.run("save"));
    CHECK_FALSE(commands.run("stop"));
    CHECK_FALSE(commands.run("other"));

    std::string typed;
    bool hasField = false;
    ui.content = [&] {
        commands.handleShortcuts();
        ImGui::Begin("window");
        if (hasField)
        {
            ImGui::SetKeyboardFocusHere();
            char buffer[100] = "";
            if (ImGui::InputText("field", buffer, sizeof buffer))
                typed = buffer;
        }
        ImGui::End();
    };
    ui.frames(2);
    ui.key(ImGuiMod_Ctrl | ImGuiKey_S);
    CHECK(saved == 2);
    ui.key(ImGuiKey_S);
    ui.key(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S);
    CHECK(saved == 2);
    ui.key(ImGuiKey_F6);
    CHECK(stopped == 0);
    running = true;
    ui.key(ImGuiKey_F6);
    ui.key(ImGuiMod_Ctrl | ImGuiKey_Period);
    CHECK(stopped == 2);

    // In a text field, shortcuts with Ctrl and function keys still work.
    hasField = true;
    ui.frames(3);
    REQUIRE(ImGui::GetIO().WantTextInput);
    ui.key(ImGuiMod_Ctrl | ImGuiKey_S);
    ui.key(ImGuiKey_F6);
    CHECK(saved == 3);
    CHECK(stopped == 3);
}

TEST_CASE("The user's shortcuts replace the built-in ones")
{
    Commands commands;
    commands.add({.id = "a", .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_A, ImGuiKey_F1}});
    commands.add({.id = "b", .shortcuts = {ImGuiMod_Ctrl | ImGuiKey_B}});
    commands.add({.id = "c"});
    const Command& a = *commands.find("a");
    const Command& b = *commands.find("b");
    CHECK(commands.shortcutOwner(ImGuiKey_F1, b) == &a);
    CHECK(commands.shortcutOwner(ImGuiKey_F1, a) == nullptr);

    settings::Settings s;
    s.setShortcut("a", "Ctrl+J");
    s.setShortcut("b", "");
    s.setShortcut("c", "nonsense");
    s.setShortcut("gone", "Ctrl+G");
    commands.loadShortcuts(s);
    CHECK(commands.shortcuts(a) == std::vector<Shortcut>{ImGuiMod_Ctrl | ImGuiKey_J});
    CHECK(commands.shortcut(b) == 0);
    CHECK(commands.shortcuts(*commands.find("c")).empty());
    CHECK(commands.shortcutOwner(ImGuiKey_F1, b) == nullptr);
}

TEST_CASE("The program's own commands have titles and no conflicts")
{
    test::MainUiHarness h;
    std::set<Shortcut> used;
    for (const Command& command : h.main.commands().all())
    {
        CAPTURE(command.id);
        CHECK_FALSE(command.title().empty());
        // A missing text shows its key, such as "desktop.commands.quit".
        const std::string title = command.title();
        CHECK_FALSE((title.find(' ') == std::string::npos && title.find('.') != std::string::npos));
        CHECK(command.run);
        for (const Shortcut shortcut : command.shortcuts)
        {
            CHECK(isUsableShortcut(shortcut));
            CHECK(used.insert(shortcut).second);
            CHECK(parseShortcut(toString(shortcut)) == shortcut);
        }
    }
}

TEST_CASE("Search in the palette")
{
    CHECK(matchScore("", "Zoom in") > 0);
    CHECK(matchScore("zi", "Zoom in") > 0);
    CHECK(matchScore("zoom in", "Zoom in") > matchScore("zoom in", "Azoom binary"));
    CHECK(matchScore("xyz", "Zoom in") == 0);
    CHECK(matchScore("nagyitas", "Nagyítás") > 0);
    CHECK(matchScore("NAGYÍTÁS", "Nagyítás") > 0);
    CHECK(matchScore("rl", "Reset layout") > matchScore("rl", "Quarrel"));
}
