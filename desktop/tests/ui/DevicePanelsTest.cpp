#include "MainUiHarness.h"
#include "base/Files.h"
#include "base/Http.h"
#include "firmware/FirmwareUi.h"
#include "settings/Schema.h"
#include "i18n/Translations.h"
#include "ui/Look.h"
#include "ui/devices/ConsoleView.h"

#include <imgui_internal.h>

#include <doctest/doctest.h>

#include <algorithm>

using namespace b2op;
using namespace std::chrono_literals;
using device::LinkKind;
using device::MockHub;
using device::Session;
namespace fs = std::filesystem;

namespace
{

/// Answers at once, as a user with a plan would.
class PlannedPicker final : public ui::FilePicker
{
  public:
    void pick(ui::PickRequest request, ui::PickAnswer answer) override
    {
        last = std::move(request);
        answer(choice);
    }
    std::optional<std::filesystem::path> choice;
    ui::PickRequest last;
};

struct Setup
{
    explicit Setup(std::map<std::string, std::string> files = {{"/sd/lib/util.py", "x = 1\n"},
                                                               {"/sd/main.py", "print(\"hi\")\n"},
                                                               {"/sd/loop.py", "while True: pass"},
                                                               {"/sd/data.bin", std::string("a\0b", 3)}},
                   int minor = 9)
    {
        MockHub::Options options;
        options.name = "Rex";
        options.chipId = "0000000000AA";
        options.version.minor = minor;
        options.files = std::move(files);
        hub = std::make_shared<MockHub>(std::move(options));
        auto planned = std::make_unique<PlannedPicker>();
        picker = planned.get();
        h.main.setSystemPicker(std::move(planned));
    }

    Session& connect()
    {
        h.world->plug("/dev/ttyACM0", hub);
        REQUIRE(h.waitFor([&] { return h.devices.found().size() == 1; }));
        h.devices.connect(h.devices.found()[0]);
        REQUIRE(h.waitFor([&] { return h.devices.active() != nullptr; }));
        // The files share their place with the inspector; until they have what they need.
        h.main.panels().show("deviceFiles");
        REQUIRE(h.waitFor([&] { return entries() > 0; }));
        return *h.devices.active();
    }

    /// A child window by a part of its name, inside a panel.
    static ImGuiWindow* child(std::string_view panel, std::string_view name)
    {
        for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
        {
            const std::string_view full = window->Name;
            if (window->Active && full.contains("###" + std::string(panel)) && full.contains("/" + std::string(name)))
                return window;
        }
        return nullptr;
    }
    static std::size_t entries()
    {
        const ImGuiWindow* window = child("panel:deviceFiles", "entries");
        return window && window->DC.CursorMaxPos.y - window->DC.CursorStartPos.y > 1 ? 1 : 0;
    }
    /// Middle of a row in the list of files. Rows are sorted: folders first.
    static ImVec2 row(int index)
    {
        const ImGuiWindow* window = child("panel:deviceFiles", "entries");
        REQUIRE(window);
        const float height = ImGui::GetFontSize() + 5;
        return {window->Pos.x + 80, window->Pos.y + 3 + (static_cast<float>(index) + 0.5f) * height};
    }
    /// Button in the toolbar, counted from the right edge.
    static ImVec2 tool(std::string_view panel, int fromRight)
    {
        const ImGuiWindow* window = child(panel, "toolbar");
        REQUIRE(window);
        return {window->Pos.x + window->Size.x - 6 - 13 - static_cast<float>(fromRight) * 30, window->Pos.y + 15};
    }
    /// Entry of the open popup, by its position from the top.
    void chooseMenu(int index)
    {
        if (index == 0) // the first one is chosen only after a key was pressed
        {
            h.ui.key(ImGuiKey_DownArrow);
            h.ui.key(ImGuiKey_UpArrow);
        }
        for (int i = 0; i < index; ++i)
            h.ui.key(ImGuiKey_DownArrow);
        h.ui.key(ImGuiKey_Enter);
    }
    bool consoleHas(std::string_view text)
    {
        return std::ranges::any_of(h.devices.console().lines(),
                                   [&](const device::ConsoleLine& line) { return line.text.contains(text); });
    }

    test::MainUiHarness h;
    std::shared_ptr<MockHub> hub;
    PlannedPicker* picker = nullptr;
};

} // namespace

