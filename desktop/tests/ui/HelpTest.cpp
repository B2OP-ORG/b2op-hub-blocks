// Finding help: search, F1, the examples, the start page and "Check setup".

#include "MainUiHarness.h"
#include "base/Files.h"
#include "device/ErrorKeys.h"
#include "blocks/BlockCanvas.h"
#include "device/MockHub.h"
#include "docs/DocsUi.h"
#include "docs/ExamplesUi.h"
#include "docs/SetupPage.h"
#include "editor/CodeEditor.h"
#include "i18n/Translations.h"
#include "project/Workbench.h"
#include "projects/FileDocument.h"
#include "projects/ProjectUi.h"
#include "ui/Icons.h"

#include <imgui_internal.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <string>

using namespace b2op;
using device::MockHub;
using i18n::tr;
namespace fs = std::filesystem;
namespace icons = ui::icons;

namespace
{

struct Setup
{
    Setup()
    {
        REQUIRE(h.waitFor([&] { return h.main.docs().content() != nullptr; }));
    }

    static ImGuiWindow* window(std::string_view part)
    {
        for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
        {
            if (w->Active && std::string_view(w->Name).contains(part))
                return w;
        }
        return nullptr;
    }
    /// Presses a button by its whole label.
    void press(std::string_view windowPart, const std::string& label)
    {
        ImGuiWindow* w = window(windowPart);
        REQUIRE_MESSAGE(w, windowPart);
        ImGui::ActivateItemByID(w->GetID(label.c_str()));
        h.ui.frames(4);
    }
    static std::string label(const char* icon, const std::string& text) { return std::string(icon) + "  " + text; }

    /// The page of the documentation tab, wherever it is; empty if there is none.
    std::string page()
    {
        h.ui.frames(4);
        const auto* tab = dynamic_cast<const ui::DocDocument*>(h.main.editors().document("docs:1"));
        return tab ? tab->page() : std::string();
    }
    int openProject(const std::string& main)
    {
        const fs::path folder =
            h.main.workbench().createProject(h.main.workbench().defaultWorkspace(), "Robot", project::FileMode::Python).value();
        REQUIRE(base::writeFile(folder / "main.py", main));
        int id = 0;
        h.main.projects().openFolder(folder, [&](int opened) { id = opened; });
        REQUIRE(h.waitFor([&] { return id != 0; }));
        h.main.projects().openFile(id, "main.py");
        h.ui.frames(4);
        return id;
    }
    ui::FileDocument* file() { return dynamic_cast<ui::FileDocument*>(h.main.editors().active()); }
    void connect(std::map<std::string, std::string> files = {{"/sd/x.py", ""}})
    {
        MockHub::Options options;
        options.files = std::move(files);
        hub = std::make_shared<MockHub>(std::move(options));
        h.world->plug("/dev/ttyACM0", hub);
        REQUIRE(h.waitFor([&] { return h.devices.found().size() == 1; }));
        h.devices.connect(h.devices.found()[0]);
        REQUIRE(h.waitFor([&] { return h.main.examples().canRun(); }));
    }
    const docs::Example& example(const std::string& id)
    {
        REQUIRE(h.waitFor([&] { return h.main.examples().examples() != nullptr; }));
        const docs::Example* found = h.main.examples().find(id);
        REQUIRE(found);
        return *found;
    }

    test::MainUiHarness h;
    std::shared_ptr<MockHub> hub;
};

} // namespace

// ── Search ───────────────────────────────────────────────────────────────────────────────

TEST_CASE_FIXTURE(Setup, "Search in the documentation panel")
{
    h.main.docs().search("battery");
    h.ui.frames(5);
    CHECK(window("results"));
    // Enter opens the first result while the text field has the keyboard.
    const ImGuiWindow* panel = window("###panel:docs");
    REQUIRE(panel);
    h.ui.click({panel->Pos.x + 100, panel->DC.CursorStartPos.y + 10});
    h.ui.key(ImGuiKey_Enter);
    CHECK(page() == h.main.docs().content()->search.find("battery").front().page);

    h.main.docs().search("zzzqqq");
    h.ui.frames(5);
    CHECK_FALSE(window("results"));
    // Escape goes back to the tree.
    h.main.docs().search("battery");
    h.ui.frames(5);
    h.ui.click({panel->Pos.x + 100, panel->DC.CursorStartPos.y + 10});
    h.ui.key(ImGuiKey_Escape);
    h.ui.frames(4);
    CHECK_FALSE(window("results"));
}

