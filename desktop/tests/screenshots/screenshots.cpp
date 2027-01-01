// Writes pictures of the interface, to look at it without starting the program and to compare
// before and after a change:
//
//   b2op_screenshots <folder>

#include "MainUiHarness.h"
#include "scene/Codegen.h"
#include "scene/Model.h"
#include "base/Files.h"
#include "base/Process.h"
#include "docs/DocsUi.h"
#include "docs/ExamplesUi.h"
#include "docs/SetupPage.h"
#include "device/ErrorKeys.h"
#include "editor/CodeEditor.h"
#include "editor/LanguageUi.h"
#include "projects/FileDocument.h"
#include "projects/scene/ImageEditor.h"
#include "projects/scene/SceneEditor.h"
#include "imaging/Imaging.h"
#include "projects/ProjectUi.h"
#include "blocks/BlockCanvas.h"
#include "lsp/Stubs.h"
#include "i18n/Translations.h"
#include "project/Workbench.h"
#include "settings/Schema.h"
#include "ui/Look.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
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

    for (const bool dark : {true, false})
    {
        // The documentation: a guide with cards and tables, the reference, a narrow page.
        MainUiHarness h;
        h.settings.settings().set(settings::kDarkMode, dark);
        const std::string look = dark ? "dark" : "light";
        h.main.panels().show("docs");
        h.waitFor([&] { return h.main.docs().content() != nullptr; });
        const auto view = [&]() -> ui::DocView& { return dynamic_cast<ui::DocDocument&>(*h.main.editors().active()).view(); };
        h.main.docs().open("guide:scenes");
        h.ui.frames(5);
        view().selectAll();
        save(h, "docs-guide-" + look);
        h.main.docs().open("guide:motors");
        save(h, "docs-cards-" + look);
        h.main.docs().open("api:lpf2.device_type");
        save(h, "docs-table-" + look);
        h.main.docs().open("api:lpf2.devices#basic_motor");
        save(h, "docs-reference-" + look);
        h.ui.resize({760, 700});
        h.main.docs().open("api:hub.board");
        save(h, "docs-narrow-" + look);
    }
    // Finding help: the start page, search, F1 beside the code, an example, the setup page.
    for (const bool dark : {true, false})
    {
        MainUiHarness h;
        h.settings.settings().set(settings::kDarkMode, dark);
        const std::string look = dark ? "dark" : "light";
        h.main.commands().run("help.examples");
        h.waitFor([&] { return h.main.examples().examples() != nullptr && h.main.docs().content() != nullptr; });
        save(h, "help-start-" + look);
        h.main.examples().open("project_demo");
        save(h, "help-example-" + look);
        h.main.docs().search("motor speed");
        h.ui.frames(5);
        save(h, "help-search-" + look);
        const std::filesystem::path robot =
            h.main.workbench().createProject(h.main.workbench().defaultWorkspace(), "Robot", project::FileMode::Python).value();
        (void)base::writeFile(robot / "main.py", "import hub\n\nhub.lcd.backlight(3)\n");
        int id = 0;
        h.main.projects().openFolder(robot, [&](int opened) { id = opened; });
        h.waitFor([&] { return id != 0; });
        h.main.projects().openFile(id, "main.py");
        h.ui.frames(5);
        auto* file = dynamic_cast<ui::FileDocument*>(h.main.editors().active());
        file->editor()->focus();
        h.ui.frames(3);
        file->editor()->setCursor({2, 10});
        h.ui.key(ImGuiKey_F1);
        save(h, "help-f1-" + look);
        h.world->bluetoothError = base::fail(device::errors::kBluetoothOff, "off").error();
        h.world->plug("/dev/ttyACM0", nullptr);
        h.world->portErrors["/dev/ttyACM0"] = base::fail(device::errors::kPortDenied, "denied", {{"port", "/dev/ttyACM0"}}).error();
        h.settings.settings().setTool(base::Tool::Python, "/no/such/python");
        h.ui.resize({1280, 1100});
        h.main.commands().run("help.checkSetup");
        auto* setup = dynamic_cast<ui::SetupPage*>(h.main.editors().active());
        h.waitFor([&] { return !setup->isChecking(); });
        save(h, "help-setup-" + look);
    }
    {
        MainUiHarness h;
        save(h, "main");
        // A panel dragged into the explorer's sidebar, then the same with the secondary hidden.
        {
            const ImGuiWindow* outline = ImGui::FindWindowByID(ImHashStr("###panel:outline"));
            const ui::ShellBox panel = h.main.panels().rects().panel;
            h.ui.moveMouse({panel.x0 + 20, panel.y0 + 19});
            h.ui.press();
            for (int i = 1; i <= 8; ++i)
                h.ui.moveMouse({panel.x0 + 20 + (outline->Pos.x + 60 - panel.x0 - 20) * i / 8.0f,
                                panel.y0 + 19 + (outline->Pos.y + 5 - panel.y0 - 19) * i / 8.0f});
            save(h, "shell-drag");
            h.main.commands().run("view.toggleSecondary");
            h.ui.moveMouse({1270, 300});
            save(h, "shell-drag-edge");
            h.ui.key(ImGuiKey_Escape);
            h.ui.release();
            h.main.commands().run("view.toggleSecondary");
            h.ui.frames(3);
            h.main.panels().floatView("outline");
            h.ui.frames(3);
            save(h, "shell-floating");
            h.main.panels().dockView("outline");
            h.ui.frames(3);
        }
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
    // The menu bar as the title bar, with the mouse on the close button, and maximised.
    {
        MainUiHarness h({1280, 800}, 1, false, {}, true);
        const ImGuiWindow* bar = ImGui::FindWindowByName("##MainMenuBar");
        const ImRect rect = bar->MenuBarRect();
        h.ui.moveMouse({rect.Max.x - 5, rect.GetCenter().y});
        h.ui.frames(3);
        save(h, "titleBar");
        h.maximised = true;
        h.ui.moveMouse({rect.Max.x - std::round(rect.GetHeight() * 1.5f) * 2.5f, rect.GetCenter().y});
        h.ui.frames(3);
        save(h, "titleBarMaximised");
    }
    // The code editor with the language server, when ty is installed.
    const std::vector<std::filesystem::path> ty = base::findPrograms("ty", base::Environment::forExternalPrograms());
    for (const bool light : {false, true})
    {
        if (ty.empty())
            break;
        test::TemporaryDirectory dir;
        const std::filesystem::path cache = dir.path() / "cache";
        MainUiHarness h({1280, 800}, 1, false, [&]() -> base::Result<lsp::LanguageService::Setup> {
            base::Result<lsp::StubLayout> stubs = lsp::prepareStubs(B2OP_STUBS, cache);
            if (!stubs)
                return base::fail(stubs.error());
            return lsp::LanguageService::Setup{{ty.front(), {"server"}, {}}, *stubs, ""};
        });
        h.settings.settings().set(settings::kDarkMode, !light);
        const std::filesystem::path project =
            h.main.workbench().createProject(h.main.workbench().defaultWorkspace(), "Robot", project::FileMode::Python).value();
        (void)base::writeFile(project / "main.py",
                              "import hub, time\nfrom lpf2 import devices\n\n\n@hub.buttons.on(\"center\")\n"
                              "def pressed():\n    \"\"\"Stops the motor.\"\"\"\n    motor.startPower(0)\n\n\n"
                              "motor = hub.ports.A.device(devices.encoder_motor)\nspeed = 50  # percent\n"
                              "while not hub.buttons.left():\n    motor.startPower(speed)\n"
                              "    hub.lcd.backlight(f\"{speed:>3}\")\n    time.sleep_ms(100)\n");
        int id = 0;
        h.main.projects().openFolder(project, [&](int opened) { id = opened; });
        h.waitFor([&] { return id != 0; });
        h.waitFor([&] { return !h.main.language().service().diagnostics().empty(); });
        h.wait(std::chrono::milliseconds(800));
        const std::string suffix = light ? "-light" : "";
        save(h, "code" + suffix);

        // Typing at the end: completion with documentation.
        ImGuiWindow* editor = nullptr;
        for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
        {
            if (window->Active && std::string_view(window->Name).contains("###doc:"))
                editor = window;
        }
        if (!editor)
            continue;
        h.ui.click({editor->Pos.x + 400, editor->Pos.y + 300});
        h.ui.key(ImGuiMod_Ctrl | ImGuiKey_End);
        h.ui.type("\nhub.lcd.");
        h.wait(std::chrono::milliseconds(500));
        h.ui.type("b");
        h.wait(std::chrono::milliseconds(500));
        save(h, "completion" + suffix);
        h.ui.key(ImGuiKey_Escape);
        h.ui.type("acklight(");
        h.wait(std::chrono::milliseconds(600));
        save(h, "signature" + suffix);
        h.ui.key(ImGuiKey_Escape);

        // Hover help over "sleep_ms".
        h.ui.moveMouse({365, 313}); // on "sleep_ms" in line 16
        h.wait(std::chrono::milliseconds(400));
        h.ui.moveMouse({366, 313});
        h.wait(std::chrono::milliseconds(900));
        save(h, "hover" + suffix);

        h.ui.key(ImGuiMod_Ctrl | ImGuiKey_F);
        h.ui.type("speed");
        h.wait(std::chrono::milliseconds(300));
        save(h, "find" + suffix);
    }
    for (const bool light : {false, true})
    {
        // Search and replace in the projects and in the file.
        MainUiHarness h;
        h.settings.settings().set(settings::kDarkMode, !light);
        const std::filesystem::path project =
            h.main.workbench().createProject(h.main.workbench().defaultWorkspace(), "Robot", project::FileMode::Python).value();
        (void)base::writeFile(project / "main.py",
                              "import hub, time\nfrom motor import Motor\n\nSPEED = 50\nmotor = Motor(hub.ports.A)\n"
                              "while not hub.buttons.left():\n    motor.run(SPEED)  # the speed in percent\n"
                              "    time.sleep_ms(100)\n");
        (void)base::writeFile(project / "lib/motor.py",
                              "class Motor:\n    def __init__(self, port):\n        self.port = port\n"
                              "        self.speed = 0\n\n    def run(self, speed):\n        self.speed = speed\n"
                              "        self.port.device().startPower(speed)\n");
        int id = 0;
        h.main.projects().openFolder(project, [&](int opened) { id = opened; });
        h.waitFor([&] { return id != 0; });
        h.main.commands().run("search.replaceInProjects");
        h.ui.frames(3);
        h.ui.type("speed");
        h.main.language().search().options.replacement = "power";
        h.main.language().search().options.query.preserveCase = true;
        h.ui.frames(3);
        // The mouse on a result shows its buttons.
        for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
        {
            if (window->Active && std::string_view(window->Name).contains("###panel:search/results"))
                h.ui.moveMouse({window->Pos.x + 60, window->Pos.y + 32});
        }
        h.ui.frames(3);
        const std::string suffix = light ? "-light" : "";
        save(h, "search" + suffix);

        h.main.projects().openFile(id, "main.py");
        h.ui.frames(3);
        for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
        {
            if (window->Active && std::string_view(window->Name).contains("###doc:"))
                h.ui.click({window->Pos.x + 400, window->Pos.y + 300});
        }
        h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Home);
        h.ui.key(ImGuiMod_Ctrl | ImGuiKey_H);
        h.ui.frames(2);
        h.ui.type("speed");
        h.ui.frames(3);
        save(h, "find-replace" + suffix);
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

        // The first device is the first row of its panel; the tests are in its menu.
        const auto openMenu = [&] {
            const float s = hungarianLight ? 1.25f : 1;
            for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
            {
                if (window->Active && std::string_view(window->Name).contains("###panel:devices/list"))
                {
                    h.ui.click({window->Pos.x + 60 * s, window->Pos.y + 15 * s}, ImGuiMouseButton_Right);
                    break;
                }
            }
        };
        const auto chooseTests = [&] {
            h.ui.key(ImGuiKey_UpArrow); // from below: disconnect, then the tests
            h.ui.key(ImGuiKey_UpArrow);
            h.ui.key(ImGuiKey_Enter);
        };
        openMenu();
        save(h, "device-menu" + suffix);
        chooseTests();
        save(h, "hardware-tests" + suffix);
        h.ui.key(ImGuiKey_UpArrow); // from the start button to the options
        h.ui.key(ImGuiKey_UpArrow);
        h.ui.key(ImGuiKey_Space);
        save(h, "hardware-tests-options" + suffix);
        h.ui.key(ImGuiKey_DownArrow);
        h.ui.key(ImGuiKey_DownArrow);
        h.ui.key(ImGuiKey_RightArrow);
        h.ui.key(ImGuiKey_Enter);
        const auto shows = [](std::string_view part) {
            return std::ranges::any_of(ImGui::GetCurrentContext()->Windows, [&](const ImGuiWindow* window) {
                return window->Active && std::string_view(window->Name).contains(part);
            });
        };
        h.waitFor([&] { return shows("/question_"); });
        save(h, "hardware-tests-question" + suffix);
        h.ui.key(ImGuiKey_Escape); // stops them
        h.waitFor([&] { return !session.isBusy(); });
        openMenu();
        h.ui.frames(5);
        chooseTests();
        save(h, "hardware-tests-results" + suffix);
        for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
        {
            if (window->Active && std::string_view(window->Name).contains("/results"))
            {
                h.ui.moveMouse(window->Rect().GetCenter());
                break;
            }
        }
        save(h, "hardware-tests-hover" + suffix);
        h.ui.key(ImGuiKey_Enter); // "Run again" still has the focus
        save(h, "hardware-tests-again" + suffix);
    }
    for (const bool hungarianLight : {false, true})
    {
        // A project with a hub bound to one of its files.
        MainUiHarness h({1280, 800}, hungarianLight ? 1.25f : 1.0f);
        if (hungarianLight)
        {
            h.settings.settings().set(settings::kLanguage, "hu");
            h.settings.settings().set(settings::kDarkMode, false);
        }
        const std::string suffix = hungarianLight ? "-hu-light-125" : "";
        h.settings.settings().set(settings::kSimulatedHubs, true);
        project::Workbench& bench = h.main.workbench();
        const std::filesystem::path projectFolder =
            bench.createProject(bench.defaultWorkspace(), "Line follower", project::FileMode::Python).value();
        bench.createProject(bench.defaultWorkspace(), "Robot arm", project::FileMode::Blocks).value();
        (void)base::writeFile(projectFolder / "main.py", "from hub import port\nimport lib.motors as motors\n\n"
                                                  "while True:\n    motors.follow(port.A)\n");
        (void)base::writeFile(projectFolder / "lib/motors.py", "def follow(sensor):\n    pass\n");
        (void)base::writeFile(projectFolder / "logo.png",
                              base::readFile(*h.paths().resources / ".." / ".." / "data/icons/b2op-hub-editor-128.png")
                                  .value_or(""));
        h.devices.connect({.link = device::LinkKind::Simulated, .address = "Sim 1"});
        h.waitFor([&] { return h.devices.connecting() == 0 && !h.devices.sessions().empty(); });
        h.main.commands().run("project.open");
        h.ui.frames(3);
        h.ui.key(ImGuiKey_Escape);
        bool opened = false;
        // Straight to the folder, as the picker would answer.
        h.main.workbench().read(projectFolder, [&](auto read) {
            bench.adopt(*read.value(), false);
            opened = true;
        });
        h.waitFor([&] { return opened; });
        const int id = bench.projects().front()->id();
        const std::string chip = h.devices.sessions().front()->hello().chipId;
        bench.change(id, [&](project::Project& p) {
            p.bind(chip, std::string("main.py"), h.devices.sessions().front()->name());
            return project::Outcome{};
        });
        h.main.commands().run("view.panel.projects");
        h.main.commands().run("view.panel.projects");
        h.ui.frames(3);
        h.main.panels().show("explorer");
        h.ui.frames(3);
        for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
        {
            if (window->Active && std::string_view(window->Name).contains("###panel:explorer/tree"))
            {
                const float s = hungarianLight ? 1.25f : 1;
                h.ui.click({window->Pos.x + 80 * s, window->Pos.y + 10 * s + 3 * 19 * s});
                break;
            }
        }
        h.ui.frames(10);
        save(h, "project" + suffix);
        h.main.panels().show("projects");
        h.ui.moveMouse({640, 300});
        save(h, "projects" + suffix);
        h.main.panels().show("deviceFiles");
        h.ui.frames(10);
        for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
        {
            // Into the first folder, which holds a program.
            if (window->Active && std::string_view(window->Name).ends_with("###panel:deviceFiles"))
            {
                const float s = hungarianLight ? 1.25f : 1;
                h.ui.doubleClick({window->Pos.x + 60 * s, window->Pos.y + 58 * s});
                break;
            }
        }
        h.ui.moveMouse({640, 300});
        h.ui.frames(10);
        save(h, "hub-files" + suffix);
        bool deleted = false;
        h.devices.active()->run<void>(
            [](device::HubClient& client, const std::stop_token&) -> base::Result<> {
                for (const char* path : {"/sd/old/notes.txt", "/sd/old/pictures/robot.png", "/sd/old/drive.py"})
                {
                    (void)client.writeFile(path, device::asBytes("print('hello')\n"));
                    if (!std::string_view(path).contains("pictures"))
                        (void)client.moveToTrash(path);
                }
                (void)client.moveToTrash("/sd/old/pictures");
                return client.remove("/sd/old");
            },
            [&](const base::Result<>&) { deleted = true; });
        h.waitFor([&] { return deleted; });
        for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
        {
            if (window->Active && std::string_view(window->Name).contains("###panel:deviceFiles") &&
                std::string_view(window->Name).contains("/toolbar"))
            {
                const float s = hungarianLight ? 1.25f : 1;
                h.ui.click({window->Pos.x + window->Size.x - (19 + 3 * 30) * s, window->Pos.y + 15 * s});
                break;
            }
        }
        h.ui.moveMouse({640, 300});
        h.wait(std::chrono::milliseconds(100));
        save(h, "hub-trash" + suffix);
        h.main.commands().run("project.hubs");
        save(h, "hubs" + suffix);
        h.ui.key(ImGuiKey_Escape);
        h.main.panels().show("explorer");
        h.ui.frames(3);
        h.main.commands().run("run.run");
        h.wait(std::chrono::milliseconds(600));
        save(h, "project-run" + suffix);
    }
    {
        // More editor tabs than fit: they scroll, with a scrollbar under them.
        MainUiHarness h;
        for (int i = 0; i < 12; ++i)
        {
            h.main.commands().run("file.newText");
            h.ui.frames(2);
        }
        h.main.editors().activate("text:6");
        h.ui.frames(30);
        save(h, "editor-tabs");
    }
    for (const bool light : {false, true})
    {
        // A blocks program with its Python beside it; the selected block's lines are marked.
        MainUiHarness h({1280, 800});
        if (light)
            h.settings.settings().set(settings::kDarkMode, false);
        project::Workbench& bench = h.main.workbench();
        const std::filesystem::path projectFolder = bench.createProject(bench.defaultWorkspace(), "Blinker", project::FileMode::Blocks).value();
        const auto sample = base::readJsonFile(std::filesystem::path(__FILE__).parent_path() / ".." / ".." / "data/generated/blocks/samples/program.json");
        if (sample)
            (void)base::writeFile(projectFolder / "main.py", std::string(project::kBlocksHeaderPrefix) + (*sample)["saved"].dump() + "\n");
        int id = 0;
        h.main.projects().openFolder(projectFolder, [&](int opened) { id = opened; });
        h.waitFor([&] { return id != 0; });
        h.main.projects().openFile(id, "main.py");
        h.ui.frames(5);
        if (auto* doc = dynamic_cast<ui::FileDocument*>(h.main.editors().active()))
        {
            doc->showPythonBeside(true);
            h.ui.frames(5);
            if (ui::BlockCanvas* canvas = doc->blockCanvas(); canvas && canvas->workspace())
                canvas->select(canvas->workspace()->blockById("b14"));
        }
        h.ui.frames(10);
        save(h, std::string("blocks-python-beside") + (light ? "-light" : ""));
    }
    {
        // Switching Python with code no block has: the comparison before anything changes.
        MainUiHarness h({1280, 800});
        project::Workbench& bench = h.main.workbench();
        const std::filesystem::path projectFolder = bench.createProject(bench.defaultWorkspace(), "Mixed", project::FileMode::Python).value();
        (void)base::writeFile(projectFolder / "main.py", "import hub\n\n\nclass Robot:\n    speed = 50\n\n\ncount = 0\nwhile count < 10:\n"
                                                         "    count += 1\n    print(\"count\", count)\nhub.led.setColor(0, 255, 0)\n");
        int id = 0;
        h.main.projects().openFolder(projectFolder, [&](int opened) { id = opened; });
        h.waitFor([&] { return id != 0; });
        h.main.projects().switchFileMode(id, "main.py");
        h.waitFor([&] { return !h.main.projects().switchingMode() && h.main.dialogs().isOpen(); });
        h.ui.frames(10);
        save(h, "mode-switch");
    }
    for (const bool light : {false, true})
    {
        // A scene as the hub draws it, with a widget of a newer version.
        MainUiHarness h({1440, 900});
        if (light)
            h.settings.settings().set(settings::kDarkMode, false);
        project::Workbench& bench = h.main.workbench();
        const std::filesystem::path projectFolder = bench.createProject(bench.defaultWorkspace(), "Screens", project::FileMode::Python).value();
        scene::SceneDoc doc = scene::emptyScene();
        doc.bg = "#1e2a38";
        const auto add = [&](std::string_view kind, double x, double y, base::Json patch = base::Json::object()) {
            scene::SceneWidget w = scene::makeWidget(kind, x, y, doc);
            w.json.update(patch);
            doc.widgets.push_back(std::move(w));
        };
        add("label", 6, 4, {{"text", "Robot"}, {"font", 16}});
        add("list", 4, 26, {{"w", 92}, {"h", 70}});
        add("arc", 104, 6, {{"w", 50}, {"h", 50}, {"value", 70}});
        add("slider", 104, 70, {{"w", 50}, {"h", 8}, {"value", 40}});
        add("led", 104, 92, {{"w", 14}, {"h", 14}});
        add("line", 8, 100, {{"points", {{0, 0}, {30, 10}, {60, 0}}}, {"width", 3}, {"color", "#ffcc00"}});
        doc.widgets.push_back(scene::SceneWidget{base::Json::parse(R"({"uid":"f","kind":"hologram","name":"holo","x":122,"y":90,"w":34,"h":32})")});
        (void)base::writeFile(projectFolder / "menu.py", scene::withSceneHeader(doc, scene::sceneToPython(doc, "menu")));
        int id = 0;
        h.main.projects().openFolder(projectFolder, [&](int opened) { id = opened; });
        h.waitFor([&] { return id != 0; });
        h.main.projects().openFile(id, "menu.py");
        h.ui.frames(10);
        auto* file = dynamic_cast<ui::FileDocument*>(h.main.editors().active());
        if (file && file->sceneEditor())
            file->sceneEditor()->select({file->sceneEditor()->doc()->widgets[2].uid()});
        h.ui.frames(5);
        save(h, std::string("scene-editor") + (light ? "-light" : ""));
        if (light || !file || !file->sceneEditor())
            continue;
        ui::SceneEditor& editor = *file->sceneEditor();
        // A line with its point handles, drawn with the polyline tool's points.
        editor.select({editor.doc()->widgets[5].uid()});
        h.ui.frames(5);
        save(h, "scene-line");
        // The simulation with the hub's buttons and the events.
        editor.setPreview(true);
        h.ui.frames(5);
        h.ui.key(ImGuiKey_Enter);
        h.ui.frames(10);
        save(h, "scene-preview");
        editor.setPreview(false);
        // An uploaded picture, then its tab cropping it.
        imaging::Image photo{240, 160, std::vector<std::uint8_t>(240 * 160 * 4, 255)};
        for (int y = 0; y < 160; ++y)
            for (int x = 0; x < 240; ++x)
            {
                std::uint8_t* p = &photo.rgba[(static_cast<std::size_t>(y) * 240 + x) * 4];
                p[0] = static_cast<std::uint8_t>(x);
                p[1] = static_cast<std::uint8_t>(y + 60);
                p[2] = static_cast<std::uint8_t>(255 - x);
            }
        editor.uploadImage("photo.png", imaging::encodePng(photo), scene::Vec{120, 100}, std::nullopt);
        h.ui.frames(5);
        h.main.projects().openFile(id, "images/photo.png");
        h.ui.frames(5);
        if (auto* image = dynamic_cast<ui::FileDocument*>(h.main.editors().active()); image && image->imageEditor())
        {
            image->imageEditor()->start(id, "images/photo.png");
            image->imageEditor()->crop() = {40, 20, 120, 100};
            h.ui.frames(5);
            save(h, "image-crop");
        }
    }
    {
        MainUiHarness h({1366, 768}, 2);
        save(h, "main-1366x768-200");
    }
    return 0;
}