TEST_CASE("Connecting with the dialog")
{
    Setup s;
    s.h.world->setInRange("AA:01", s.hub);
    s.h.main.commands().run("hub.connect");
    s.h.ui.frames(5);
    CHECK(s.h.main.dialogs().isOpen());
    CHECK(s.h.devices.isScanning());
    REQUIRE(s.h.waitFor([&] { return s.h.devices.found().size() == 1; }));
    s.h.ui.type("zzz"); // matches nothing
    s.h.ui.key(ImGuiKey_Escape);
    REQUIRE(s.h.main.dialogs().isOpen()); // the first Escape clears the search
    s.h.ui.frames(5);

    const ImGuiWindow* list = nullptr;
    for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
    {
        if (window->Active && std::string_view(window->Name).contains("/devices_"))
            list = window;
    }
    REQUIRE(list);
    // Title "USB" with its note, title "Bluetooth", and the only row.
    const float y = list->DC.CursorMaxPos.y - 12;
    s.h.ui.click({list->Pos.x + 60, y});
    REQUIRE(s.h.waitFor([&] { return s.h.devices.active() != nullptr; }));
    s.h.ui.frames(5);
    CHECK_FALSE(s.h.main.dialogs().isOpen());
    CHECK_FALSE(s.h.devices.isScanning());
    CHECK(s.h.devices.active()->link() == LinkKind::Bluetooth);
}

TEST_CASE("The dialog shows what is wrong")
{
    Setup s;
    s.h.world->bluetoothError = base::fail(device::errors::kBluetoothOff, "off").error();
    s.h.main.commands().run("hub.connect");
    REQUIRE(s.h.waitFor([&] { return s.h.devices.scanError().has_value(); }));
    s.h.ui.frames(5);
    CHECK(s.h.main.dialogs().isOpen());
    s.h.devices.connect({.link = LinkKind::Serial, .address = "/dev/ttyACM9"});
    s.h.ui.frames(5);
    CHECK(s.h.devices.connectError());
    s.h.ui.key(ImGuiKey_Escape);
    s.h.ui.key(ImGuiKey_Escape);
    s.h.ui.frames(3);
    CHECK_FALSE(s.h.main.dialogs().isOpen());
}

TEST_CASE("The inspector asks for live values only while it can be seen")
{
    Setup s;
    Session& session = s.connect();
    CHECK_FALSE(s.hub->isWatched()); // behind the files
    s.h.main.panels().show("inspector");
    REQUIRE(s.h.waitFor([&] { return s.hub->isWatched(); }));
    s.hub->emitLive({.battery = device::LiveFrame::Battery{7000, 55, 1}});
    CHECK(s.h.waitFor([&] { return session.live().battery && session.live().battery->percent == 55; }));

    s.h.main.panels().setOpen("inspector", false);
    CHECK(s.h.waitFor([&] { return !s.hub->isWatched(); }));
    s.h.main.panels().setOpen("inspector", true);
    CHECK(s.h.waitFor([&] { return s.hub->isWatched(); }));
    s.h.main.panels().hideAll(); // the window is minimised, and draws no more
    for (int i = 0; i < 500 && s.hub->isWatched(); ++i)
        std::this_thread::sleep_for(2ms);
    CHECK_FALSE(s.hub->isWatched());
}

// ── Console ──────────────────────────────────────────────────────────────────────────────

TEST_CASE("Python in the console, with history")
{
    Setup s;
    Session& session = s.connect();
    std::vector<std::string> executed;
    s.hub->execute = [&](const std::string& code) -> std::string {
        executed.push_back(code);
        if (code == "1/0")
            throw std::runtime_error("Traceback\nZeroDivisionError");
        return "<" + code + ">\n";
    };
    // A click into the console is enough to type.
    const ImGuiWindow* console = ImGui::FindWindowByID(ImHashStr("###panel:console"));
    s.h.ui.click({console->Pos.x + 200, console->Pos.y + console->Size.y / 2});
    s.h.ui.type("a=1");
    s.h.ui.key(ImGuiKey_Enter);
    REQUIRE(s.h.waitFor([&] { return s.consoleHas("<a=1>"); }));
    CHECK(s.consoleHas(">>> a=1"));
    s.h.ui.frames(5);
    s.h.ui.type("1/0"); // still in the field
    s.h.ui.key(ImGuiKey_Enter);
    REQUIRE(s.h.waitFor([&] { return s.consoleHas("ZeroDivisionError"); }));
    s.h.ui.frames(5);

    s.h.ui.type("draft");
    for (const ImGuiKey key : {ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_Enter})
        s.h.ui.key(key);
    REQUIRE(s.h.waitFor([&] { return executed.size() == 3; }));
    CHECK(executed.back() == "a=1");
    s.h.ui.frames(5);
    s.h.ui.type("new");
    for (const ImGuiKey key : {ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_Enter})
        s.h.ui.key(key);
    REQUIRE(s.h.waitFor([&] { return executed.size() == 4; }));
    CHECK(executed.back() == "new"); // what was being written comes back

    s.h.ui.frames(5);
    s.h.ui.key(ImGuiMod_Ctrl | ImGuiKey_L);
    CHECK(s.h.devices.console().lines().empty());
    CHECK_FALSE(session.isRunning());
}