// ── F1 ───────────────────────────────────────────────────────────────────────────────────

TEST_CASE_FIXTURE(Setup, "F1 on a Python name opens it beside the code, which keeps the focus")
{
    openProject("import hub\nhub.lcd.backlight(3)\nnonsense_name\n");
    REQUIRE(file());
    ui::Document* const code = h.main.editors().active();
    ui::CodeEditor* editor = file()->editor();
    REQUIRE(editor);
    editor->focus();
    h.ui.frames(3);
    editor->setCursor({1, 10});
    h.ui.key(ImGuiKey_F1);
    CHECK(page() == "api:hub.lcd#backlight");
    CHECK(h.main.editors().active() == code);
    CHECK(editor->isFocused());
    const ImGuiWindow* docs = window("###doc:docs:1");
    const ImGuiWindow* source = window("###doc:" + code->id());
    REQUIRE(docs);
    REQUIRE(source);
    CHECK(docs->Pos.x >= source->Pos.x + source->Size.x);
    const ImGuiID place = docs->DockId;

    // The next page comes to the same tab, in the same place.
    editor->setCursor({1, 5});
    h.ui.key(ImGuiKey_F1);
    CHECK(page() == "api:hub.lcd");
    CHECK(window("###doc:docs:1")->DockId == place);
    CHECK(h.main.editors().count() == 2);

    // Nothing is known about it: the search says so.
    editor->setCursor({2, 3});
    h.ui.key(ImGuiKey_F1);
    h.ui.frames(4);
    CHECK(page() == "api:hub.lcd");
    CHECK(window("###panel:docs"));
}

TEST_CASE_FIXTURE(Setup, "F1 in a panel, and with nothing open")
{
    h.ui.key(ImGuiKey_F1);
    CHECK(page() == "guide:getting-started");
    h.main.panels().show("devices");
    h.ui.frames(4);
    const ImGuiWindow* panel = window("###panel:devices");
    REQUIRE(panel);
    h.ui.click({panel->Pos.x + panel->Size.x / 2, panel->Pos.y + panel->Size.y - 8});
    h.ui.key(ImGuiKey_F1);
    CHECK(page().starts_with(h.main.docs().content()->help.places.at("devices")));
}

TEST_CASE_FIXTURE(Setup, "Every documented name leads to its own entry")
{
    const std::vector<docs::SearchHit> names = h.main.docs().content()->reference->searchIndex();
    CHECK(names.size() > 200);
    for (const docs::SearchHit& entry : names)
    {
        const docs::Target target = docs::parseTarget(entry.id).value();
        const std::string name = target.module + (target.member.empty() ? "" : "." + target.member);
        CHECK(h.main.docs().pageOf(name, {}) == entry.id);
    }
}

TEST_CASE_FIXTURE(Setup, "Help for a kind of block")
{
    // Blocks of the language itself have no page.
    CHECK(h.main.docs().blockPage("controls_if").empty());
    REQUIRE(h.main.docs().content()->help.blocks.size() > 100);
    for (const auto& [type, wanted] : h.main.docs().content()->help.blocks)
    {
        CAPTURE(type);
        CHECK(h.main.docs().content()->page(h.main.docs().blockPage(type)).has_value());
    }
}

