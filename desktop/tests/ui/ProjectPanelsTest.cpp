#include "MainUiHarness.h"
#include "base/Files.h"
#include "base/Strings.h"
#include "editor/CodeEditor.h"
#include "editor/LanguageUi.h"
#include "i18n/Translations.h"
#include "projects/FileDocument.h"
#include "projects/ProjectUi.h"
#include "settings/Schema.h"
#include "ui/Textures.h"

#include <imgui_internal.h>

#include <doctest/doctest.h>

#include <algorithm>

using namespace b2op;
using namespace std::chrono_literals;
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
    std::optional<fs::path> choice;
    ui::PickRequest last;
};

struct Setup
{
    Setup()
    {
        auto planned = std::make_unique<PlannedPicker>();
        picker = planned.get();
        h.main.setSystemPicker(std::move(planned));
        folder = bench().createProject(bench().defaultWorkspace(), "Robot", project::FileMode::Python).value();
        REQUIRE(base::writeFile(folder / "main.py", "print(1)\r\nprint(2)\r\n"));
        REQUIRE(base::writeFile(folder / "lib/blocks.py", project::newBlocksContent() + "print('generated')\n"));
    }

    project::Workbench& bench() { return h.main.workbench(); }
    ui::ProjectUi& projects() { return h.main.projects(); }

    int open()
    {
        int id = 0;
        projects().openFolder(folder, [&](int opened) { id = opened; });
        REQUIRE(h.waitFor([&] { return id != 0; }));
        return id;
    }
    const ui::FileDocument* document() const
    {
        return dynamic_cast<const ui::FileDocument*>(const_cast<test::MainUiHarness&>(h).main.editors().active());
    }
    const ImGuiWindow* window(std::string_view part) const
    {
        for (const ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
        {
            if (w->Active && std::string_view(w->Name).contains(part))
                return w;
        }
        return nullptr;
    }
    /// Clicks into the text of the editor in use.
    void clickEditor()
    {
        const ImGuiWindow* editor = window("###doc:" + document()->id());
        REQUIRE(editor);
        h.ui.click({editor->Pos.x + 200, editor->Pos.y + 200});
        h.ui.frames(2);
    }
    std::string onDisk(const std::string& path) const { return base::readFile(folder / path).value_or("<missing>"); }
    /// Until saving has caught up.
    void settle()
    {
        h.waitFor([&] { return bench().unsaved().empty(); });
    }

    test::MainUiHarness h;
    PlannedPicker* picker = nullptr;
    fs::path folder;
};

} // namespace

TEST_CASE_FIXTURE(Setup, "An opened project shows its files, and edits are saved by themselves")
{
    const int id = open();
    REQUIRE(document());
    CHECK(document()->project() == id);
    CHECK(document()->path() == "main.py");
    h.ui.frames(3);
    CHECK(window("###panel:explorer"));

    // Without a language server the editor works, and says what is missing.
    REQUIRE(h.waitFor([&] { return h.main.language().service().status() == lsp::LanguageService::Status::Missing; }));
    CHECK(h.main.notices().count() == 1);
    CHECK(h.main.language().statusText() == i18n::tr("desktop.language.statusMissing"));
    CHECK(h.main.language().statusIsProblem());
    REQUIRE(document()->editor());
    CHECK(document()->editor()->text() == "print(1)\nprint(2)\n");

    // Windows line ends stay; the editor shows "\n".
    clickEditor();
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_End);
    h.ui.type("x = 3");
    h.ui.frames(2);
    settle();
    CHECK(onDisk("main.py") == "print(1)\r\nprint(2)\r\nx = 3");

    // The document's own undo.
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    h.ui.frames(2);
    settle();
    CHECK(onDisk("main.py") == "print(1)\r\nprint(2)\r\n");
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Y);
    h.ui.frames(2);
    settle();
    CHECK(onDisk("main.py") == "print(1)\r\nprint(2)\r\nx = 3");

    SUBCASE("a change on disk shows up in the editor")
    {
        REQUIRE(base::writeFile(folder / "main.py", "print('outside')\n"));
        fs::last_write_time(folder / "main.py", fs::last_write_time(folder / "main.py") + 10s);
        h.main.windowFocus(true);
        REQUIRE(h.waitFor([&] {
            return bench().find(id)->project().file("main.py")->content == "print('outside')\n";
        }));
        clickEditor();
        h.ui.key(ImGuiMod_Ctrl | ImGuiKey_End);
        h.ui.type("#");
        h.ui.frames(2);
        settle();
        CHECK(onDisk("main.py") == "print('outside')\n#");
    }
    SUBCASE("renaming keeps the editor open; deleting closes it")
    {
        const std::string documentId = document()->id();
        projects().renameEntry(id, "main.py", "app.py", false);
        h.ui.frames(2);
        REQUIRE(document());
        CHECK(document()->id() == documentId);
        CHECK(document()->path() == "app.py");
        settle();
        CHECK(onDisk("app.py") == "print(1)\r\nprint(2)\r\nx = 3");
        CHECK_FALSE(fs::exists(folder / "main.py"));
        bench().deleteFile(id, "app.py");
        h.ui.frames(2);
        CHECK(h.main.editors().count() == 0);
    }
    SUBCASE("closing the project closes its editors and its lock")
    {
        projects().closeProject(id);
        h.ui.frames(2);
        CHECK(h.main.editors().count() == 0);
        CHECK(bench().projects().empty());
        CHECK(project::ProjectLock::acquire(h.paths().state / "locks", folder));
    }
}

