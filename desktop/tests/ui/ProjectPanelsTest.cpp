#include "MainUiHarness.h"
#include "Picture.h"
#include "base/Files.h"
#include "base/Strings.h"
#include "editor/CodeEditor.h"
#include "editor/LanguageUi.h"
#include "editor/ProjectSearch.h"
#include "i18n/Translations.h"
#include "projects/FileDocument.h"
#include "projects/ProjectUi.h"
#include "projects/SceneView.h"
#include "scene/Codegen.h"
#include "settings/Schema.h"
#include "ui/Textures.h"

#include <imgui_internal.h>

#include "blocks/BlockCanvas.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>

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

TEST_CASE_FIXTURE(Setup, "Blocks files get the Python of their blocks, and edits are written")
{
    const int id = open();
    const auto body = [&] { return std::string(project::splitBlocksHeader(bench().find(id)->project().file("lib/blocks.py")->content).body); };
    const auto header = [&] { return std::string(project::splitBlocksHeader(bench().find(id)->project().file("lib/blocks.py")->content).header); };
    projects().openFile(id, "lib/blocks.py");
    h.ui.frames(3);
    REQUIRE(document()->path() == "lib/blocks.py");
    // Opening makes the Python again, as the web app does: the file's was not the blocks' one.
    CHECK(body() == "import time\n\nwhile True:\n    time.sleep_ms(10)\n");
    CHECK(header().contains(R"("type":"when_program_starts","id":)"));
    settle();
    CHECK_FALSE(document()->isModified());
    CHECK(onDisk("lib/blocks.py") == bench().find(id)->project().file("lib/blocks.py")->content);

    // An edit of the blocks is written with its Python.
    ui::BlockCanvas* canvas = document()->blockCanvas();
    REQUIRE(canvas);
    REQUIRE(canvas->workspace());
    blocks::Block* hat = canvas->workspace()->topBlocks().front();
    canvas->duplicate(*hat);
    h.ui.frames(2);
    CHECK(header().find("when_program_starts") != header().rfind("when_program_starts"));
    // The canvas keeps its blocks (and undo) after the file changed.
    CHECK(canvas == document()->blockCanvas());
    CHECK(canvas->workspace()->topBlocks().size() == 3);
    canvas->undo();
    h.ui.frames(2);
    CHECK(header().find("when_program_starts") == header().rfind("when_program_starts"));
    CHECK(document()->codegenError().empty());
}

TEST_CASE_FIXTURE(Setup, "Python beside the blocks keeps the whole height while the mouse moves over the blocks")
{
    const int id = open();
    projects().openFile(id, "lib/blocks.py");
    h.ui.frames(3);
    auto* doc = const_cast<ui::FileDocument*>(document());
    REQUIRE(doc);
    doc->showPythonBeside(true);
    h.ui.frames(3);
    const ImGuiWindow* editor = window("###doc:" + document()->id());
    REQUIRE(editor);
    const auto heights = [&] {
        const ImGuiWindow* blocks = window("/blocksside");
        const ImGuiWindow* python = window("/pythonside");
        REQUIRE(blocks);
        REQUIRE(python);
        return std::pair{blocks->Size.y, python->Size.y};
    };
    const auto [blocksBefore, pythonBefore] = heights();
    CHECK(blocksBefore > editor->Size.y * 0.8f);
    for (int i = 0; i < 12; ++i)
    {
        h.ui.moveMouse({editor->Pos.x + 120 + 20.0f * i, editor->Pos.y + 150 + 15.0f * i});
        h.ui.frames(2);
    }
    const auto [blocksAfter, pythonAfter] = heights();
    CHECK(blocksAfter == blocksBefore);
    CHECK(pythonAfter == pythonBefore);
    // Nothing reaches past the document: it never scrolls (the toolbar out of sight, the
    // blocks and Python cut off at the bottom).
    CHECK(editor->ScrollMax.y == 0);
    CHECK(editor->Scroll.y == 0);
}