TEST_CASE_FIXTURE(Setup, "F1 on a selected block, in an open category and on empty space")
{
    const fs::path folder =
        h.main.workbench().createProject(h.main.workbench().defaultWorkspace(), "Blocks", project::FileMode::Blocks).value();
    int id = 0;
    h.main.projects().openFolder(folder, [&](int opened) { id = opened; });
    REQUIRE(h.waitFor([&] { return id != 0; }));
    h.main.projects().openFile(id, "main.py");
    REQUIRE(h.waitFor([&] { return file() && file()->blockCanvas() && file()->blockCanvas()->workspace(); }));
    ui::BlockCanvas& canvas = *file()->blockCanvas();
    const docs::HelpTable& help = h.main.docs().content()->help;
    blocks::Block* start = canvas.workspace()->topBlocks().front();
    canvas.select(start);
    h.ui.frames(3);
    h.ui.key(ImGuiKey_F1);
    CHECK(page() == help.blocks.at(start->type()));
    CHECK(file()); // still the document in use
    canvas.select(nullptr);
    canvas.openCategory("motor");
    h.ui.frames(3);
    h.ui.key(ImGuiKey_F1);
    CHECK(page() == help.categories.at("motor"));
    canvas.openCategory("");
    h.ui.frames(3);
    h.ui.key(ImGuiKey_F1);
    CHECK(page() == help.places.at("blocks"));
}

// ── Examples ─────────────────────────────────────────────────────────────────────────────

TEST_CASE_FIXTURE(Setup, "An example is looked at and becomes a project")
{
    h.main.commands().run("help.examples");
    const docs::Example& lcd = example("lcd.py");
    h.ui.frames(4);
    h.main.examples().open("lcd.py");
    h.ui.frames(4);
    auto* preview = dynamic_cast<ui::ExampleDocument*>(h.main.editors().active());
    REQUIRE(preview);
    CHECK(preview->editor().text() == lcd.files.front().content);
    // It is only to be read.
    preview->editor().focus();
    h.ui.frames(2);
    h.ui.type("x");
    CHECK(preview->editor().text() == lcd.files.front().content);
    // Another one takes its place.
    h.main.examples().open("imu.py");
    h.ui.frames(4);
    CHECK(h.main.editors().count() == 1);
    CHECK(h.main.examples().shown() == "imu.py");
    // Without a hub it cannot run.
    CHECK_FALSE(h.main.examples().canRun());
    CHECK(h.main.examples().missing(lcd).empty());

    h.main.examples().createProject(example("project_demo"));
    REQUIRE(h.waitFor([&] { return h.main.workbench().projects().size() == 1; }));
    const project::OpenProject& made = *h.main.workbench().projects().front();
    CHECK_FALSE(made.isReadOnly());
    for (const docs::Example::File& f : example("project_demo").files)
    {
        CAPTURE(f.path);
        CHECK(std::ranges::contains(made.project().files, f.path, &project::ProjectFile::path));
    }
    REQUIRE(h.waitFor([&] { return h.main.examples().targetProject() == made.id(); }));
    h.main.examples().addTo(lcd, made.id());
    CHECK(h.waitFor([&] { return std::ranges::contains(made.project().files, std::string("lcd.py"), &project::ProjectFile::path); }));
}

TEST_CASE_FIXTURE(Setup, "Every example becomes a project")
{
    example("lcd.py");
    for (const docs::Example& e : *h.main.examples().examples())
    {
        CAPTURE(e.id);
        const std::size_t before = h.main.workbench().projects().size();
        h.main.examples().createProject(e);
        REQUIRE(h.waitFor([&] { return h.main.workbench().projects().size() == before + 1; }));
        const project::OpenProject& made = *h.main.workbench().projects().back();
        const auto main = std::ranges::find(made.project().files, std::string("main.py"), &project::ProjectFile::path);
        REQUIRE(main != made.project().files.end());
        CHECK(base::readFile(made.folder() / "main.py").value_or("") == e.files.front().content);
    }
}

TEST_CASE_FIXTURE(Setup, "Every example runs on a hub without becoming a project")
{
    example("lcd.py");
    connect();
    for (const docs::Example& e : *h.main.examples().examples())
    {
        CAPTURE(e.id);
        h.main.examples().run(e);
        const std::string key = h.devices.active()->key();
        REQUIRE(h.waitFor([&] {
            const auto last = h.main.runner().lastRun(key);
            const project::OpenProject* open = last ? h.main.workbench().find(last->project) : nullptr;
            return open && open->project().id == "b2op-example-" + e.id && hub->file(last->path) == e.files.front().content;
        }));
        CHECK(h.main.workbench().projects().empty());
        hub->programEnds();
        REQUIRE(h.waitFor([&] { return !hub->isRunning() && h.main.examples().canRun(); }));
    }

    // Again: the same project, not one more.
    const std::string key = h.devices.active()->key();
    const int project = h.main.runner().lastRun(key)->project;
    h.main.examples().run(h.main.examples().examples()->back());
    h.wait(std::chrono::milliseconds(200));
    CHECK(h.main.runner().lastRun(key)->project == project);
}

