// Help from the language server beside a name: where it goes, and that the mouse can use it.

#include "TestSupport.h"
#include "UiHarness.h"
#include "editor/HoverPopup.h"
#include "editor/Markdown.h"

#include <doctest/doctest.h>

#include <chrono>
#include <string>
#include <thread>

using namespace b2op;
using ui::HoverPopup;

namespace
{

struct PopupHarness
{
    PopupHarness() : ui({800, 600})
    {
        ui.content = [this] {
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
            ImGui::Begin("editor", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            ImGui::End();
            const std::string link = popup.draw(name.Contains(ImGui::GetMousePos())).link;
            if (!link.empty())
                followed = link;
        };
    }
    void show(const std::string& text, ImRect at)
    {
        popup.close();
        name = at;
        ui.moveMouse(at.GetCenter());
        popup.show(text, at);
        ui.frames(4);
    }
    /// Longer than the way to the popup may take.
    void rest()
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        ui.frames(3);
    }

    test::UiHarness ui;
    HoverPopup popup;
    ImRect name;
    std::string followed;
};

std::string longText()
{
    std::string text = "```python\ndef go() -> None\n```\n---\n";
    for (int i = 0; i < 80; ++i)
        text += "Paragraph " + std::to_string(i) + " with words.\n\n";
    return text;
}

} // namespace

TEST_CASE("help beside a name is on the screen wherever the name is")
{
    PopupHarness h;
    const ImRect screen({0, 0}, {800, 600});
    const std::string line = "Starts the motor and lets it run until something else is asked of it, which may be never.";
    for (const std::string& text : {std::string("short"), line, longText()})
    {
        for (const float x : {0.0f, 380.0f, 770.0f})
        {
            for (const float y : {0.0f, 40.0f, 300.0f, 580.0f})
            {
                CAPTURE(x);
                CAPTURE(y);
                h.show(text, {{x, y}, {x + 30, y + 18}});
                REQUIRE(h.popup.isOpen());
                CHECK(screen.Contains(h.popup.area()));
                CHECK_FALSE(h.popup.area().Overlaps(h.name));
                CHECK(h.popup.view().fits());
            }
        }
    }
    // As small as its text.
    h.show("short", {{300, 300}, {330, 318}});
    CHECK(h.popup.area().GetWidth() < 100);
    CHECK(h.popup.area().GetHeight() < 60);
    CHECK(h.popup.area().Max.y <= 300);
}

TEST_CASE("the mouse goes onto help, selects, copies, scrolls and follows links")
{
    PopupHarness h;
    const ImRect name({300, 450}, {330, 468});
    h.show(longText(), name);
    h.rest();
    CHECK(h.popup.isOpen()); // the mouse is on the name

    const ImVec2 from = h.popup.view().find("Paragraph 0").value();
    h.ui.moveMouse(from);
    h.rest();
    CHECK(h.popup.isOpen());

    h.ui.drag({from.x - 20, from.y}, {from.x + 300, from.y});
    CHECK(h.popup.view().selection().ends_with("0 with words."));
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_C);
    CHECK(std::string(ImGui::GetClipboardText()) == h.popup.view().selection());

    h.ui.moveMouse(from);
    h.ui.wheel(-5);
    h.ui.frames(20);
    CHECK(h.popup.view().find("Paragraph 0").value().y < from.y - 50);

    h.ui.key(ImGuiKey_Escape);
    CHECK_FALSE(h.popup.isOpen());

    // Short help has no scrollbar and goes when the mouse does.
    h.show("Text.\n\n[More](doc:guide:motors)", name);
    h.ui.moveMouse(h.popup.view().find("Text").value());
    h.rest();
    CHECK(h.popup.isOpen());
    h.ui.moveMouse({20, 20});
    CHECK(h.popup.isOpen()); // a moment to come back
    h.rest();
    CHECK_FALSE(h.popup.isOpen());

    h.show("Text.\n\n[More](doc:guide:motors)", name);
    h.ui.click(h.popup.view().find("More").value());
    CHECK(h.followed == "doc:guide:motors");
    CHECK_FALSE(h.popup.isOpen());
}

TEST_CASE("help from the language server becomes Markdown")
{
    using ui::helpMarkdown;
    CHECK(helpMarkdown("```pycon\n>>> a<b\n```") == "```python\n>>> a<b\n```\n\n");
    CHECK(helpMarkdown("A :func:`go` and list<int> `a<b`") == "A `go` and list\\<int> `a<b`\n");
    CHECK(helpMarkdown("Text\n:param x: one\n:param y: two") == "Text  \n:param x: one  \n:param y: two\n");
    CHECK(helpMarkdown("Text\n---\n- a\n- b\nmore") == "Text\n\n---\n\n- a\n- b\n\nmore\n");
    CHECK(ui::helpWithPage("a", "") == "a");
    CHECK(ui::helpWithPage("a", "api:hub").ends_with("](doc:api:hub)"));
}
