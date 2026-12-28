#include "MainUiHarness.h"
#include "i18n/Translations.h"

#include <imgui_internal.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <stdexcept>

using namespace b2op;
using namespace std::chrono_literals;
using device::MockHub;
using device::Session;

namespace
{

struct Setup
{
    Setup()
    {
        MockHub::Options options;
        options.name = "Rex";
        options.chipId = "0000000000AA";
        options.files = {{"/sd/main.py", "while True: pass"}};
        hub = std::make_shared<MockHub>(std::move(options));
        // Behind a serial port, it passes for a real hub. But it has no Python.
        hub->execute = [](const std::string& code) -> std::string {
            if (code.starts_with("exec("))
                throw std::runtime_error("NotImplementedError: no Python");
            return {};
        };
        h.world->plug("/dev/ttyACM0", hub);
        REQUIRE(h.waitFor([&] { return h.devices.found().size() == 1; }));
        h.devices.connect(h.devices.found()[0]);
        REQUIRE(h.waitFor([&] { return h.devices.active() != nullptr; }));
    }

    static const ImGuiWindow* window(std::string_view part)
    {
        for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
        {
            if (window->Active && std::string_view(window->Name).contains(part))
                return window;
        }
        return nullptr;
    }
    /// Right click on the only device, then the entry of its menu.
    void openFromMenu()
    {
        const ImGuiWindow* list = window("###panel:devices/list");
        REQUIRE(list);
        h.ui.click({list->Pos.x + 60, list->Pos.y + 15}, ImGuiMouseButton_Right);
        h.ui.frames(3);
        h.ui.key(ImGuiKey_UpArrow); // from below: disconnect, the firmware, then the tests
        h.ui.key(ImGuiKey_UpArrow);
        h.ui.key(ImGuiKey_UpArrow);
        h.ui.key(ImGuiKey_Enter);
        h.ui.frames(5);
    }
    static bool contains(std::string_view text) { return std::string_view(ImGui::GetClipboardText()).contains(text); }

    test::MainUiHarness h;
    std::shared_ptr<MockHub> hub;
};

} // namespace

TEST_CASE("Hardware tests from the menu of a device")
{
    Setup s;
    s.openFromMenu();
    REQUIRE(s.h.main.dialogs().isOpen());
    Session& session = *s.h.devices.active();
    CHECK_FALSE(session.isBusy());
    const ImGuiWindow* dialog = Setup::window("###dialog");
    REQUIRE(dialog);

    s.h.ui.key(ImGuiKey_Enter); // the start button has the focus
    REQUIRE(s.h.waitFor([&] { return session.isBusy(); }));
    CHECK(s.h.main.dialogs().isOpen());
    REQUIRE(s.h.waitFor([&] { return s.hub->file("/sd/b2op-test/big.txt").has_value(); }));

    // Closing it stops the tests, which still clean up.
    s.h.ui.key(ImGuiKey_Escape);
    s.h.ui.frames(3);
    CHECK_FALSE(s.h.main.dialogs().isOpen());
    REQUIRE(s.h.waitFor([&] { return !session.isBusy(); }));
    CHECK_FALSE(s.hub->file("/sd/b2op-test/big.txt").has_value());
    CHECK(s.h.devices.active() == &session);

    // The results are still there.
    s.openFromMenu();
    CHECK(Setup::window("/results"));
}

TEST_CASE("Some hardware tests run again")
{
    Setup s;
    s.openFromMenu();
    Session& session = *s.h.devices.active();
    s.h.ui.key(ImGuiKey_Enter);
    REQUIRE(s.h.waitFor([&] { return session.isBusy(); }));
    for (int i = 0; i < 10 && !s.h.waitFor([&] { return !session.isBusy(); }); ++i)
        ;
    REQUIRE_FALSE(session.isBusy());
    s.h.ui.frames(5);

    // The first test, below the title of its group. Its button is at the right edge.
    const ImGuiWindow* results = Setup::window("/results");
    REQUIRE(results);
    s.h.ui.moveMouse({results->Pos.x + 100, results->Pos.y + 10});
    s.h.ui.wheel(1000);
    s.h.ui.frames(30);
    s.h.ui.click({results->InnerClipRect.Max.x - 20, results->Pos.y + 36});
    CHECK(s.h.waitFor([&] { return session.isBusy(); }));
    CHECK(s.h.waitFor([&] { return !session.isBusy(); })); // all of them would take longer
    CHECK(s.h.main.dialogs().isOpen());

    // The menu has only those in it that exist: without Python, some have failed.
    const auto clickAgain = [&] {
        const ImGuiWindow* dialog = Setup::window("###dialog");
        REQUIRE(dialog);
        s.h.ui.click({dialog->Pos.x + dialog->Size.x - 60, dialog->Pos.y + dialog->Size.y - 32});
        s.h.ui.frames(3);
    };
    clickAgain();
    CHECK(Setup::window("##Popup"));
    s.h.ui.key(ImGuiKey_Escape); // closes only the menu
    s.h.ui.frames(3);
    CHECK_FALSE(Setup::window("##Popup"));
    CHECK(s.h.main.dialogs().isOpen());
    CHECK_FALSE(session.isBusy());
    clickAgain();
    s.h.ui.key(ImGuiKey_DownArrow);
    s.h.ui.key(ImGuiKey_DownArrow);
    s.h.ui.key(ImGuiKey_Enter);
    CHECK(s.h.waitFor([&] { return session.isBusy(); }));
    s.h.ui.key(ImGuiKey_Escape);
    CHECK(s.h.waitFor([&] { return !session.isBusy(); }));
}

TEST_CASE("The hub is reconnected after the link broke during a test")
{
    Setup s;
    s.openFromMenu();
    const int before = s.h.devices.active()->number();
    s.h.ui.key(ImGuiKey_Enter);
    REQUIRE(s.h.waitFor([&] { return s.hub->file("/sd/b2op-test/big.txt").has_value(); }));
    s.hub->breakLink();
    REQUIRE(s.h.waitFor([&] { return s.h.devices.active() == nullptr; }));
    CHECK(s.h.main.dialogs().isOpen());
    s.h.world->unplug("/dev/ttyACM0");
    s.h.wait(50ms);
    s.h.world->plug("/dev/ttyACM0", s.hub);
    for (int i = 0; i < 3 && !s.h.waitFor([&] { return s.h.devices.active() != nullptr; }); ++i)
        ;
    REQUIRE(s.h.devices.active());
    CHECK(s.h.devices.active()->number() != before);
    // The tests go on.
    CHECK(s.h.waitFor([&] { return s.h.devices.active()->isBusy(); }));
    s.h.ui.key(ImGuiKey_Escape);
    CHECK(s.h.waitFor([&] { return !s.h.devices.active()->isBusy(); }));
}