TEST_CASE_FIXTURE(Setup, "Blocks files show their Python only, and do not change")
{
    const int id = open();
    projects().openFile(id, "lib/blocks.py");
    h.ui.frames(3);
    CHECK(document()->path() == "lib/blocks.py");
    clickEditor();
    h.ui.type("broken");
    h.ui.frames(3);
    CHECK(bench().find(id)->project().file("lib/blocks.py")->content ==
          project::newBlocksContent() + "print('generated')\n");
    CHECK_FALSE(document()->isModified());
}

TEST_CASE_FIXTURE(Setup, "Images are shown")
{
    const std::string png = base::readFile(fs::path(B2OP_SOURCE_DIR) / "data/icons/b2op-hub-editor-16.png").value();
    REQUIRE(base::writeFile(folder / "logo.png", png));
    REQUIRE(base::writeFile(folder / "broken.png", "not a picture"));
    const int id = open();
    projects().openFile(id, "logo.png");
    h.ui.frames(3);
    CHECK(document()->path() == "logo.png");
    const ui::DecodedImage decoded = ui::decodeImage(png);
    REQUIRE(decoded.texture);
    CHECK(decoded.texture->width() == 16);
    CHECK(ui::imageSize(png) == std::pair(16, 16));
    CHECK_FALSE(ui::decodeImage("not a picture").texture);
    projects().openFile(id, "broken.png");
    h.ui.frames(3);
    projects().closeProject(id);
    h.ui.frames(3);
    ui::collectTextures();
}

TEST_CASE_FIXTURE(Setup, "Run buttons sit next to the editor tabs")
{
    open();
    h.ui.frames(3);
    const ImGuiWindow* editor = window("###doc:" + document()->id());
    REQUIRE(editor);
    REQUIRE(editor->DockNode);
    REQUIRE(editor->DockNode->TabBar);
    int buttons = 0;
    for (const ImGuiTabItem& tab : editor->DockNode->TabBar->Tabs)
        buttons += (tab.Flags & ImGuiTabItemFlags_Button) != 0;
    CHECK(buttons == 4);
}

TEST_CASE_FIXTURE(Setup, "Projects are made, opened, renamed and exported from the menus")
{
    h.main.commands().run("project.new");
    h.ui.frames(3);
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_A);
    h.ui.type("Second Robot");
    h.ui.key(ImGuiKey_Enter);
    REQUIRE(h.waitFor([&] { return !bench().projects().empty(); }));
    const project::OpenProject& open = *bench().projects().front();
    CHECK(open.project().title == "Second Robot");
    CHECK(open.folder().filename() == "second_robot");
    CHECK(document()->path() == "main.py");

    picker->choice = h.folder() / "robot.zip";
    h.main.commands().run("project.exportZip");
    h.ui.frames(2);
    CHECK(picker->last.fileName == "second_robot.zip");
    REQUIRE(fs::exists(h.folder() / "robot.zip"));

    h.main.commands().run("project.importZip");
    REQUIRE(h.waitFor([&] { return bench().projects().size() == 2; }));
    CHECK(bench().projects().back()->project().title == "Second Robot");
    CHECK(bench().projects().back()->folder().filename() == "second_robot_2");
    CHECK(bench().projects().back()->project().id != open.project().id);

    picker->choice = folder;
    h.main.commands().run("project.open");
    REQUIRE(h.waitFor([&] { return bench().projects().size() == 3; }));
    CHECK(h.main.editors().count() == 3);
}

TEST_CASE_FIXTURE(Setup, "Quitting saves first, and asks when that fails")
{
    const int id = open();
    bench().setText(id, "main.py", "unsaved");
    h.main.requestQuit();
    CHECK(h.hasQuit);
    CHECK(onDisk("main.py") == "unsaved");
#ifndef _WIN32
    h.hasQuit = false;
    bench().setText(id, "main.py", "again");
    fs::permissions(folder, fs::perms::owner_read | fs::perms::owner_exec);
    fs::permissions(folder / "main.py", fs::perms::owner_read);
    h.main.requestQuit();
    const bool asked = h.main.dialogs().isOpen();
    fs::permissions(folder, fs::perms::owner_all);
    fs::permissions(folder / "main.py", fs::perms::owner_read | fs::perms::owner_write);
    if (!asked)
        return; // running as root
    CHECK_FALSE(h.hasQuit);
    h.ui.frames(3);
    h.ui.key(ImGuiKey_Enter); // try again: works now
    h.ui.frames(3);
    CHECK(h.hasQuit);
    CHECK(onDisk("main.py") == "again");
#endif
}

TEST_CASE_FIXTURE(Setup, "The folder for new projects follows the setting")
{
    const fs::path old = bench().defaultWorkspace();
    const fs::path other = h.folder() / "Robots";
    fs::create_directories(other);

    // From the projects panel: the setting changes with it, the old folder stays listed.
    projects().makeDefaultWorkspace(other);
    h.ui.frames(2);
    CHECK(bench().isDefaultWorkspace(other));
    CHECK(base::pathFromUtf8(h.settings.settings().get(settings::kProjectsFolder)) == other);
    CHECK(bench().workspaces().size() == 2);
    CHECK(bench().workspaces().front() == old);

    // Back to the default from the settings.
    h.settings.settings().reset(settings::kProjectsFolder.path);
    h.ui.frames(2);
    CHECK(bench().isDefaultWorkspace(old));
    CHECK(bench().workspaces().size() == 2);
}