TEST_CASE("Console text can be selected, searched and copied")
{
    test::UiHarness h({640, 300});
    device::ConsoleLog log;
    log.append(device::ConsoleKind::Output, "first line\nÁrvíztűrő tükör\nlast one\n", "A");
    ui::ConsoleView view(log);
    ui::ConsoleView::Options options;
    h.content = [&] {
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({640, 300});
        ImGui::Begin("console", nullptr, ImGuiWindowFlags_NoDecoration);
        view.draw(options);
        ImGui::End();
    };
    h.frames(5);
    const ImGuiWindow* text = ImGui::GetCurrentContext()->Windows.back();
    const ImVec2 origin = text->DC.CursorStartPos;
    ImGui::PushFont(ui::fonts().code, ui::kSmallTextSize);
    const float advance = ImGui::CalcTextSize("M").x;
    const float height = std::ceil(ImGui::GetFontSize() * 1.25f);
    ImGui::PopFont();
    const auto at = [&](int line, float column) {
        return ImVec2(origin.x + column * advance, origin.y + (static_cast<float>(line) + 0.5f) * height);
    };

    h.drag(at(0, 6), at(1, 4));
    CHECK(view.selection() == "line\nÁrví");
    h.key(ImGuiMod_Ctrl | ImGuiKey_C);
    CHECK(std::string(ImGui::GetClipboardText()) == "line\nÁrví");
    h.doubleClick(at(1, 12));
    CHECK(view.selection() == "tükör");
    h.key(ImGuiMod_Ctrl | ImGuiKey_A);
    CHECK(view.selection() == "first line\nÁrvíztűrő tükör\nlast one");
    h.click(at(2, 2));
    CHECK(view.selection().empty());

    view.setQuery("L");
    CHECK(view.matches() == 2);
    CHECK(view.currentMatch() == 2); // the newest
    view.showMatch(1);
    CHECK(view.currentMatch() == 1);
    view.setQuery("ő t");
    CHECK(view.matches() == 1);
    view.setQuery("nothing");
    CHECK(view.matches() == 0);
    CHECK(view.currentMatch() == 0);

    // A filter for one hub, and what is shown before the lines.
    log.append(device::ConsoleKind::Output, "of B\n", "B");
    log.note("for all");
    options.device = "A";
    h.frames(2);
    CHECK(view.text() == "first line\nÁrvíztűrő tükör\nlast one\n[for all]\n");
    options.device.clear();
    options.name = [](const std::string& device) { return "Hub " + device; };
    h.frames(2);
    CHECK(view.text().ends_with("[Hub A] last one\n[Hub B] of B\n[for all]\n"));
}

TEST_CASE("The console follows its end until the user scrolls up")
{
    test::UiHarness h({640, 300});
    device::ConsoleLog log;
    ui::ConsoleView view(log);
    h.content = [&] {
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({640, 300});
        ImGui::Begin("console", nullptr, ImGuiWindowFlags_NoDecoration);
        view.draw({});
        ImGui::End();
    };
    const auto scroll = [] { return ImGui::GetCurrentContext()->Windows.back()->Scroll.y; };
    const auto add = [&](int count) {
        for (int i = 0; i < count; ++i)
            log.append(device::ConsoleKind::Output, "line\n");
        h.frames(3);
    };
    add(100);
    const float end = scroll();
    CHECK(end > 1000);
    add(10);
    CHECK(scroll() > end);
    h.moveMouse({300, 150});
    h.wheel(3);
    h.frames(20);
    CHECK_FALSE(view.isAtEnd());
    const float up = scroll();
    add(50);
    CHECK(scroll() == up);
    view.goToEnd();
    h.frames(3);
    CHECK(view.isAtEnd());
    CHECK(scroll() > up + 500);

    // Long lines are wrapped: more rows than lines.
    log.clear();
    log.append(device::ConsoleKind::Output, std::string(4000, 'x') + "\n");
    h.frames(3);
    CHECK(scroll() > 300);
}