TEST_CASE_FIXTURE(Setup, "An error in a running example leads to the example, not to a project's main.py")
{
    openProject("print(1)\n");
    connect();
    const docs::Example& lcd = example("lcd.py");
    h.main.examples().run(lcd);
    const std::string key = h.devices.active()->key();
    REQUIRE(h.waitFor([&] {
        const auto last = h.main.runner().lastRun(key);
        return last && h.main.workbench().find(last->project)->isTemporary();
    }));
    CHECK(h.main.openSource(key, h.main.runner().lastRun(key)->path, 5));
    h.ui.frames(4);
    auto* preview = dynamic_cast<ui::ExampleDocument*>(h.main.editors().active());
    REQUIRE(preview);
    CHECK(preview->example() == "lcd.py");
    CHECK(preview->editor().cursor().line == 4);
    CHECK_FALSE(h.main.openSource(key, "/sd/other.py", 1));
}

// ── Start page and setup ─────────────────────────────────────────────────────────────────

TEST_CASE_FIXTURE(Setup, "The start page leads everywhere")
{
    h.ui.frames(3);
    press("##start", label(icons::kLightbulb, tr("sidebar.tabs.examples") + "##start-examples"));
    CHECK(window("###panel:examples"));
    press("##start", label(icons::kPlug, tr("desktop.commands.connect") + "##start-connect"));
    CHECK(h.main.dialogs().isOpen());
    h.ui.key(ImGuiKey_Escape);
    h.ui.frames(4);
    REQUIRE_FALSE(h.main.dialogs().isOpen());
    press("##start", label(icons::kWrench, tr("desktop.setup.command") + "##start-setup"));
    CHECK(h.main.editors().has(ui::SetupPage::kId));
    h.main.editors().close(ui::SetupPage::kId);
    h.ui.frames(4);
    press("##start", label(icons::kBookOpen, tr("docs.guideGroups.startHere") + "##start-guide"));
    CHECK(page() == "guide:getting-started");
}

TEST_CASE_FIXTURE(Setup, "The setup page says what is missing, and looks again")
{
    h.world->bluetoothError = base::fail(device::errors::kBluetoothOff, "off").error();
    h.world->plug("/dev/ttyACM0", nullptr);
    h.world->portErrors["/dev/ttyACM0"] = base::fail(device::errors::kPortDenied, "denied", {{"port", "/dev/ttyACM0"}}).error();
    h.settings.settings().setTool(base::Tool::Python, "/no/such/python");
    h.main.commands().run("help.checkSetup");
    auto* setup = dynamic_cast<ui::SetupPage*>(h.main.editors().active());
    REQUIRE(setup);
    REQUIRE(h.waitFor([&] { return !setup->isChecking(); }));
    using State = setup::Finding::State;
    const auto state = [&](setup::Item item) { return setup->findings().at(item).state; };
    CHECK(state(setup::Item::Program) == State::Fine);
    CHECK(state(setup::Item::Python) == State::Problem);
    CHECK(state(setup::Item::Bluetooth) == State::Problem);
    CHECK(state(setup::Item::UsbPorts) == State::Problem);

    h.world->bluetoothError.reset();
    h.world->portErrors.clear();
    setup->check();
    CHECK(setup->isChecking());
    REQUIRE(h.waitFor([&] { return !setup->isChecking(); }));
    CHECK(state(setup::Item::Bluetooth) == State::Fine);
    CHECK(state(setup::Item::UsbPorts) == State::Fine);
    // Once more shows the same page.
    h.main.commands().run("help.checkSetup");
    CHECK(h.main.editors().count() == 1);
}