TEST_CASE_FIXTURE(Setup, "A scene file shows the scene as the hub draws it, or its Python")
{
    scene::SceneDoc doc = scene::emptyScene();
    doc.widgets.push_back(scene::makeWidget("label", 4, 4, doc));
    doc.widgets.push_back(scene::makeWidget("button", 10, 30, doc));
    doc.widgets.push_back(scene::SceneWidget{base::Json::parse(R"({"uid":"f","kind":"hologram","name":"h","x":90,"y":60,"w":50,"h":40})")});
    const std::string content = scene::withSceneHeader(doc, scene::sceneToPython(doc, "menu"));
    REQUIRE(base::writeFile(folder / "menu.py", content));
    REQUIRE(base::writeFile(folder / "broken.py", std::string(project::kSceneHeaderPrefix) + "{oops\nx = 1\n"));
    REQUIRE(base::writeFile(folder / "old.py", scene::withSceneHeader(doc, "# old Python\n")));
    const int id = open();
    projects().openFile(id, "menu.py");
    h.ui.frames(3);
    auto* document = const_cast<ui::FileDocument*>(this->document());
    REQUIRE(document);
    REQUIRE(document->sceneView());
    const ui::SceneView& view = *document->sceneView();
    REQUIRE(view.doc());
    CHECK(view.doc()->widgets.size() == 3);
    CHECK(view.problems().empty());
    CHECK(window("/scene_"));
    // Fit: the largest whole zoom with room around it.
    const ImGuiWindow* area = window("/scene_");
    REQUIRE(area);
    const int fit = view.zoom();
    CHECK(fit >= 1);
    CHECK(static_cast<float>(160 * fit) <= area->Size.x);
    CHECK(static_cast<float>(160 * (fit + 1)) + 32 > std::min(area->Size.x, area->Size.y * 160 / 128));
    // LVGL's picture, pixel for pixel: the black background, the button's blue.
    {
        const test::Picture shot = h.ui.picture();
        const ImVec2 room = area->ContentRegionRect.GetSize();
        const float left = std::floor(area->ContentRegionRect.Min.x + (room.x - static_cast<float>(160 * fit)) / 2);
        const float top = std::floor(area->ContentRegionRect.Min.y + (room.y - static_cast<float>(128 * fit)) / 2);
        const auto at = [&](int x, int y) {
            return shot.at(static_cast<int>(left) + x * fit + fit / 2, static_cast<int>(top) + y * fit + fit / 2);
        };
        CHECK(at(2, 2) == 0xFF000000u);
        CHECK(at(20, 40) == 0xFF2196F7u);
    }

    // Ctrl and the wheel zoom in whole steps.
    h.ui.moveMouse({area->Pos.x + area->Size.x / 2, area->Pos.y + area->Size.y / 2});
    h.ui.frames(1);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    ImGui::GetIO().AddMouseWheelEvent(0, -1);
    h.ui.frames(2);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    h.ui.frames(1);
    CHECK(view.zoom() == std::max(1, fit - 1));

    // Its Python, read-only; the file stays as it is.
    document->showScenePython(true);
    h.ui.frames(3);
    REQUIRE(document->editor());
    CHECK(document->editor()->text() == scene::sceneToPython(doc, "menu"));
    CHECK_FALSE(window("/scene_"));
    document->showScenePython(false);
    h.ui.frames(3);
    CHECK(window("/scene_"));
    CHECK(onDisk("menu.py") == content);

    // Python of an older generator is made again, as in the web app.
    projects().openFile(id, "old.py");
    h.ui.frames(3);
    settle();
    CHECK(onDisk("old.py") == scene::withSceneHeader(doc, scene::sceneToPython(doc, "old")));

    // A broken header says so.
    projects().openFile(id, "broken.py");
    h.ui.frames(3);
    REQUIRE(this->document()->sceneView());
    CHECK_FALSE(this->document()->sceneView()->error().empty());
    CHECK_FALSE(window("/scene_"));
}

