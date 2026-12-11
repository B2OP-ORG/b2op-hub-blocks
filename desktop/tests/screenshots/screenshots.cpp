// Writes pictures of the interface, to look at it without starting the program and to compare
// before and after a change:
//
//   b2op_screenshots <folder>

#include "MainUiHarness.h"
#include "i18n/Translations.h"
#include "ui/Look.h"

#include <cstdio>
#include <string>

using namespace b2op;
using test::MainUiHarness;

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        std::fputs("Usage: b2op_screenshots <folder>\n", stderr);
        return 2;
    }
    const std::filesystem::path folder = argv[1];
    const auto save = [&](MainUiHarness& h, const std::string& name) {
        test::writeQoi(folder / (name + ".qoi"), h.ui.picture());
        std::printf("%s\n", name.c_str());
    };

    {
        MainUiHarness h;
        save(h, "main");
        h.main.commands().run("file.newText");
        h.ui.frames(5);
        h.ui.type("from hub import ports\n\nprint(\"Árvíztűrő\")\n");
        save(h, "editor");
        h.main.notices().show(ui::NoticeKind::Success, "The project was uploaded to <b>Robot 1</b>.");
        h.main.notices().show(ui::NoticeKind::Error, "The hub does not answer.");
        const auto progress = h.main.notices().startProgress("Uploading project");
        progress->setDetail("main.py, 12 KB of 40 KB");
        progress->setFraction(0.3f);
        progress->setCancel([] {});
        h.main.requestQuit();
        save(h, "dialog");
    }
    {
        MainUiHarness h;
        h.ui.click({60, 12});
        save(h, "menu");
        h.ui.key(ImGuiKey_Escape);
        h.ui.key(ImGuiKey_Escape);
        h.ui.key(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_P);
        h.ui.type("zoo");
        save(h, "palette");
    }
    for (const bool hungarianLight : {false, true})
    {
        MainUiHarness h({1280, 800}, hungarianLight ? 1.5f : 1.0f);
        if (hungarianLight)
        {
            h.settings.settings().set(settings::kLanguage, "hu");
            h.settings.settings().set(settings::kDarkMode, false);
        }
        using Section = ui::SettingsWindow::Section;
        for (const auto& [name, section] : {std::pair{"general", Section::General},
                                            {"code", Section::Code},
                                            {"run", Section::Run},
                                            {"shortcuts", Section::Shortcuts},
                                            {"tools", Section::Tools}})
        {
            h.main.settingsWindow().open(section);
            save(h, std::string("settings-") + name + (hungarianLight ? "-hu-light-150" : ""));
        }
    }
    for (const bool dark : {true, false})
    {
        MainUiHarness h({1280, 800}, 1, true);
        h.settings.settings().set(settings::kDarkMode, dark);
        h.ui.frames(3);
        const char* const pages[] = {"buttons", "fields", "lists", "signs", "dialogs", "canvas"};
        const float x[] = {100, 165, 222, 275, 335, 405};
        for (int i = 0; i < 6; ++i)
        {
            h.ui.click({x[i], 100});
            save(h, std::string("gallery-") + pages[i] + (dark ? "" : "-light"));
        }
    }
    for (const bool hungarianLight : {false, true})
    {
        // With simulated hubs, as a user would see them.
        MainUiHarness h({1280, 800}, hungarianLight ? 1.25f : 1.0f);
        h.settings.settings().set(settings::kSimulatedHubs, true);
        if (hungarianLight)
        {
            h.settings.settings().set(settings::kLanguage, "hu");
            h.settings.settings().set(settings::kDarkMode, false);
        }
        const std::string suffix = hungarianLight ? "-hu-light-125" : "";
        h.world->plug("/dev/ttyACM0", nullptr);
        h.world->setInRange("AA:BB:CC:00:00:01",
                            std::make_shared<device::MockHub>(device::MockHub::Options{.name = "Rex"}));
        h.ui.frames(3);
        h.main.commands().run("hub.connect");
        h.waitFor([&] { return h.devices.found().size() == 5; });
        save(h, "connect" + suffix);
        h.ui.key(ImGuiKey_Escape);
        for (const char* name : {"Sim 1", "Sim S3"})
        {
            h.devices.connect({.link = device::LinkKind::Simulated, .address = name});
            h.waitFor([&] { return h.devices.connecting() == 0; });
        }
        device::Session& session = *h.devices.active();
        session.run<void>([](device::HubClient& client, const std::stop_token&) {
            return client.execute("print(\"\x1B[32mgreen\x1B[0m and \x1B[1;31mred\x1B[0m, Árvíztűrő\")");
        });
        session.run<void>(
            [](device::HubClient& client, const std::stop_token&) { return client.run("/sd/hello/main.py"); });
        h.waitFor([&] { return session.isRunning() && !session.live().portValues.empty(); });
        h.wait(std::chrono::milliseconds(1200));
        save(h, "devices" + suffix);
    }
    {
        MainUiHarness h({1366, 768}, 2);
        save(h, "main-1366x768-200");
    }
    return 0;
}