TEST_CASE("Ten thousand lines are drawn quickly")
{
    test::UiHarness h({1000, 600});
    device::ConsoleLog log;
    for (int i = 0; i < 10'000; ++i)
        log.append(device::ConsoleKind::Output,
                   "\x1B[32mline\x1B[0m " + std::to_string(i) + std::string(80, '.') + "\n");
    ui::ConsoleView view(log);
    h.content = [&] {
        ImGui::SetNextWindowSize({1000, 600});
        ImGui::Begin("console");
        view.draw({});
        ImGui::End();
    };
    h.frames(5);
    const auto start = std::chrono::steady_clock::now();
    h.frames(100);
    const std::chrono::duration<double, std::milli> time = std::chrono::steady_clock::now() - start;
    MESSAGE("one frame takes ", time.count() / 100, " ms");
    CHECK(time.count() / 100 < 20); // a debug build with sanitizers needs some
}

// ── Files ────────────────────────────────────────────────────────────────────────────────

TEST_CASE("Looking at files on the hub")
{
    Setup s;
    s.connect();
    // Sorted: lib, data.bin, loop.py, main.py
    s.h.ui.doubleClick(s.row(3));
    REQUIRE(s.h.waitFor([&] { return s.h.main.editors().count() == 1; }));
    CHECK(s.h.main.editors().active()->title() == "main.py");
    CHECK_FALSE(s.h.main.editors().active()->isModified());

    s.h.ui.doubleClick(s.row(1)); // no text
    REQUIRE(s.h.waitFor([&] { return s.h.main.dialogs().isOpen(); }));
    CHECK(s.h.main.editors().count() == 1);
    s.h.ui.key(ImGuiKey_Escape);
    s.h.ui.frames(3);

    // Into the folder and back again.
    s.h.ui.click(s.row(0));
    REQUIRE(s.h.waitFor([&] { return Setup::entries() > 0; }));
    s.h.ui.doubleClick(s.row(0));
    REQUIRE(s.h.waitFor([&] { return s.h.main.editors().count() == 2; }));
    CHECK(s.h.main.editors().active()->id().ends_with(":/sd/lib/util.py"));
    const ImGuiWindow* toolbar = Setup::child("panel:deviceFiles", "toolbar");
    s.h.ui.click({toolbar->Pos.x + 18, toolbar->Pos.y + 15});
    REQUIRE(s.h.waitFor([&] { return Setup::entries() > 0; }));
    s.h.ui.doubleClick(s.row(2));
    CHECK(s.h.waitFor([&] { return s.h.main.editors().count() == 3; }));
}

TEST_CASE("Renaming, deleting and creating on the hub")
{
    Setup s;
    s.connect();
    s.h.ui.click(s.row(3));
    s.h.ui.key(ImGuiKey_F2);
    s.h.ui.frames(3);
    s.h.ui.type("start"); // the extension is not selected
    s.h.ui.key(ImGuiKey_Enter);
    CHECK(s.h.waitFor([&] { return s.hub->file("/sd/start.py").has_value(); }));
    CHECK_FALSE(s.hub->file("/sd/main.py"));

    // Delete the folder with what is in it.
    REQUIRE(s.h.waitFor([&] { return Setup::entries() > 0; }));
    s.h.wait(100ms);
    s.h.ui.click(s.row(0), ImGuiMouseButton_Right);
    s.chooseMenu(4); // open, rename, move, delete, delete for good
    REQUIRE(s.h.waitFor([&] { return s.h.main.dialogs().isOpen(); }));
    s.h.ui.key(ImGuiKey_Enter);
    CHECK(s.h.waitFor([&] { return !s.hub->file("/sd/lib/util.py"); }));
    CHECK(s.hub->file("/sd/start.py"));
    CHECK(s.hub->trash().empty());

    s.h.wait(100ms);
    s.h.ui.click(Setup::tool("panel:deviceFiles", 1));
    REQUIRE(s.h.main.dialogs().isOpen());
    s.h.ui.type("new one");
    s.h.ui.key(ImGuiKey_Enter);
    REQUIRE_FALSE(s.h.main.dialogs().isOpen());
    s.h.wait(100ms);
    std::string names;
    s.h.devices.active()->run<std::vector<device::DirEntry>>(
        [](device::HubClient& client, const std::stop_token&) { return client.listFolder("/sd"); },
        [&](const base::Result<std::vector<device::DirEntry>>& entries) {
            for (const device::DirEntry& entry : entries.value())
                names += (entry.isFolder ? "<" + entry.name + ">" : entry.name) + " ";
        });
    REQUIRE(s.h.waitFor([&] { return !names.empty(); }));
    CHECK(names == "data.bin loop.py <new one> start.py ");
}

TEST_CASE("Deleting on the hub can be undone, for good only with Shift")
{
    Setup s;
    s.connect();
    const auto run = [&](const char* command) {
        s.h.wait(100ms); // the list is read again after every change
        CHECK(s.h.main.commands().run(command));
    };
    s.h.ui.click(s.row(3));
    s.h.ui.key(ImGuiKey_Delete);
    CHECK_FALSE(s.h.main.dialogs().isOpen());
    REQUIRE(s.h.waitFor([&] { return !s.hub->file("/sd/main.py"); }));
    CHECK(s.hub->trash().size() == 1);
    run("edit.undo");
    REQUIRE(s.h.waitFor([&] { return s.hub->file("/sd/main.py") == "print(\"hi\")\n"; }));
    run("edit.redo");
    REQUIRE(s.h.waitFor([&] { return !s.hub->file("/sd/main.py"); }));

    // Somebody else has made a file with this name: it stays, and the step can be tried again.
    s.hub->setFile("/sd/main.py", "new");
    run("edit.undo");
    REQUIRE(s.h.waitFor([&] { return s.h.main.notices().count() > 0; }));
    CHECK(s.hub->file("/sd/main.py") == "new");
    s.h.wait(100ms);
    CHECK(s.h.main.undoStore().canUndo());

    // Not while a program runs.
    Session& session = *s.h.devices.active();
    session.run<void>([](device::HubClient& client, const std::stop_token&) { return client.run("/sd/loop.py"); });
    REQUIRE(s.h.waitFor([&] { return session.isRunning(); }));
    run("edit.undo");
    s.h.wait(50ms);
    CHECK(s.hub->trash().size() == 1);
    s.h.main.commands().run("hub.stop");
    REQUIRE(s.h.waitFor([&] { return !session.isRunning(); }));

    // For good: asks, and there is no step for it.
    s.h.wait(100ms);
    s.h.ui.click(s.row(2));
    s.h.ui.key(ImGuiMod_Shift | ImGuiKey_Delete);
    REQUIRE(s.h.main.dialogs().isOpen());
    s.h.ui.key(ImGuiKey_Enter);
    REQUIRE(s.h.waitFor([&] { return !s.hub->file("/sd/loop.py"); }));
    CHECK(s.hub->trash().size() == 1);
}

TEST_CASE("The trash of the hub")
{
    Setup s;
    s.connect();
    const auto trash = [&](const char* path) {
        s.h.devices.active()->run<std::string>(
            [path](device::HubClient& client, const std::stop_token&) { return client.moveToTrash(path); });
        const std::size_t before = s.hub->trash().size();
        REQUIRE(s.h.waitFor([&] { return s.hub->trash().size() == before + 1; }));
    };
    trash("/sd/main.py");
    trash("/sd/lib");
    trash("/sd/data.bin");
    s.h.ui.click(Setup::tool("panel:deviceFiles", 3));
    REQUIRE(s.h.waitFor([&] { return Setup::entries() > 0; }));
    s.h.wait(100ms);

    // All at the same second: in the order the hub gave them, the newest first.
    s.h.ui.click(s.row(1), ImGuiMouseButton_Right);
    s.chooseMenu(0);
    REQUIRE(s.h.waitFor([&] { return s.hub->file("/sd/lib/util.py").has_value(); }));
    s.h.wait(100ms);
    s.h.ui.click(s.row(0));
    CHECK(s.h.main.commands().run("edit.undo")); // the restoring
    REQUIRE(s.h.waitFor([&] { return s.hub->trash().size() == 3; }));
    CHECK(s.h.main.commands().run("edit.redo"));
    REQUIRE(s.h.waitFor([&] { return s.hub->file("/sd/lib/util.py").has_value(); }));

    // The place is taken: asks for another one.
    s.hub->setFile("/sd/main.py", "new");
    s.h.wait(100ms);
    s.h.ui.click(s.row(1), ImGuiMouseButton_Right);
    s.chooseMenu(0);
    REQUIRE(s.h.waitFor([&] { return s.h.main.dialogs().isOpen(); }));
    s.h.ui.frames(3);
    s.h.ui.key(ImGuiMod_Ctrl | ImGuiKey_A);
    s.h.ui.type("/sd/old.py");
    s.h.ui.key(ImGuiKey_Enter);
    REQUIRE(s.h.waitFor([&] { return s.hub->file("/sd/old.py") == "print(\"hi\")\n"; }));
    CHECK(s.hub->file("/sd/main.py") == "new");

    // Empty it.
    s.h.wait(100ms);
    s.h.ui.click(Setup::tool("panel:deviceFiles", 1));
    REQUIRE(s.h.main.dialogs().isOpen());
    s.h.ui.key(ImGuiKey_Enter);
    REQUIRE(s.h.waitFor([&] { return s.hub->trash().empty(); }));

    // And back to the files.
    s.h.wait(100ms);
    const ImGuiWindow* toolbar = Setup::child("panel:deviceFiles", "toolbar");
    s.h.ui.click({toolbar->Pos.x + 18, toolbar->Pos.y + 15});
    s.h.wait(100ms);
    s.h.ui.doubleClick(s.row(2));
    CHECK(s.h.waitFor([&] { return s.h.main.editors().count() == 1; }));
    CHECK(s.h.main.editors().active()->title() == "main.py");
}

TEST_CASE("Uploading, renaming and new folders can be undone")
{
    Setup s;
    s.connect();
    const test::TemporaryDirectory folder;
    const auto local = folder.path() / "main.py";
    REQUIRE(base::writeFile(local, "from the computer"));
    s.picker->choice = local;
    s.h.ui.click(Setup::tool("panel:deviceFiles", 2));
    REQUIRE(s.h.main.dialogs().isOpen());
    s.h.ui.key(ImGuiKey_Enter);
    REQUIRE(s.h.waitFor([&] { return s.hub->file("/sd/main.py") == "from the computer"; }));
    s.h.wait(100ms);
    s.h.ui.click(Setup::tool("panel:deviceFiles", 0));
    CHECK(s.h.main.commands().run("edit.undo"));
    REQUIRE(s.h.waitFor([&] { return s.hub->file("/sd/main.py") == "print(\"hi\")\n"; }));
    s.h.wait(100ms);
    CHECK(s.h.main.commands().run("edit.redo"));
    REQUIRE(s.h.waitFor([&] { return s.hub->file("/sd/main.py") == "from the computer"; }));

    s.h.wait(100ms);
    s.h.ui.click(s.row(3));
    s.h.ui.key(ImGuiKey_F2);
    s.h.ui.frames(3);
    s.h.ui.type("loop"); // is there already
    s.h.ui.key(ImGuiKey_Enter);
    REQUIRE(s.h.waitFor([&] { return s.h.main.dialogs().isOpen(); }));
    s.h.ui.key(ImGuiKey_Escape);
    CHECK(s.hub->file("/sd/loop.py") == "while True: pass");
    s.h.wait(100ms);
    s.h.ui.click(s.row(3));
    s.h.ui.key(ImGuiKey_F2);
    s.h.ui.frames(3);
    s.h.ui.type("start");
    s.h.ui.key(ImGuiKey_Enter);
    REQUIRE(s.h.waitFor([&] { return s.hub->file("/sd/start.py").has_value(); }));
    s.h.wait(100ms);
    CHECK(s.h.main.commands().run("edit.undo"));
    REQUIRE(s.h.waitFor([&] { return s.hub->file("/sd/main.py").has_value(); }));

    s.h.wait(100ms);
    s.h.ui.click(Setup::tool("panel:deviceFiles", 1));
    s.h.ui.type("new one");
    s.h.ui.key(ImGuiKey_Enter);
    s.h.wait(100ms);
    s.h.ui.click(s.row(1)); // lib, new one: look into it
    s.h.wait(100ms);
    CHECK(s.h.main.commands().run("edit.undo"));
    REQUIRE(s.h.waitFor([&] { return !s.hub->trash().empty() && s.hub->trash().back().path == "/sd/new one"; }));
    // The panel does not stay in a folder that is gone.
    s.h.wait(100ms);
    s.h.ui.doubleClick(s.row(3));
    CHECK(s.h.waitFor([&] { return s.h.main.editors().count() == 1; }));
}

TEST_CASE("Older firmware has no trash: deleting asks")
{
    Setup s({{"/sd/lib/util.py", "x = 1\n"}, {"/sd/main.py", "1"}, {"/sd/z.py", "2"}}, 8);
    s.connect();
    s.h.ui.click(s.row(1));
    s.h.ui.key(ImGuiKey_Delete);
    REQUIRE(s.h.main.dialogs().isOpen());
    s.h.ui.key(ImGuiKey_Enter);
    REQUIRE(s.h.waitFor([&] { return !s.hub->file("/sd/main.py"); }));
    s.h.wait(100ms);
    CHECK_FALSE(s.h.main.undoStore().canUndo());
}

TEST_CASE("Uploading and downloading")
{
    Setup s;
    s.connect();
    const test::TemporaryDirectory folder;
    const auto local = folder.path() / "main.py";
    REQUIRE(base::writeFile(local, "print(\"from the computer\")\n"));

    s.picker->choice = local;
    s.h.ui.click(Setup::tool("panel:deviceFiles", 2));
    CHECK(s.picker->last.mode == ui::PickRequest::Mode::OpenFile);
    REQUIRE(s.h.main.dialogs().isOpen()); // there is one with this name
    CHECK(s.hub->file("/sd/main.py") == "print(\"hi\")\n");
    s.h.ui.key(ImGuiKey_Enter);
    CHECK(s.h.waitFor([&] { return s.hub->file("/sd/main.py") == "print(\"from the computer\")\n"; }));

    s.h.wait(100ms);
    s.picker->choice = folder.path() / "copy.py";
    s.h.ui.click(s.row(3), ImGuiMouseButton_Right);
    s.chooseMenu(1); // view, download
    CHECK(s.h.waitFor([&] { return std::filesystem::exists(folder.path() / "copy.py"); }));
    CHECK(s.picker->last.fileName == "main.py");
    CHECK(s.h.waitFor([&] { return base::readFile(folder.path() / "copy.py") == "print(\"from the computer\")\n"; }));
}

TEST_CASE("Files are not changed while a program runs")
{
    Setup s;
    Session& session = s.connect();
    session.run<void>([](device::HubClient& client, const std::stop_token&) { return client.run("/sd/loop.py"); });
    REQUIRE(s.h.waitFor([&] { return session.isRunning(); }));
    s.h.ui.click(Setup::tool("panel:deviceFiles", 1));
    CHECK_FALSE(s.h.main.dialogs().isOpen());
    s.h.main.commands().run("hub.stop");
    REQUIRE(s.h.waitFor([&] { return !session.isRunning(); }));
    s.h.ui.click(Setup::tool("panel:deviceFiles", 1));
    CHECK(s.h.main.dialogs().isOpen());
}

TEST_CASE("The hub goes while everything is open")
{
    Setup s;
    s.connect();
    s.hub->setFaults({.holdTransfers = true});
    s.h.ui.doubleClick(s.row(3));
    REQUIRE(s.h.waitFor([&] { return s.hub->transfersHeld() == 1; }));
    CHECK_FALSE(s.h.main.notices().empty());
    s.h.world->unplug("/dev/ttyACM0");
    REQUIRE(s.h.waitFor([&] { return s.h.devices.sessions().empty(); }));
    s.h.ui.frames(10);
    CHECK(s.consoleHas("connection lost: Rex"));
    CHECK(s.h.main.notices().empty()); // nothing hangs around
    CHECK_FALSE(s.h.main.commands().run("hub.disconnect"));
}

TEST_CASE("Hubs seen before connect with a click, or are looked for")
{
    Setup s;
    s.connect();
    s.h.main.commands().run("hub.disconnect");
    REQUIRE(s.h.waitFor([&] { return s.h.devices.sessions().empty(); }));
    s.h.main.panels().show("devices");
    s.h.ui.frames(3);
    const ImGuiWindow* list = Setup::child("panel:devices", "list");
    REQUIRE(list);
    const ImVec2 row(list->Pos.x + 80, list->DC.CursorMaxPos.y - 20);
    s.h.ui.click(row);
    REQUIRE(s.h.waitFor([&] { return s.h.devices.active() != nullptr; }));

    s.h.main.commands().run("hub.disconnect");
    REQUIRE(s.h.waitFor([&] { return s.h.devices.sessions().empty(); }));
    s.h.world->unplug("/dev/ttyACM0");
    s.h.wait(50ms);
    s.h.ui.click(row);
    CHECK(s.h.main.dialogs().isOpen());
}

TEST_CASE("Firmware: newer firmware is offered after connecting; the update window runs it through")
{
    test::MainUiHarness h;
    // A folder as the firmware server, and a fake esptool.
    const fs::path server = h.folder() / "server";
    REQUIRE(base::writeFile(server / "hub" / "v2.8.0" / "manifest.json",
                            R"({"name": "B2OP Hub", "version": "2.8.0", "builds": [{"chipFamily": "ESP32-S3", "parts": [{"path": "micropython.bin", "offset": 65536}]}]})"));
    REQUIRE(base::writeFile(server / "hub" / "v2.8.0" / "micropython.bin", std::string(2000, 'x')));
    REQUIRE(base::writeFile(server / "manifest.json",
                            R"({"B2OP Hub": {"1.0.0": {"latestFwVersion": "v2.8.0", "manifestFile": "hub/v2.8.0/manifest.json", "folder": "hub", "bootHint": "Hold BOOT."}}})"));
    h.settings.settings().set(settings::kFirmwareCatalogUrl, base::fileUrl(server / "manifest.json"));
    h.settings.settings().set(settings::kFirmwareNotifications, true);
    const fs::path fake = h.folder() / ("esptool" + test::helperProgram().extension().string());
    fs::copy_file(test::helperProgram(), fake);
    fs::path script = fake;
    script += ".fake.json";
    REQUIRE(base::writeFile(script, R"({"version": {"output": ["esptool v5.7.0\n"]}, "chip-id": {"output": ["Chip type: ESP32-S3 (QFN56)\n"]},
        "write-flash": {"output": ["Writing at 0x00010000 [=>] 50.0%\r", 300, "Wrote 2000 bytes at 0x00010000\nHash of data verified.\n"]}})"));
    h.settings.settings().setTool(base::Tool::Esptool, fake);

    MockHub::Options options;
    options.chipId = "0000000000AA";
    options.firmware = "v2.7.0";
    auto hub = std::make_shared<MockHub>(std::move(options));
    h.world->plug("/dev/ttyACM0", hub);
    REQUIRE(h.waitFor([&] { return h.devices.found().size() == 1; }));
    h.devices.connect(h.devices.found()[0]);
    REQUIRE(h.waitFor([&] { return h.devices.active() != nullptr; }));
    const std::string key = h.devices.active()->key();

    // The offer: Later keeps it quiet for a day.
    const bool offered = h.waitFor([&] { return h.main.dialogs().isOpen(); });
    INFO("catalog " << h.main.firmware().catalog().entries().size() << " fw " << h.devices.active()->hello().firmware << " board "
                    << h.devices.active()->hello().boardName << "|" << h.devices.active()->hello().boardVersion << " url " << h.main.firmware().catalogUrl());
    REQUIRE(offered);
    h.ui.key(ImGuiKey_Escape);
    h.ui.frames(3);
    CHECK_FALSE(h.main.dialogs().isOpen());

    // The window, for the hub: its board and port chosen.
    ui::FirmwareUi& fw = h.main.firmware();
    fw.open(key);
    REQUIRE(h.waitFor([&] { return fw.catalog().find("B2OP Hub", "1.0.0") != nullptr; }));
    h.ui.frames(3);
    CHECK(h.main.dialogs().isOpen());
    fw.startUpdate(460800);
    REQUIRE(h.waitFor([&] { return fw.updater().phase() == firmware::Updater::Phase::Writing; }));
    h.ui.frames(2);
    hub->setFirmware("v2.8.0");
    REQUIRE(h.waitFor([&] { return !fw.updater().running(); }));
    CHECK(fw.updater().phase() == firmware::Updater::Phase::Done);
    CHECK(h.devices.find(key) != nullptr);
    h.ui.frames(3);
}