TEST_CASE_FIXTURE(Setup, "Files switch between Python and blocks, and Ctrl+Z takes a switch back")
{
    const int id = open();
    const auto file = [&](const std::string& path) { return bench().find(id)->project().file(path); };
    const auto mode = [&](const std::string& path) { return bench().find(id)->project().mode(*file(path)); };

    // Python that blocks write back the same way: no question.
    projects().switchFileMode(id, "main.py");
    REQUIRE(h.waitFor([&] { return !projects().switchingMode() && mode("main.py") == project::FileMode::Blocks; }));
    CHECK_FALSE(h.main.dialogs().isOpen());
    CHECK(std::string(project::splitBlocksHeader(file("main.py")->content).body) == "print(1)\nprint(2)\n");
    h.ui.frames(3);
    REQUIRE(document()->path() == "main.py");
    REQUIRE(document()->blockCanvas());
    // The blocks have nothing to undo: Ctrl+Z takes the switch back.
    const ImGuiWindow* editor = window("###doc:" + document()->id());
    REQUIRE(editor);
    h.ui.click({editor->Pos.x + editor->Size.x * 0.6f, editor->Pos.y + editor->Size.y * 0.6f});
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    h.ui.frames(3);
    CHECK(mode("main.py") == project::FileMode::Python);
    CHECK(file("main.py")->content == "print(1)\r\nprint(2)\r\n");

    // Code without blocks: the comparison asks first; Enter keeps the rest as raw Python.
    REQUIRE_FALSE(bench().change(id, [](project::Project& p) -> project::Outcome {
        p.files.push_back({"raw.py", "class A:\n    pass\nprint(1)\n"});
        return std::nullopt;
    }));
    projects().switchFileMode(id, "raw.py");
    REQUIRE(h.waitFor([&] { return !projects().switchingMode() && h.main.dialogs().isOpen(); }));
    CHECK(mode("raw.py") == project::FileMode::Python);
    h.ui.frames(3);
    REQUIRE(h.main.dialogs().isOpen());
    h.ui.key(ImGuiKey_Enter);
    h.ui.frames(3);
    CHECK_FALSE(h.main.dialogs().isOpen());
    CHECK(mode("raw.py") == project::FileMode::Blocks);
    CHECK(file("raw.py")->content.find("raw_python") != std::string::npos);
}

TEST_CASE_FIXTURE(Setup, "Blocks files follow the scenes they use, also when not open")
{
    REQUIRE(base::writeFile(folder / "show.py",
                            R"(# __blocks__: {"blocks":{"languageVersion":0,"blocks":[{"type":"when_program_starts","id":"h","x":40,"y":40,)"
                            R"("inputs":{"DO":{"block":{"type":"scene_show","id":"s","fields":{"SCENE":"menu"}}}}}]}})"
                            "\nold\n"));
    const int id = open();
    h.ui.frames(2);
    // Files no editor shows stay as they are until something they depend on changes.
    CHECK(bench().find(id)->project().file("show.py")->content.ends_with("\nold\n"));
    REQUIRE_FALSE(bench().change(id, [](project::Project& p) -> project::Outcome {
        p.files.push_back({"menu.py", R"(# __scene__: {"format":"b2op-scene","version":1,"bg":"#000000","widgets":[]})"
                                      "\nimport lvgl as lv\n"});
        return std::nullopt;
    }));
    h.ui.frames(2);
    CHECK(bench().find(id)->project().file("show.py")->content.ends_with("\nimport lvgl as lv\nimport menu\n\nmenu.show()\n"));
    settle();
    CHECK(onDisk("show.py").ends_with("menu.show()\n"));
}

TEST_CASE_FIXTURE(Setup, "The search panel finds, dismisses and replaces in every project file")
{
    REQUIRE(base::writeFile(folder / "lib/motor.py", "print('motor')\nPRINT = print\n"));
    const int id = open();
    h.main.panels().show("search");
    ui::ProjectSearch& search = h.main.language().search();
    search.options.query.text = "print";
    h.ui.frames(3);
    const auto files = [&] {
        std::vector<std::string> paths;
        for (const auto& r : search.results())
            paths.push_back(r.path + ":" + std::to_string(r.matches.size()));
        std::ranges::sort(paths);
        return paths;
    };
    // The header of the blocks file is no match, and its Python cannot be replaced here.
    CHECK(files() == std::vector<std::string>{"lib/blocks.py:1", "lib/motor.py:3", "main.py:2"});
    const auto file = [&](std::string_view path) {
        const auto it = std::ranges::find(search.results(), path, &ui::ProjectSearch::FileResult::path);
        REQUIRE(it != search.results().end());
        return static_cast<std::size_t>(it - search.results().begin());
    };
    CHECK(search.results()[file("lib/blocks.py")].readOnly);
    const ui::ProjectSearch::Match& first = search.results()[file("lib/motor.py")].matches[0];
    CHECK(first.preview == "print('motor')");
    CHECK(first.preview.substr(first.from, first.to - first.from) == "print");

    search.options.exclude = "lib";
    h.ui.frames(2);
    CHECK(files() == std::vector<std::string>{"main.py:2"});
    search.options.exclude.clear();
    search.options.include = "*.py";
    h.ui.frames(2);
    CHECK(files().size() == 3);

    search.dismissFile(file("main.py"));
    search.dismissMatch(file("lib/motor.py"), 0);
    CHECK(files() == std::vector<std::string>{"lib/blocks.py:1", "lib/motor.py:2"});

    search.options.replacement = "show";
    search.options.query.preserveCase = true;
    h.ui.frames(2);
    search.replaceMatch(file("lib/motor.py"), 0);
    CHECK(bench().find(id)->project().file("lib/motor.py")->content == "print('motor')\nSHOW = print\n");
    search.replaceAll();
    settle();
    CHECK(onDisk("lib/motor.py") == "print('motor')\nSHOW = show\n");
    CHECK(onDisk("main.py") == "print(1)\r\nprint(2)\r\n");
    CHECK(onDisk("lib/blocks.py") == project::newBlocksContent() + "print('generated')\n");

    // Another search brings dismissed results back.
    search.options.query.text = "print(";
    h.ui.frames(2);
    CHECK(files() == std::vector<std::string>{"lib/blocks.py:1", "lib/motor.py:1", "main.py:2"});
    search.clear();
    CHECK(search.results().empty());
}

TEST_CASE_FIXTURE(Setup, "The find bar finds as you type and replaces one match after another")
{
    open();
    REQUIRE(document());
    clickEditor();
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_F);
    h.ui.frames(2);
    h.ui.type("print");
    h.ui.frames(3);
    const ui::CodeEditor& editor = *document()->editor();
    CHECK(editor.selection() == lsp::Range{{0, 0}, {0, 5}});
    h.ui.key(ImGuiKey_Enter);
    h.ui.frames(2);
    CHECK(editor.selection() == lsp::Range{{1, 0}, {1, 5}});

    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_H);
    h.ui.frames(2);
    const ImGuiWindow* replace = window("/replace_");
    REQUIRE(replace);
    h.ui.click({replace->Pos.x + replace->Size.x / 4, replace->Pos.y + replace->Size.y / 2});
    h.ui.frames(2);
    h.ui.type("show");
    h.ui.frames(2);
    h.ui.key(ImGuiKey_Enter);
    h.ui.frames(3);
    CHECK(editor.text() == "print(1)\nshow(2)\n");
    h.ui.key(ImGuiKey_Escape);
    h.ui.frames(2);
    CHECK_FALSE(window("/find_"));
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
    const auto check = [&] {
        const ImGuiWindow* editor = window("###doc:" + document()->id());
        REQUIRE(editor);
        REQUIRE(editor->DockNode);
        REQUIRE(editor->DockNode->TabBar);
        int buttons = 0;
        int gaps = 0;
        for (const ImGuiTabItem& tab : editor->DockNode->TabBar->Tabs)
        {
            const bool trailing = (tab.Flags & ImGuiTabItemFlags_Trailing) != 0;
            buttons += trailing && !(tab.Flags & ImGuiTabItemFlags_Invisible);
            gaps += trailing && (tab.Flags & ImGuiTabItemFlags_Invisible);
        }
        CHECK(buttons == 4);
        CHECK(gaps == 1); // apart from the tabs
    };
    const int id = open();
    h.ui.frames(3);
    check();
    // Also when the editor in use is not the first of its tab bar.
    projects().openFile(id, "lib/blocks.py");
    h.ui.frames(5);
    REQUIRE(h.main.editors().count() == 2);
    REQUIRE(document()->path() == "lib/blocks.py");
    check();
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
    REQUIRE(h.main.dialogs().isOpen());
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
