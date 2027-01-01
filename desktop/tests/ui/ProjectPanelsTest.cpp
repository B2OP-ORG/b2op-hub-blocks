#include "MainUiHarness.h"
#include "Picture.h"
#include "base/Files.h"
#include "base/Process.h"
#include "base/Strings.h"
#include "device/MockHub.h"
#include "editor/CodeEditor.h"
#include "editor/LanguagePanels.h"
#include "editor/LanguageUi.h"
#include "editor/ProjectSearch.h"
#include "i18n/Translations.h"
#include "lsp/Stubs.h"
#include "projects/FileDocument.h"
#include "projects/ProjectUi.h"
#include "projects/remote/RemoteEditor.h"
#include "projects/remote/RemoteWidgets.h"
#include "remote/Edit.h"
#include "projects/scene/ImageEditor.h"
#include "projects/scene/SceneEditor.h"
#include "imaging/Imaging.h"
#include "ui/Look.h"
#include "projects/scene/SceneView.h"
#include "scene/Codegen.h"
#include "settings/Schema.h"
#include "ui/Textures.h"
#include "ui/Touch.h"

#include <imgui_internal.h>

#include "blocks/BlockCanvas.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <thread>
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

TEST_CASE("The outline follows when the file it shows is deleted")
{
    const std::vector<fs::path> ty = base::findPrograms("ty", base::Environment::forExternalPrograms());
    if (ty.empty())
    {
        MESSAGE("ty is not installed, skipped");
        return;
    }
    const test::TemporaryDirectory cache;
    test::MainUiHarness h({1280, 800}, 1, false, [&]() -> base::Result<lsp::LanguageService::Setup> {
        base::Result<lsp::StubLayout> stubs = lsp::prepareStubs(base::locatePaths().value().resources.value() / "stubs", cache.path());
        if (!stubs)
            return base::fail(stubs.error());
        return lsp::LanguageService::Setup{{ty.front(), {"server"}, {}}, *stubs, ""};
    });
    project::Workbench& bench = h.main.workbench();
    const fs::path folder = bench.createProject(bench.defaultWorkspace(), "Robot", project::FileMode::Python).value();
    int id = 0;
    h.main.projects().openFolder(folder, [&](int opened) { id = opened; });
    REQUIRE(h.waitFor([&] { return id != 0; }));
    h.main.panels().show("outline");
    const ui::OutlinePanel* outline = nullptr;
    for (const auto& entry : h.main.panels().all())
    {
        if (const auto* found = dynamic_cast<const ui::OutlinePanel*>(entry.panel.get()))
            outline = found;
    }
    REQUIRE(outline);
    const auto shows = [&](std::string_view name) {
        return outline->symbols().size() == 1 && outline->symbols().front().name == name;
    };
    h.main.projects().addFiles(id, {{.path = "one.py", .content = "def first():\n    pass\n"}});
    REQUIRE(h.waitFor([&] { return shows("first"); }));
    h.main.projects().addFiles(id, {{.path = "two.py", .content = "def second():\n    pass\n"}});
    REQUIRE(h.waitFor([&] { return shows("second"); }));

    // Deleted in a panel, which keeps the focus: the editor behind it is in front now.
    h.main.panels().show("explorer");
    h.ui.frames(3);
    bench.deleteFile(id, "two.py");
    CHECK(h.waitFor([&] { return shows("first"); }));
    CHECK(h.main.language().activeFile() == (folder / "one.py").lexically_normal());

    bench.deleteFile(id, "one.py");
    if (bench.find(id)->project().file("main.py"))
        bench.deleteFile(id, "main.py");
    h.ui.frames(3);
    CHECK(h.main.language().activeFile().empty());
    CHECK(outline->symbols().empty());
}

TEST_CASE("Help under the mouse in an editor stays on the screen and can be used")
{
    const std::vector<fs::path> ty = base::findPrograms("ty", base::Environment::forExternalPrograms());
    if (ty.empty())
    {
        MESSAGE("ty is not installed, skipped");
        return;
    }
    const test::TemporaryDirectory cache;
    test::MainUiHarness h({1280, 800}, 1, false, [&]() -> base::Result<lsp::LanguageService::Setup> {
        base::Result<lsp::StubLayout> stubs = lsp::prepareStubs(base::locatePaths().value().resources.value() / "stubs", cache.path());
        if (!stubs)
            return base::fail(stubs.error());
        return lsp::LanguageService::Setup{{ty.front(), {"server"}, {}}, *stubs, ""};
    });
    project::Workbench& bench = h.main.workbench();
    const fs::path folder = bench.createProject(bench.defaultWorkspace(), "Robot", project::FileMode::Python).value();
    int id = 0;
    h.main.projects().openFolder(folder, [&](int opened) { id = opened; });
    REQUIRE(h.waitFor([&] { return id != 0; }));
    // The name is in the first line, below the tabs.
    h.main.projects().addFiles(id, {{.path = "example.py", .content = "import hub; hub.ports.A.startPower(60)\n"}});
    lsp::LanguageService& service = h.main.language().service();
    REQUIRE(h.waitFor([&] { return service.status() == lsp::LanguageService::Status::Ready && !bench.find(id)->isDirty(); }));
    h.ui.frames(5);
    const auto* document = dynamic_cast<const ui::FileDocument*>(h.main.editors().active());
    REQUIRE(document);
    ui::CodeEditor& editor = *document->editor();
    const auto popup = []() -> const ImGuiWindow* {
        for (const ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
        {
            if (w->WasActive && std::string_view(w->Name).starts_with("##help") && !(w->Flags & ImGuiWindowFlags_ChildWindow))
                return w;
        }
        return nullptr;
    };
    ImVec2 at = editor.screenPosition({0, 26});
    at.y += editor.lineHeight() / 2;
    h.ui.moveMouse(at);
    REQUIRE(h.waitFor([&] { return popup() != nullptr; }));
    h.ui.frames(5);
    CHECK(ImRect({0, 0}, {1280, 800}).Contains(popup()->Rect()));
    CHECK_FALSE(popup()->Rect().Contains(at));

    const ImVec2 inside = popup()->Rect().GetCenter();
    h.ui.moveMouse(inside);
    std::this_thread::sleep_for(300ms);
    h.ui.frames(3);
    REQUIRE(popup());
    h.ui.click(inside);
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_A);
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_C);
    CHECK(std::string(ImGui::GetClipboardText()).contains("startPower"));
    CHECK_FALSE(std::string(ImGui::GetClipboardText()).contains("import hub;"));

    // Escape gives the keys back to the code, and typing does not bring the help back.
    h.ui.key(ImGuiKey_Escape);
    h.ui.frames(3);
    CHECK_FALSE(popup());
    h.ui.click(at);
    h.ui.type("x");
    std::this_thread::sleep_for(400ms);
    h.ui.frames(5);
    CHECK_FALSE(popup());
    CHECK(editor.text().contains("x"));
}

TEST_CASE("A file added to an open project reaches the language server without an edit")
{
    const std::vector<fs::path> ty = base::findPrograms("ty", base::Environment::forExternalPrograms());
    if (ty.empty())
    {
        MESSAGE("ty is not installed, skipped");
        return;
    }
    const test::TemporaryDirectory cache;
    test::MainUiHarness h({1280, 800}, 1, false, [&]() -> base::Result<lsp::LanguageService::Setup> {
        base::Result<lsp::StubLayout> stubs = lsp::prepareStubs(base::locatePaths().value().resources.value() / "stubs", cache.path());
        if (!stubs)
            return base::fail(stubs.error());
        return lsp::LanguageService::Setup{{ty.front(), {"server"}, {}}, *stubs, ""};
    });
    project::Workbench& bench = h.main.workbench();
    const fs::path folder = bench.createProject(bench.defaultWorkspace(), "Robot", project::FileMode::Python).value();
    int id = 0;
    h.main.projects().openFolder(folder, [&](int opened) { id = opened; });
    REQUIRE(h.waitFor([&] { return id != 0; }));
    lsp::LanguageService& service = h.main.language().service();
    REQUIRE(h.waitFor([&] { return service.status() == lsp::LanguageService::Status::Ready; }));

    // As the examples do it.
    const auto addAndCheck = [&] {
        h.main.projects().addFiles(id, {{.path = "example.py", .content = "import hub\n\n\ndef go():\n    pass\n"}});
        h.ui.frames(3);
        CHECK_FALSE(fs::exists(folder / "example.py")); // told to the server before it is saved
        REQUIRE(h.waitFor([&] { return bench.unsaved().empty() && !bench.find(id)->isDirty(); }));
        std::optional<std::vector<lsp::SemanticToken>> tokens;
        REQUIRE(service.semanticTokens(folder / "example.py", [&](std::vector<lsp::SemanticToken> t) { tokens = std::move(t); }) != 0);
        REQUIRE(h.waitFor([&] { return tokens.has_value(); }));
        CHECK_FALSE(tokens->empty());
    };
    addAndCheck();

    // Deleted and added again.
    bench.deleteFile(id, "example.py");
    REQUIRE(h.waitFor([&] { return !bench.find(id)->isDirty() && !fs::exists(folder / "example.py"); }));
    addAndCheck();
}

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

TEST_CASE_FIXTURE(Setup, "A scene file shows the scene as the hub draws it in its editor, or its Python")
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
    REQUIRE(document->sceneEditor());
    const ui::SceneView& view = document->sceneEditor()->view();
    REQUIRE(view.doc());
    CHECK(view.doc()->widgets.size() == 3);
    CHECK(view.problems().empty());
    CHECK(window("/scene_"));
    CHECK(window("###scene-outline-"));
    CHECK(window("###scene-properties-"));
    CHECK(window("###scene-palette-"));
    // Fit: the largest whole zoom with the room around the screen.
    const ImGuiWindow* area = window("/scene_");
    REQUIRE(area);
    const int fit = view.zoom();
    CHECK(fit >= 1);
    CHECK(static_cast<float>(192 * fit) <= area->Size.x);
    CHECK(static_cast<float>(192 * (fit + 1)) + 32 > std::min(area->Size.x, area->Size.y * 192 / 160));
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

TEST_CASE_FIXTURE(Setup, "The scene editor selects, moves, resizes, copies and takes it back")
{
    scene::SceneDoc doc = scene::emptyScene();
    doc.widgets.push_back(scene::makeWidget("label", 4, 4, doc));
    scene::SceneWidget button = scene::makeWidget("button", 40, 40, doc);
    button.json.update({{"w", 60}, {"h", 20}});
    doc.widgets.push_back(button);
    const std::string uid = button.uid();
    REQUIRE(base::writeFile(folder / "menu.py", scene::withSceneHeader(doc, scene::sceneToPython(doc, "menu"))));
    h.ui.resize({1600, 1000});
    const int id = open();
    projects().openFile(id, "menu.py");
    h.ui.frames(4);
    auto* document = const_cast<ui::FileDocument*>(this->document());
    REQUIRE(document);
    REQUIRE(document->sceneEditor());
    ui::SceneEditor& editor = *document->sceneEditor();
    const ImGuiWindow* area = window("/scene_");
    REQUIRE(area);
    const float zoom = static_cast<float>(editor.view().zoom());
    const ImVec2 room = area->ContentRegionRect.GetSize();
    const float left = std::floor(area->ContentRegionRect.Min.x + (room.x - 160 * zoom) / 2);
    const float top = std::floor(area->ContentRegionRect.Min.y + (room.y - 128 * zoom) / 2);
    const auto screen = [&](double x, double y) { return ImVec2{left + static_cast<float>(x) * zoom, top + static_cast<float>(y) * zoom}; };
    const auto saved = [&] {
        settle();
        const project::ProjectFile* file = bench().find(id)->project().file("menu.py");
        return *scene::splitSceneHeader(file->content).doc;
    };
    const auto at = [&](const scene::SceneDoc& d) { return std::pair{d.find(uid)->x(), d.find(uid)->y()}; };

    // A click selects, a drag moves (Alt: without the alignment guides).
    h.ui.click(screen(70, 50));
    CHECK(editor.selection() == std::set<std::string>{uid});
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, true);
    h.ui.drag(screen(70, 50), screen(75, 53));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, false);
    h.ui.frames(2);
    CHECK(at(saved()) == std::pair{45.0, 43.0});
    // The Python follows.
    CHECK(onDisk("menu.py").contains("button0.set_pos(45, 43)"));

    // Arrows nudge; Ctrl+Z takes steps back, Ctrl+Y does them again.
    h.ui.key(ImGuiKey_RightArrow);
    h.ui.key(ImGuiMod_Shift | ImGuiKey_DownArrow);
    CHECK(at(saved()) == std::pair{46.0, 47.0});
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(at(saved()) == std::pair{45.0, 43.0});
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(at(saved()) == std::pair{40.0, 40.0});
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Y);
    CHECK(at(saved()) == std::pair{45.0, 43.0});

    // The bottom-right handle resizes; the top-left corner stays.
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, true);
    h.ui.drag(screen(45 + 60, 43 + 20), screen(45 + 70, 43 + 24));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, false);
    h.ui.frames(2);
    {
        const scene::SceneDoc d = saved();
        CHECK(d.find(uid)->w() == 70);
        CHECK(d.find(uid)->h() == 24);
        CHECK(at(d) == std::pair{45.0, 43.0});
    }

    // Copy and paste: a second button beside it, selected.
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_C);
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_V);
    {
        const scene::SceneDoc d = saved();
        REQUIRE(d.widgets.size() == 3);
        CHECK(d.widgets[2].name() == "button1");
        CHECK(d.widgets[2].x() == 53);
        CHECK(editor.selection() == std::set<std::string>{d.widgets[2].uid()});
    }
    // Delete takes it away again.
    h.ui.key(ImGuiKey_Delete);
    CHECK(saved().widgets.size() == 2);

    // A band over the empty screen selects what it touches.
    h.ui.drag(screen(150, 2), screen(2, 60));
    CHECK(editor.selection().size() == 2);
    // Several selected: properties change all of them.
    editor.updateSelected([](const scene::SceneWidget&) { return base::Json{{"opacity", 50}}; }, "opacity");
    for (const scene::SceneWidget& w : saved().widgets)
        CHECK(w.numberOr("opacity", 100) == 50);

    // The palette adds below the others; hidden in the editor, a widget can't be picked.
    editor.select({});
    editor.addFromPalette("led");
    REQUIRE(editor.selection().size() == 1);
    const std::string led = *editor.selection().begin();
    CHECK(saved().find(led)->y() == 43 + 24 + 4);
    projects().sceneState().setHidden(ui::SceneEditorState::key(folder, "menu.py"), uid, true);
    editor.select({});
    h.ui.click(screen(60, 50));
    CHECK(editor.selection().empty());
    projects().sceneState().setHidden(ui::SceneEditorState::key(folder, "menu.py"), uid, false);
    h.ui.click(screen(60, 50));
    CHECK(editor.selection() == std::set<std::string>{uid});
}

TEST_CASE_FIXTURE(Setup, "The scene editor draws shapes, turns widgets, moves line points and crops arcs")
{
    scene::SceneDoc doc = scene::emptyScene();
    scene::SceneWidget button = scene::makeWidget("button", 40, 40, doc);
    button.json.update({{"w", 60}, {"h", 20}});
    doc.widgets.push_back(button);
    scene::SceneWidget line = scene::makeWidget("line", 10, 10, doc);
    line.json["points"] = {{0, 0}, {30, 0}};
    doc.widgets.push_back(line);
    scene::SceneWidget arc = scene::makeWidget("arc", 110, 70, doc);
    arc.json.update({{"w", 40}, {"h", 40}, {"crop", {{"x", 0}, {"y", 0}, {"w", 40}, {"h", 20}}}});
    doc.widgets.push_back(arc);
    REQUIRE(base::writeFile(folder / "menu.py", scene::withSceneHeader(doc, scene::sceneToPython(doc, "menu"))));
    h.ui.resize({1600, 1000});
    const int id = open();
    projects().openFile(id, "menu.py");
    h.ui.frames(4);
    ui::SceneEditor& editor = *const_cast<ui::FileDocument*>(this->document())->sceneEditor();
    const ImGuiWindow* area = window("/scene_");
    REQUIRE(area);
    const float zoom = static_cast<float>(editor.view().zoom());
    const ImVec2 room = area->ContentRegionRect.GetSize();
    const float left = std::floor(area->ContentRegionRect.Min.x + (room.x - 160 * zoom) / 2);
    const float top = std::floor(area->ContentRegionRect.Min.y + (room.y - 128 * zoom) / 2);
    const auto screen = [&](double x, double y) { return ImVec2{left + static_cast<float>(x) * zoom, top + static_cast<float>(y) * zoom}; };
    const auto saved = [&] {
        settle();
        return *scene::splitSceneHeader(bench().find(id)->project().file("menu.py")->content).doc;
    };

    // The rotate handle: off the top-right corner, away from the middle. Turned a quarter far out,
    // it takes 1° steps.
    editor.select({button.uid()});
    h.ui.frames(2);
    const ImVec2 corner = screen(100, 40), middle = screen(70, 50);
    const float length = std::hypot(corner.x - middle.x, corner.y - middle.y);
    const ImVec2 handle{corner.x + (corner.x - middle.x) / length * ui::px(14), corner.y + (corner.y - middle.y) / length * ui::px(14)};
    const ImVec2 from{handle.x - middle.x, handle.y - middle.y};
    const float far = 400 / std::hypot(from.x, from.y);
    h.ui.drag(handle, {middle.x - from.y * far, middle.y + from.x * far});
    CHECK(std::abs(saved().find(button.uid())->numberOr("angle", 0) - 90) <= 1);

    // A line's point moves; the line keeps its points from 0, 0.
    editor.select({line.uid()});
    h.ui.frames(2);
    h.ui.drag(screen(10 + 1, 10 + 1), screen(10 + 1 - 4, 10 + 1 + 6));
    {
        const scene::SceneDoc d = saved();
        const scene::SceneWidget* l = d.find(line.uid());
        CHECK(l->x() == 6);
        CHECK(l->y() == 10);
        CHECK(scene::points(*l) == std::vector<scene::Point>{{0, 6}, {34, 0}});
    }

    // The crop window's bottom edge goes down.
    editor.select({arc.uid()});
    h.ui.frames(2);
    h.ui.drag(screen(130, 90), screen(130, 100));
    CHECK(scene::effectiveCrop(*saved().find(arc.uid())) == scene::Box{0, 0, 40, 30});

    // Rectangle: drawn as a box, the tool ends.
    editor.setTool("rect");
    h.ui.frames(1);
    h.ui.drag(screen(10, 90), screen(30, 110));
    {
        const scene::SceneDoc d = saved();
        const scene::SceneWidget& r = d.widgets.back();
        CHECK(r.kind() == "rect");
        CHECK(std::tuple{r.x(), r.y(), r.w(), r.h()} == std::tuple{10.0, 90.0, 20.0, 20.0});
        CHECK(editor.tool().empty());
        CHECK(editor.selection() == std::set<std::string>{r.uid()});
    }
    // Polyline: clicks, then a click on the first point closes it.
    editor.setTool("polyline");
    h.ui.frames(1);
    h.ui.click(screen(60, 80));
    h.ui.click(screen(80, 80));
    h.ui.click(screen(70, 95));
    h.ui.click(screen(60, 80));
    {
        const scene::SceneDoc d = saved();
        const scene::SceneWidget& l = d.widgets.back();
        CHECK(l.kind() == "line");
        CHECK(l.truthy("closed"));
        CHECK(scene::points(l) == std::vector<scene::Point>{{0, 0}, {20, 0}, {10, 15}});
        CHECK(l.x() == 60);
    }
}

TEST_CASE_FIXTURE(Setup, "Renaming a scene or a widget offers to change the programs using it")
{
    scene::SceneDoc doc = scene::emptyScene();
    doc.widgets.push_back(scene::makeWidget("label", 4, 4, doc));
    const std::string uid = doc.widgets[0].uid();
    REQUIRE(base::writeFile(folder / "menu.py", scene::withSceneHeader(doc, scene::sceneToPython(doc, "menu"))));
    REQUIRE(base::writeFile(folder / "prog.py",
                            std::string(project::kBlocksHeaderPrefix) +
                                R"({"blocks":{"languageVersion":0,"blocks":[{"type":"when_program_starts","id":"s","x":10,"y":10,"inputs":{"DO":{"block":{"type":"scene_set_text","id":"t","fields":{"WIDGET":"menu.label0"},"inputs":{"TEXT":{"shadow":{"type":"text","id":"q","fields":{"TEXT":"Hi"}}}}}}}}]}})"
                                "\n"));
    REQUIRE(base::writeFile(folder / "tool.py", "import menu\nmenu.label0.set_text('x')\n"));
    const int id = open();
    projects().openFile(id, "menu.py");
    h.ui.frames(4);
    ui::SceneEditor& editor = *const_cast<ui::FileDocument*>(this->document())->sceneEditor();
    const auto content = [&](const std::string& path) { return bench().find(id)->project().file(path)->content; };

    // A widget: the dialog lists the blocks file and the Python line; Enter renames and updates.
    editor.renameWidget(uid, "title");
    h.ui.frames(3);
    REQUIRE(h.main.dialogs().isOpen());
    h.ui.key(ImGuiKey_Enter);
    h.ui.frames(3);
    CHECK_FALSE(h.main.dialogs().isOpen());
    CHECK(editor.doc()->find(uid)->name() == "title");
    CHECK(content("prog.py").contains(R"("WIDGET":"menu.title")"));
    // The Python of the blocks follows with the scenes.
    REQUIRE(h.waitFor([&] { return content("prog.py").contains("menu.title.set_text"); }));
    CHECK(content("tool.py").contains("menu.label0")); // Python files are only listed

    // The scene file: its module changes in the blocks too.
    projects().renameEntry(id, "menu.py", "screen.py", false);
    h.ui.frames(3);
    REQUIRE(h.main.dialogs().isOpen());
    h.ui.key(ImGuiKey_Enter);
    h.ui.frames(3);
    CHECK(bench().find(id)->project().file("screen.py"));
    CHECK(content("prog.py").contains(R"("WIDGET":"screen.title")"));
    // Undone and made again with its uses.
    REQUIRE(bench().fileActions()->undo());
    h.ui.frames(3);
    CHECK(bench().find(id)->project().file("menu.py"));
    CHECK(content("prog.py").contains(R"("WIDGET":"menu.title")"));
    REQUIRE(bench().fileActions()->redo());
    h.ui.frames(3);
    CHECK(content("prog.py").contains(R"("WIDGET":"screen.title")"));

    // Nothing uses it: no question.
    projects().renameEntry(id, "tool.py", "tools.py", false);
    h.ui.frames(2);
    CHECK_FALSE(h.main.dialogs().isOpen());
}

TEST_CASE_FIXTURE(Setup, "Scene images: upload, a new size, a crop; the button simulation")
{
    scene::SceneDoc doc = scene::emptyScene();
    doc.widgets.push_back(scene::makeWidget("button", 4, 4, doc));
    REQUIRE(base::writeFile(folder / "menu.py", scene::withSceneHeader(doc, scene::sceneToPython(doc, "menu"))));
    h.ui.resize({1600, 1000});
    const int id = open();
    projects().openFile(id, "menu.py");
    h.ui.frames(4);
    ui::SceneEditor& editor = *const_cast<ui::FileDocument*>(this->document())->sceneEditor();
    const auto project = [&]() -> const project::Project& { return bench().find(id)->project(); };
    const auto sizeOf = [&](const std::string& path) { return ui::imageSize(project().file(path)->content).value_or(std::pair{0, 0}); };

    // Upload: the original kept (written with the project), a PNG that fits the screen.
    imaging::Image photo{320, 200, std::vector<std::uint8_t>(320 * 200 * 4, 180)};
    editor.uploadImage("Photo.png", imaging::encodePng(photo), scene::Vec{80, 64}, std::nullopt);
    h.ui.frames(2);
    REQUIRE(editor.selection().size() == 1);
    const std::string image = *editor.selection().begin();
    CHECK(editor.doc()->find(image)->text("src") == "images/photo.png");
    CHECK(sizeOf("images/photo.png") == std::pair{160, 100});
    const std::string hash = project().sources["images/photo.png"]["hash"].get<std::string>();
    settle();
    CHECK(fs::exists(folder / ".b2op-originals" / hash));

    // A new size makes the picture again from the original.
    editor.updateSelected([](const scene::SceneWidget&) { return base::Json{{"w", 64}, {"h", 40}}; }, "size");
    h.ui.frames(2);
    CHECK(sizeOf("images/photo.png") == std::pair{64, 40});

    // The image's tab crops it: sharp, a size of its own; the widget follows.
    projects().openFile(id, "images/photo.png");
    h.ui.frames(3);
    ui::ImageEditor* crop = const_cast<ui::FileDocument*>(this->document())->imageEditor();
    REQUIRE(crop);
    REQUIRE(crop->start(id, "images/photo.png"));
    h.ui.frames(2);
    crop->crop() = {0, 0, 100, 100};
    crop->setSize(50, 50);
    crop->setScaling(imaging::Scaling::Sharp);
    REQUIRE(crop->apply(id, "images/photo.png"));
    CHECK(sizeOf("images/photo.png") == std::pair{50, 50});
    CHECK(project().sources["images/photo.png"]["crop"] == base::Json{{"x", 0}, {"y", 0}, {"w", 100}, {"h", 100}});
    CHECK(scene::splitSceneHeader(project().file("menu.py")->content).doc->find(image)->w() == 50);

    // The simulation: the hub's buttons reach the program as events.
    projects().openFile(id, "menu.py");
    h.ui.frames(3);
    editor.setPreview(true);
    h.ui.frames(3);
    const ImGuiWindow* area = window("/scene_");
    REQUIRE(area);
    h.ui.click({area->Pos.x + 10, area->Pos.y + 10});
    h.ui.key(ImGuiKey_Enter);
    for (int i = 0; i < 10; ++i)
    {
        h.ui.frames(1);
        std::this_thread::sleep_for(20ms);
    }
    CHECK(std::ranges::find(editor.events(), "menu.on(\"button0\") → cb()") != editor.events().end());
    editor.setPreview(false);
}

TEST_CASE_FIXTURE(Setup, "The scene outline selects, renames and moves widgets; the parts can be closed")
{
    scene::SceneDoc doc = scene::emptyScene();
    doc.widgets.push_back(scene::makeWidget("label", 4, 4, doc));
    scene::SceneWidget panel = scene::makeWidget("panel", 40, 30, doc);
    panel.json.update({{"w", 80}, {"h", 60}});
    doc.widgets.push_back(panel);
    doc.widgets.push_back(scene::makeWidget("button", 10, 100, doc));
    const std::string label = doc.widgets[0].uid(), panelUid = doc.widgets[1].uid(), button = doc.widgets[2].uid();
    REQUIRE(base::writeFile(folder / "menu.py", scene::withSceneHeader(doc, scene::sceneToPython(doc, "menu"))));
    h.ui.resize({1600, 1000});
    const int id = open();
    projects().openFile(id, "menu.py");
    h.ui.frames(4);
    auto* document = const_cast<ui::FileDocument*>(this->document());
    REQUIRE(document->sceneEditor());
    ui::SceneEditor& editor = *document->sceneEditor();
    const ImGuiWindow* outline = window("###scene-outline-");
    REQUIRE(outline);
    const float step = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y;
    const auto row = [&](int i, float frac = 0.5f) {
        return ImVec2{outline->ContentRegionRect.Min.x + 80, outline->ContentRegionRect.Min.y + step * static_cast<float>(i) + ImGui::GetFrameHeight() * frac};
    };
    const auto saved = [&] {
        settle();
        return *scene::splitSceneHeader(bench().find(id)->project().file("menu.py")->content).doc;
    };

    // Ctrl adds, Shift takes a range.
    h.ui.click(row(1));
    CHECK(editor.selection() == std::set<std::string>{label});
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    h.ui.click(row(3));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    CHECK(editor.selection() == std::set<std::string>{label, button});
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    h.ui.click(row(1));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    CHECK(editor.selection().size() == 3);

    // A double click renames.
    h.ui.doubleClick(row(1));
    h.ui.frames(2);
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_A);
    h.ui.type("title");
    h.ui.key(ImGuiKey_Enter);
    CHECK(saved().find(label)->name() == "title");
    // A name that is taken is not.
    h.ui.doubleClick(row(1));
    h.ui.frames(2);
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_A);
    h.ui.type("panel0");
    h.ui.key(ImGuiKey_Enter);
    CHECK(saved().find(label)->name() == "title");

    // Dragged onto the middle of the panel's row, the button goes into the panel.
    h.ui.drag(row(3), row(2));
    {
        const scene::SceneDoc d = saved();
        CHECK(d.find(button)->parent() == panelUid);
    }
    // Dragged onto the top edge of the label's row, back on the screen before it.
    h.ui.frames(2);
    h.ui.drag(row(3), row(1, 0.1f));
    {
        const scene::SceneDoc d = saved();
        CHECK_FALSE(d.find(button)->parent().has_value());
        CHECK(d.widgets[0].uid() == button);
    }

    // A part closed from the toolbar stays closed, also in the next scene tab.
    ui::SceneEditorState& state = projects().sceneState();
    state.setOpen("palette", false);
    h.ui.frames(3);
    CHECK_FALSE(window("###scene-palette-"));
    CHECK(window("###scene-outline-"));
    const base::Json file = base::readJsonFile(h.paths().state / "scene-editor.json").value();
    CHECK(file["layout"]["closed"] == base::Json::array({"palette"}));
    state.setOpen("palette", true);
    h.ui.frames(3);
    CHECK(window("###scene-palette-"));

    // Another arrangement: every scene tab builds it.
    ui::SceneEditorState::Layout layout = ui::SceneEditorState::defaultLayout();
    layout.left.groups = {{"outline"}, {"palette"}, {"properties"}};
    layout.left.shares = {0.3f, 0.3f, 0.4f};
    layout.right = {};
    state.setLayout(layout);
    h.ui.frames(3);
    const ImGuiWindow* properties = window("###scene-properties-");
    const ImGuiWindow* stage = window("/scene_");
    REQUIRE(properties);
    REQUIRE(stage);
    CHECK(properties->Pos.x < stage->Pos.x);
    CHECK(state.layout() == layout);
}

TEST_CASE_FIXTURE(Setup, "The remote controller editor places, moves, resizes, turns, copies and takes it back")
{
    remote::Layout start = remote::emptyLayout();
    start.widgets.push_back(remote::makeWidget("slider", 16, 16, {}));
    start.widgets.push_back(remote::makeWidget("button", 16, 112, remote::layoutSymbols(start, "controller.remote")));
    const std::string slider = start.widgets[0].uid();
    const std::string push = start.widgets[1].uid();
    REQUIRE(base::writeFile(folder / "controller.remote", remote::serializeLayout(start)));
    h.ui.resize({1600, 1000});
    const int id = open();
    projects().openFile(id, "controller.remote");
    h.ui.frames(4);
    auto* document = const_cast<ui::FileDocument*>(this->document());
    REQUIRE(document);
    REQUIRE(document->remoteEditor());
    ui::RemoteEditor& editor = *document->remoteEditor();
    REQUIRE(editor.layout());
    if (const char* shot = std::getenv("B2OP_REMOTE_SHOT"))
    {
        h.ui.frames(2);
        test::writeQoi(shot, h.ui.picture());
    }
    const auto saved = [&] {
        settle();
        return remote::parseLayout(onDisk("controller.remote")).value();
    };
    const auto at = [&](const remote::Layout& l, const std::string& uid) { return std::pair{l.find(uid)->x(), l.find(uid)->y()}; };
    const auto centre = [&](const std::string& uid) {
        const remote::Widget& w = *editor.layout()->find(uid);
        return editor.toScreen({w.x() + w.w() / 2, w.y() + w.h() / 2});
    };

    // A click selects, a drag moves on the grid.
    h.ui.click(centre(push));
    CHECK(editor.selection() == std::set<std::string>{push});
    const ImVec2 c = centre(push);
    h.ui.drag(c, {c.x + 21, c.y + 3});
    h.ui.frames(2);
    CHECK(at(saved(), push) == std::pair{40.0, 112.0});

    // Arrows move by the grid (Shift: four steps); Ctrl+Z takes steps back, Ctrl+Y does them again.
    h.ui.key(ImGuiKey_DownArrow);
    h.ui.key(ImGuiMod_Shift | ImGuiKey_RightArrow);
    CHECK(at(saved(), push) == std::pair{72.0, 120.0});
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(at(saved(), push) == std::pair{40.0, 112.0});
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(at(saved(), push) == std::pair{16.0, 112.0});
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Y);
    CHECK(at(saved(), push) == std::pair{40.0, 112.0});

    // The handle at the bottom-right corner resizes on the grid.
    {
        const remote::Widget& w = *editor.layout()->find(push);
        const ImVec2 corner = editor.toScreen({w.x() + w.w(), w.y() + w.h()});
        h.ui.drag(corner, {corner.x + 30, corner.y + 13});
        h.ui.frames(2);
        const remote::Layout l = saved();
        CHECK(l.find(push)->w() == 160);
        CHECK(l.find(push)->h() == 80);
        CHECK(at(l, push) == std::pair{40.0, 112.0});
    }

    // The handle beyond the top-right corner turns it, by 15° steps near the widget.
    {
        const remote::Widget w = *editor.layout()->find(push);
        const ImVec2 mid = editor.toScreen({w.x() + w.w() / 2, w.y() + w.h() / 2});
        const ImVec2 corner = editor.toScreen({w.x() + w.w(), w.y()});
        const float dx = corner.x - mid.x;
        const float dy = corner.y - mid.y;
        const float len = std::hypot(dx, dy);
        const ImVec2 handle{corner.x + dx / len * 14, corner.y + dy / len * 14};
        // A quarter turn clockwise about the middle.
        const ImVec2 to{mid.x - (handle.y - mid.y), mid.y + (handle.x - mid.x)};
        h.ui.drag(handle, to);
        h.ui.frames(2);
        CHECK(saved().find(push)->angle() == 90);
        editor.update(push, {{"angle", nullptr}});
        CHECK_FALSE(saved().find(push)->has("angle"));
    }

    // Copy and paste: a copy beside it with a new name and id, selected.
    h.ui.click(centre(push));
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_C);
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_V);
    {
        const remote::Layout l = saved();
        REQUIRE(l.widgets.size() == 3);
        CHECK(l.widgets[2].name() == "go2");
        CHECK(l.widgets[2].id() == 2);
        CHECK(l.widgets[2].x() == 56);
        CHECK(editor.selection() == std::set<std::string>{l.widgets[2].uid()});
    }
    h.ui.key(ImGuiKey_Delete);
    CHECK(saved().widgets.size() == 2);

    // A band over the empty canvas selects what it touches; several line up.
    h.ui.drag(editor.toScreen({500, 4}), editor.toScreen({4, 300}));
    CHECK(editor.selection() == std::set<std::string>{slider, push});
    editor.alignSelected(remote::Align::Left);
    CHECK(at(saved(), push) == std::pair{16.0, 112.0});

    // The palette adds below the others with a free name; Fit moves everything to the corner.
    editor.select({});
    editor.addFromPalette("joystick");
    REQUIRE(editor.selection().size() == 1);
    const std::string stick = *editor.selection().begin();
    CHECK(saved().find(stick)->y() == 112 + 80 + 16);
    CHECK(saved().find(stick)->name() == "stick");
    editor.update(slider, {{"x", -40}});
    editor.fit();
    h.ui.frames(2);
    CHECK(saved().find(slider)->x() == remote::kMargin);

    // A name used twice is marked in the properties and in the layout.
    editor.update(stick, {{"name", "speed"}});
    h.ui.frames(2);
    CHECK(saved().find(stick)->name() == "speed");
}

TEST_CASE_FIXTURE(Setup, "Remote preview: controls react to the pointer and keys, indicators show samples, nothing is written")
{
    remote::Layout start = remote::emptyLayout();
    const auto add = [&](const char* kind, double x, double y, base::Json extra = base::Json::object()) {
        remote::Widget w = remote::makeWidget(kind, x, y, remote::layoutSymbols(start, "controller.remote"));
        w.json.update(extra);
        start.widgets.push_back(w);
        return w;
    };
    const remote::Widget slider = add("slider", 16, 16, {{"springBack", false}});
    const remote::Widget toggle = add("switch", 272, 16);
    const remote::Widget push = add("button", 16, 104);
    const remote::Widget stick = add("joystick", 160, 104);
    const remote::Widget text = add("text_input", 16, 320);
    const remote::Widget lamp = add("led", 352, 104);
    const remote::Widget turned = add("slider", 352, 200, {{"angle", 90}, {"name", "up"}});
    REQUIRE(base::writeFile(folder / "controller.remote", remote::serializeLayout(start)));
    h.ui.resize({1600, 1000});
    const int id = open();
    projects().openFile(id, "controller.remote");
    h.ui.frames(4);
    ui::RemoteEditor& editor = *const_cast<ui::FileDocument*>(this->document())->remoteEditor();
    editor.setPreview(true);
    h.ui.frames(2);
    const auto value = [&](const std::string& name) { return editor.values()->at(name); };
    // A point of a widget's control (fractions of its box) on the screen.
    const auto on = [&](const remote::Widget& w, double fx, double fy, bool send = false) {
        ui::RemoteWidgetLook look;
        look.showing = true;
        look.values = editor.values();
        const ui::RemoteParts parts = ui::remoteParts(w, look, editor.canvas().factor());
        const remote::Box b = send ? parts.send : parts.control;
        return editor.toScreen(ui::fromUpright(w, {b.x + b.w * fx, b.y + b.h * fy}));
    };
    CHECK(value("speed") == 0);
    CHECK(editor.indicatorValue(lamp) == base::Json(true));

    // Sliders follow the pointer along the track; a quarter-turned one stands upright, bottom to top.
    h.ui.drag(on(slider, 0.5, 0.5), on(slider, 1.0, 0.5));
    CHECK(value("speed") == 100);
    h.ui.drag(on(turned, 0.5, 0.5), on(turned, 0.5, 0.99));
    CHECK(value("up") == -100);
    // Keys on the focused slider.
    h.ui.click(on(slider, 0.5, 0.5));
    CHECK(editor.focusedWidget() == slider.uid());
    h.ui.key(ImGuiKey_Home);
    CHECK(value("speed") == -100);
    h.ui.key(ImGuiKey_RightArrow);
    CHECK(value("speed") == -99);

    // A click toggles a switch; a button is true while held.
    h.ui.click(on(toggle, 0.5, 0.5));
    CHECK(value("light") == true);
    h.ui.moveMouse(on(push, 0.5, 0.5));
    h.ui.press();
    h.ui.frames(2);
    CHECK(value("go") == true);
    h.ui.release();
    h.ui.frames(2);
    CHECK(value("go") == false);

    // A joystick follows the pointer within its circle and goes back to the middle.
    h.ui.moveMouse(on(stick, 0.5, 0.5));
    h.ui.press();
    // (A pixel is a little more than one step of the range.)
    const auto near = [&](const std::string& name, int expected) { return std::abs(value(name).get<int>() - expected) <= 1; };
    h.ui.moveMouse(on(stick, 1.0, 0.5));
    h.ui.frames(2);
    CHECK(value("stick_x") == 100);
    CHECK(near("stick_y", 0));
    h.ui.moveMouse(on(stick, 0.5, 0.0));
    h.ui.frames(2);
    CHECK(near("stick_x", 0));
    CHECK(value("stick_y") == 100);
    h.ui.release();
    h.ui.frames(2);
    CHECK(value("stick_y") == 0);

    // A text input takes typing in a field over it; Enter and Send send.
    h.ui.click(on(text, 0.5, 0.5));
    CHECK(editor.editingText() == text.uid());
    h.ui.type("hello");
    h.ui.key(ImGuiKey_Enter);
    CHECK(value("text") == "hello");
    h.ui.type("!");
    h.ui.click(on(text, 0.5, 0.5, true));
    CHECK(value("text") == "hello!");
    // Send keeps the typing going; Esc ends it.
    h.ui.type("?");
    h.ui.key(ImGuiKey_Enter);
    CHECK(value("text") == "hello!?");
    h.ui.key(ImGuiKey_Escape);
    CHECK(editor.editingText().empty());

    // Nothing of this is written; edit mode forgets the values.
    settle();
    CHECK(onDisk("controller.remote") == remote::serializeLayout(start));
    editor.setPreview(false);
    CHECK(editor.values() == nullptr);
}

TEST_CASE_FIXTURE(Setup, "Remote run mode: live while the program runs, one hub or several; held controls let go when the window does")
{
    remote::Layout start = remote::emptyLayout();
    const auto add = [&](const char* kind, double x, double y, base::Json extra = base::Json::object()) {
        remote::Widget w = remote::makeWidget(kind, x, y, remote::layoutSymbols(start, "controller.remote"));
        w.json.update(extra);
        start.widgets.push_back(w);
        return w;
    };
    const remote::Widget push = add("button", 16, 16);
    const remote::Widget lamp = add("led", 160, 16, {{"name", "lamp"}});
    REQUIRE(base::writeFile(folder / "controller.remote", remote::serializeLayout(start)));
    REQUIRE(base::writeFile(folder / "main.py", "import remote\nwhile True:\n    pass\n"));
    // Two hubs.
    std::vector<std::shared_ptr<device::MockHub>> hubs;
    std::vector<std::string> keys;
    for (const char* chip : {"0000000000AA", "0000000000BB"})
    {
        device::MockHub::Options options;
        options.chipId = chip;
        options.name = std::string("Hub ") + chip[11];
        hubs.push_back(std::make_shared<device::MockHub>(std::move(options)));
        const std::string port = std::string("/dev/ttyACM") + std::to_string(keys.size());
        h.world->plug(port, hubs.back());
        REQUIRE(h.waitFor([&] { return std::ranges::any_of(h.devices.found(), [&](const auto& f) { return f.address == port; }); }));
        std::optional<base::Result<std::string>> key;
        const std::vector<device::DeviceManager::Found> found = h.devices.found();
        h.devices.connect(*std::ranges::find(found, port, &device::DeviceManager::Found::address), [&](base::Result<std::string> r) { key = std::move(r); });
        REQUIRE(h.waitFor([&] { return key.has_value(); }));
        REQUIRE(*key);
        keys.push_back(**key);
    }
    const auto slot = [&](std::size_t hub, const std::string& name) -> std::optional<device::RemoteValue> {
        for (const auto& [id, s] : hubs[hub]->remoteSlots())
            if (s.name == name)
                return s.value;
        return std::nullopt;
    };
    const auto pressed = [&](std::size_t hub) {
        const auto v = slot(hub, "go");
        return v && std::get<bool>(*v);
    };

    h.ui.resize({1600, 1000});
    const int id = open();
    projects().openFile(id, "controller.remote");
    h.ui.frames(4);
    ui::RemoteEditor& editor = *const_cast<ui::FileDocument*>(this->document())->remoteEditor();
    CHECK_FALSE(editor.isLive());
    editor.select({push.uid()});
    const auto middle = [&](const remote::Widget& w) {
        ui::RemoteWidgetLook look;
        look.showing = true;
        look.values = editor.values();
        const remote::Box b = ui::remoteParts(w, look, editor.canvas().factor()).control;
        return editor.toScreen(ui::fromUpright(w, {b.x + b.w / 2, b.y + b.h / 2}));
    };

    // A program with this layout starts: run mode, the editor's tools are gone.
    h.main.runner().runFile(id, "main.py", keys[0]);
    REQUIRE(h.waitFor([&] { return editor.takesInput(); }));
    CHECK(editor.shownHub() == keys[0]);
    CHECK(editor.selection().empty());
    editor.setPreview(true);
    CHECK_FALSE(editor.isPreview());
    CHECK(editor.values()->at("go") == false);

    // The button is pressed on the hub while held.
    h.ui.moveMouse(middle(push));
    h.ui.press();
    REQUIRE(h.waitFor([&] { return pressed(0); }));
    h.ui.release();
    REQUIRE(h.waitFor([&] { return !pressed(0); }));
    // Held while the window loses the focus: let go at once.
    h.ui.press();
    REQUIRE(h.waitFor([&] { return pressed(0); }));
    h.main.windowFocus(false);
    CHECK(editor.values()->at("go") == false);
    REQUIRE(h.waitFor([&] { return !pressed(0); }));
    h.ui.release();
    h.main.windowFocus(true);
    h.ui.frames(2);

    // An assigned key presses it too, once the controller has the focus.
    editor.assign(push.uid(), "key", "Space");
    h.ui.click(editor.toScreen({300, 300}));
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Space, true);
    REQUIRE(h.waitFor([&] { return pressed(0); }));
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Space, false);
    REQUIRE(h.waitFor([&] { return !pressed(0); }));

    // Indicators show what the program sends.
    CHECK_FALSE(editor.indicatorValue(lamp).has_value());
    REQUIRE(hubs[0]->programCreates(60, "lamp", device::RemoteType::Bool));
    REQUIRE(hubs[0]->programSends(60, true));
    REQUIRE(h.waitFor([&] { return editor.indicatorValue(lamp) == base::Json(true); }));

    // A second hub: the switch picks whose controller is shown and used.
    h.main.runner().runFile(id, "main.py", keys[1]);
    REQUIRE(h.waitFor([&] { return editor.liveHubs().size() == 2; }));
    CHECK(editor.shownHub() == keys[0]);
    editor.showHub(keys[1]);
    REQUIRE(h.waitFor([&] { return editor.takesInput() && editor.shownHub() == keys[1]; }));
    CHECK_FALSE(editor.indicatorValue(lamp).has_value());
    h.ui.moveMouse(middle(push));
    h.ui.press();
    REQUIRE(h.waitFor([&] { return pressed(1); }));
    CHECK_FALSE(pressed(0));
    // Minimised: every live hub lets go.
    h.main.windowHidden();
    REQUIRE(h.waitFor([&] { return !pressed(1); }));
    h.ui.release();
    h.ui.frames(2);

    // The shown hub's program ends: back to the other one; the last end: edit mode.
    hubs[1]->programEnds();
    REQUIRE(h.waitFor([&] { return editor.liveHubs().size() == 1; }));
    CHECK(editor.shownHub() == keys[0]);
    h.main.runner().stop(id);
    REQUIRE(h.waitFor([&] { return !editor.isLive(); }));
    CHECK(editor.values() == nullptr);
    CHECK_FALSE(editor.isShowing());
    settle();
    CHECK(onDisk("controller.remote") == remote::serializeLayout(start));
}

TEST_CASE_FIXTURE(Setup, "Remote keys, gamepad and fingers steer the controls; assignments stay out of the file")
{
    remote::Layout start = remote::emptyLayout();
    const auto add = [&](const char* kind, double x, double y, base::Json extra = base::Json::object()) {
        remote::Widget w = remote::makeWidget(kind, x, y, remote::layoutSymbols(start, "controller.remote"));
        w.json.update(extra);
        start.widgets.push_back(w);
        return w;
    };
    const remote::Widget push = add("button", 16, 16);
    const remote::Widget slider = add("slider", 16, 104, {{"springBack", true}});
    const remote::Widget stick = add("joystick", 16, 200);
    const remote::Widget stick2 = add("joystick", 200, 200, {{"name", "aim"}});
    REQUIRE(base::writeFile(folder / "controller.remote", remote::serializeLayout(start)));
    h.ui.resize({1600, 1000});
    const int id = open();
    projects().openFile(id, "controller.remote");
    h.ui.frames(4);
    ui::RemoteEditor& editor = *const_cast<ui::FileDocument*>(this->document())->remoteEditor();

    // A key is assigned by pressing it, in the widget's properties; Delete does nothing else then.
    editor.select({push.uid()});
    h.ui.frames(2);
    editor.captureKey(push.uid(), "key");
    h.ui.frames(1);
    h.ui.key(ImGuiKey_Delete);
    CHECK(editor.capturingSlot().empty());
    CHECK(editor.assignment(push.uid()).at("key") == "Delete");
    REQUIRE(editor.layout()->find(push.uid()));
    editor.captureKey(push.uid(), "key");
    h.ui.frames(1);
    h.ui.key(ImGuiKey_Space);
    CHECK(editor.assignment(push.uid()).at("key") == "Space");
    editor.assign(push.uid(), "pad", "GamepadFaceDown");
    editor.assign(slider.uid(), "more", "W");
    editor.assign(slider.uid(), "axis", "GamepadR2");
    editor.assign(stick.uid(), "keys", "xy");
    editor.assign(stick.uid(), "up", "UpArrow");
    editor.assign(stick.uid(), "stick", "left");
    editor.select({});
    h.ui.frames(2);

    // Preview: keys act once the controller has the focus (a click on its background).
    editor.setPreview(true);
    const auto value = [&](const std::string& name) { return editor.values()->at(name); };
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetWindowFocus(nullptr);
    h.ui.frames(2);
    io.AddKeyEvent(ImGuiKey_Space, true);
    h.ui.frames(2);
    CHECK(value("go") == false);
    io.AddKeyEvent(ImGuiKey_Space, false);
    h.ui.frames(2);
    h.ui.click(editor.toScreen({200, 400}));
    io.AddKeyEvent(ImGuiKey_Space, true);
    h.ui.frames(2);
    CHECK(value("go") == true);
    io.AddKeyEvent(ImGuiKey_Space, false);
    h.ui.frames(2);
    CHECK(value("go") == false);
    // A slider key steps and repeats while held; a spring-back slider returns.
    io.AddKeyEvent(ImGuiKey_W, true);
    h.ui.frames(2);
    CHECK(value("speed") == 1);
    h.ui.frames(30); // half a second
    CHECK(value("speed").get<double>() > 2);
    io.AddKeyEvent(ImGuiKey_W, false);
    h.ui.frames(2);
    CHECK(value("speed") == 0);
    // The arrow is the joystick's now, not the focused widget's.
    io.AddKeyEvent(ImGuiKey_UpArrow, true);
    h.ui.frames(2);
    CHECK(value("stick_y") == 100);
    io.AddKeyEvent(ImGuiKey_UpArrow, false);
    h.ui.frames(2);
    CHECK(value("stick_y") == 0);

    // The gamepad: a button, a trigger, a stick.
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    io.AddKeyEvent(ImGuiKey_GamepadFaceDown, true);
    io.AddKeyAnalogEvent(ImGuiKey_GamepadR2, true, 0.5f);
    io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickLeft, true, 1.0f);
    h.ui.frames(2);
    CHECK(value("go") == true);
    CHECK(value("speed") == 50);
    CHECK(value("stick_x") == -100);
    // A hidden tab lets go of everything.
    projects().openFile(id, "main.py");
    h.ui.frames(3);
    CHECK(value("go") == false);
    CHECK(value("speed") == 0);
    CHECK(value("stick_x") == 0);
    io.AddKeyEvent(ImGuiKey_GamepadFaceDown, false);
    io.AddKeyAnalogEvent(ImGuiKey_GamepadR2, false, 0);
    io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickLeft, false, 0);
    io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;
    projects().openFile(id, "controller.remote");
    h.ui.frames(3);

    // Fingers: one on the button, one on each joystick, all at once.
    const auto middle = [&](const remote::Widget& w, double fx = 0.5, double fy = 0.5) {
        ui::RemoteWidgetLook look;
        look.showing = true;
        look.values = editor.values();
        const remote::Box b = ui::remoteParts(w, look, editor.canvas().factor()).control;
        return editor.toScreen(ui::fromUpright(w, {b.x + b.w * fx, b.y + b.h * fy}));
    };
    ui::addTouch(1, ui::TouchPhase::Down, middle(push));
    ui::addTouch(2, ui::TouchPhase::Down, middle(stick));
    ui::addTouch(3, ui::TouchPhase::Down, middle(stick2));
    h.ui.frames(2);
    CHECK(value("go") == true);
    ui::addTouch(2, ui::TouchPhase::Move, middle(stick, 1.0, 0.5));
    ui::addTouch(3, ui::TouchPhase::Move, middle(stick2, 0.5, 0.0));
    h.ui.frames(2);
    CHECK(value("stick_x") == 100);
    CHECK(value("aim_y") == 100);
    CHECK(value("go") == true);
    ui::addTouch(1, ui::TouchPhase::Up, middle(push));
    ui::addTouch(2, ui::TouchPhase::Cancel, middle(stick, 1.0, 0.5));
    h.ui.frames(2);
    CHECK(value("go") == false);
    CHECK(value("stick_x") == 0);
    CHECK(value("aim_y") == 100);
    ui::addTouch(3, ui::TouchPhase::Up, middle(stick2, 0.5, 0.0));
    h.ui.frames(2);
    CHECK(value("aim_y") == 0);
    // Off the canvas (on a part): no control.
    const ImGuiWindow* properties = window("###remote-properties-");
    REQUIRE(properties);
    ui::addTouch(4, ui::TouchPhase::Down, {properties->Pos.x + 40, properties->Pos.y + 80});
    ui::addTouch(4, ui::TouchPhase::Up, {properties->Pos.x + 40, properties->Pos.y + 80});
    h.ui.frames(2);
    CHECK(value("go") == false);

    // None of it is in the file.
    settle();
    CHECK(onDisk("controller.remote") == remote::serializeLayout(start));
}

TEST_CASE_FIXTURE(Setup, "Live mode: a project from elsewhere asks once; input() reads the console; tracebacks open their place")
{
    REQUIRE(base::writeFile(folder / "main.py", "name = input('name? ')\nprint('hi', name)\ninput('go? ')\nraise ValueError('x')\n"));
    device::MockHub::Options options;
    options.chipId = "0000000000AA";
    auto hub = std::make_shared<device::MockHub>(std::move(options));
    h.world->plug("/dev/ttyACM0", hub);
    REQUIRE(h.waitFor([&] { return !h.devices.found().empty(); }));
    h.devices.connect(h.devices.found().front());
    REQUIRE(h.waitFor([&] { return h.devices.active() != nullptr; }));
    const std::string key = h.devices.active()->key();
    const int id = open();
    bench().change(id, [](project::Project& p) {
        p.settings["liveMode"] = true;
        return project::Outcome{};
    });
    h.ui.frames(2);

    // Opened from a folder, not made here: Run asks first; No runs nothing.
    h.main.commands().run("run.run");
    h.ui.frames(3);
    REQUIRE(h.main.dialogs().isOpen());
    h.ui.key(ImGuiKey_Escape);
    h.ui.frames(3);
    CHECK_FALSE(h.main.dialogs().isOpen());
    CHECK_FALSE(hub->session().has_value());
    if (base::findPrograms("python3", base::Environment::current()).empty() && base::findPrograms("python", base::Environment::current()).empty())
    {
        MESSAGE("no Python here: the rest is skipped");
        return;
    }
    h.main.commands().run("run.run");
    h.ui.frames(3);
    REQUIRE(h.main.dialogs().isOpen());
    h.ui.key(ImGuiKey_Enter);
    const auto consoleHas = [&](std::string_view text) {
        return std::ranges::any_of(h.devices.console().lines(), [&](const device::ConsoleLine& l) { return l.text.find(text) != std::string::npos; });
    };
    REQUIRE(h.waitFor([&] { return consoleHas("name? "); }));

    // The console's line goes to input().
    h.main.panels().show("console");
    h.ui.frames(3);
    const ImGuiWindow* console = ImGui::FindWindowByID(ImHashStr("###panel:console"));
    REQUIRE(console);
    h.ui.click({console->Pos.x + 200, console->Pos.y + console->Size.y - 14});
    h.ui.type("Ábel");
    h.ui.key(ImGuiKey_Enter);
    REQUIRE(h.waitFor([&] { return consoleHas("hi Ábel"); }));
    REQUIRE(h.waitFor([&] { return consoleHas("go? "); }));

    // The traceback's place opens main.py at its line.
    projects().openFile(id, "lib/blocks.py");
    h.ui.frames(3);
    h.devices.console().clear();
    h.ui.click({console->Pos.x + 200, console->Pos.y + console->Size.y - 14});
    h.ui.key(ImGuiKey_Enter);
    REQUIRE(h.waitFor([&] { return consoleHas("ValueError: x"); }));
    REQUIRE(h.waitFor([&] { return !hub->session().has_value(); }));
    const auto& lines = h.devices.console().lines();
    const auto at = std::ranges::find(lines, std::string("  File \"main.py\", line 4, in <module>"), &device::ConsoleLine::text);
    REQUIRE(at != lines.end());
    const float row = static_cast<float>(at - lines.begin()); // short lines: one row each
    h.ui.frames(3);
    const ImGuiWindow* log = nullptr;
    for (const ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
        if (w->Active && std::string_view(w->Name).contains("###panel:console") && std::string_view(w->Name).contains("/log_"))
            log = w;
    REQUIRE(log);
    REQUIRE(document()->path() == "lib/blocks.py");
    h.ui.click({log->Pos.x + 8 + 6 * 9, log->Pos.y + 4 + 19 * (row + 0.5f) - log->Scroll.y});
    h.ui.frames(3);
    CHECK(document()->path() == "main.py");

    // Asked once: the next run starts at once.
    h.main.commands().run("run.run");
    h.ui.frames(3);
    CHECK_FALSE(h.main.dialogs().isOpen());
    REQUIRE(h.waitFor([&] { return hub->session().has_value(); }));
    h.main.runner().stop(id);
    REQUIRE(h.waitFor([&] { return !hub->session().has_value(); }));
}

TEST_CASE_FIXTURE(Setup, "Create remote name adds a widget to the controller, and blocks offer the name")
{
    const int id = open();
    projects().openFile(id, "lib/blocks.py");
    h.ui.frames(4);
    CHECK(projects().codegenContext(id).remotes.empty());
    const auto pickKind = [&](int row) {
        projects().createRemoteName(id);
        h.ui.frames(4);
        REQUIRE(h.main.dialogs().isOpen());
        const ImGuiWindow* items = window("/items_");
        REQUIRE(items);
        // Eight kinds, one row each; the list keeps its scroll from the last time.
        const float rowHeight = items->ContentSize.y / 8;
        h.ui.click({items->Pos.x + 60, items->Pos.y + rowHeight * (static_cast<float>(row) + 0.5f) - items->Scroll.y});
        h.ui.frames(4);
    };
    // A button (the third kind) called honk: no layout yet, so controller.remote is made.
    pickKind(2);
    REQUIRE(h.main.dialogs().isOpen());
    h.ui.type("honk");
    h.ui.key(ImGuiKey_Enter);
    h.ui.frames(3);
    CHECK_FALSE(h.main.dialogs().isOpen());
    const project::OpenProject& project = *bench().find(id);
    const project::ProjectFile* layoutFile = project.project().file("controller.remote");
    REQUIRE(layoutFile);
    const remote::Layout layout = remote::parseLayout(layoutFile->content).value();
    REQUIRE(layout.widgets.size() == 1);
    CHECK(layout.widgets[0].kind() == "button");
    CHECK(layout.widgets[0].name() == "honk");
    const std::vector<blocks::RemoteSymbol> names = projects().codegenContext(id).remotes;
    REQUIRE(names.size() == 1);
    CHECK(names[0].name == "honk");
    CHECK(names[0].role == "control");

    // The same name again is refused; an LED goes into the same layout, below.
    pickKind(6);
    h.ui.type("honk");
    h.ui.key(ImGuiKey_Enter);
    h.ui.frames(3);
    CHECK(h.main.dialogs().isOpen());
    h.ui.key(ImGuiKey_Escape);
    h.ui.frames(2);
    CHECK_FALSE(h.main.dialogs().isOpen());
    CHECK(remote::parseLayout(bench().find(id)->project().file("controller.remote")->content).value().widgets.size() == 1);
    pickKind(6);
    h.ui.type("lamp");
    h.ui.key(ImGuiKey_Enter);
    h.ui.frames(3);
    CHECK_FALSE(h.main.dialogs().isOpen());
    const remote::Layout after = remote::parseLayout(bench().find(id)->project().file("controller.remote")->content).value();
    REQUIRE(after.widgets.size() == 2);
    CHECK(after.widgets[1].kind() == "led");
    CHECK(after.widgets[1].y() > after.widgets[0].y());
    CHECK(projects().codegenContext(id).remotes.size() == 2);
}

TEST_CASE_FIXTURE(Setup, "A remote layout from the web app stays as it is until edited; a broken one can be replaced")
{
    const std::string web = "{\n  \"format\": \"b2op-remote\",\n  \"version\": 1,\n  \"widgets\": [\n    {\n      \"name\": \"speed\",\n      \"id\": 0,\n"
                            "      \"kind\": \"slider\",\n      \"x\": -8,\n      \"y\": 0,\n      \"uid\": \"b\",\n      \"future\": [1, 2]\n    }\n  ]\n}\n";
    REQUIRE(base::writeFile(folder / "controller.remote", web));
    REQUIRE(base::writeFile(folder / "broken.remote", "{"));
    const int id = open();
    projects().openFile(id, "controller.remote");
    h.ui.frames(6);
    settle();
    CHECK(onDisk("controller.remote") == web);
    ui::RemoteEditor& editor = *const_cast<ui::FileDocument*>(this->document())->remoteEditor();
    REQUIRE(editor.layout());
    CHECK(editor.layout()->widgets[0].at("future") == base::Json::array({1, 2}));
    projects().openFile(id, "broken.remote");
    h.ui.frames(4);
    ui::RemoteEditor& broken = *const_cast<ui::FileDocument*>(this->document())->remoteEditor();
    CHECK_FALSE(broken.layout());
    CHECK_FALSE(broken.error().empty());
}

TEST_CASE_FIXTURE(Setup, "Ctrl+Z acts on the view with the focus, and goes through typing and switches in order")
{
    const int id = open();
    const auto file = [&] { return bench().find(id)->project().file("main.py"); };
    const auto mode = [&] { return bench().find(id)->project().mode(*file()); };
    const std::string before = file()->content;
    clickEditor();
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_End);
    h.ui.type("x = 3");
    h.ui.frames(2);
    const std::string typed = file()->content;
    REQUIRE(typed == before + "x = 3");

    // With the focus elsewhere the text stays.
    const ImGuiWindow* devices = window("###panel:console");
    REQUIRE(devices);
    h.ui.click({devices->Pos.x + devices->Size.x / 2, devices->Pos.y + devices->Size.y - 10});
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    h.ui.frames(2);
    CHECK(file()->content == typed);
    CHECK_FALSE(h.main.commands().find("edit.undo")->isEnabled());

    projects().switchFileMode(id, "main.py");
    REQUIRE(h.waitFor([&] { return !projects().switchingMode() && mode() == project::FileMode::Blocks; }));
    h.ui.frames(3);
    REQUIRE(document()->blockCanvas());
    ui::BlockCanvas& canvas = *document()->blockCanvas();
    const ImGuiWindow* editor = window("###doc:" + document()->id());
    REQUIRE(editor);
    h.ui.click({editor->Pos.x + editor->Size.x * 0.6f, editor->Pos.y + editor->Size.y * 0.6f});
    // An edit of the blocks, the switch, the typing: one after the other, and all again.
    blocks::Block* top = canvas.workspace()->topBlocks().front();
    const std::string topId = top->id();
    canvas.select(top);
    canvas.deleteSelected();
    h.ui.frames(3);
    const std::string edited = file()->content;
    CHECK_FALSE(canvas.workspace()->blockById(topId));
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    h.ui.frames(3);
    CHECK(mode() == project::FileMode::Blocks);
    CHECK(canvas.workspace()->blockById(topId));
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    h.ui.frames(3);
    CHECK(mode() == project::FileMode::Python);
    CHECK(file()->content == typed);
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    h.ui.frames(3);
    CHECK(file()->content == before);
    for (int i = 0; i < 3; ++i)
    {
        h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Y);
        h.ui.frames(3);
    }
    CHECK(mode() == project::FileMode::Blocks);
    CHECK(file()->content == edited);
    CHECK_FALSE(h.main.undoStore().canRedo());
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
        CHECK(buttons == 5); // upload, stop, reload, live, run
        CHECK(gaps == 1); // apart from the tabs
    };
    const int id = open();
    h.ui.frames(3);
    check();
    // The Live switch (left of Run) turns live mode on for the project, and off again.
    const auto liveSwitch = [&]() -> ImVec2 {
        const ImGuiWindow* editor = window("###doc:" + document()->id());
        const ImGuiTabBar& bar = *editor->DockNode->TabBar;
        std::vector<const ImGuiTabItem*> trailing;
        for (const ImGuiTabItem& tab : bar.Tabs)
            if ((tab.Flags & ImGuiTabItemFlags_Trailing) && !(tab.Flags & ImGuiTabItemFlags_Invisible))
                trailing.push_back(&tab);
        std::ranges::sort(trailing, {}, &ImGuiTabItem::Offset);
        const ImGuiTabItem& tab = *trailing.at(3);
        return {bar.BarRect.Min.x + tab.Offset + tab.Width / 2, (bar.BarRect.Min.y + bar.BarRect.Max.y) / 2};
    };
    CHECK_FALSE(bench().find(id)->project().liveMode());
    h.ui.click(liveSwitch());
    h.ui.frames(2);
    CHECK(bench().find(id)->project().liveMode());
    h.ui.click(liveSwitch());
    h.ui.frames(2);
    CHECK_FALSE(bench().find(id)->project().liveMode());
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
    bench().setContent(id, "main.py", "unsaved");
    h.main.requestQuit();
    CHECK(h.hasQuit);
    CHECK(onDisk("main.py") == "unsaved");
#ifndef _WIN32
    h.hasQuit = false;
    bench().setContent(id, "main.py", "again");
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

#ifndef _WIN32 // not into the user's recycle bin
TEST_CASE_FIXTURE(Setup, "Explorer: Delete goes to the trash and Ctrl+Z brings it back; Shift+Delete asks")
{
    const int id = open();
    h.main.panels().show("explorer");
    h.ui.frames(3);
    const auto has = [&](const std::string& path) { return bench().find(id)->project().file(path) != nullptr; };
    // Rows: the project, lib, lib/blocks.py, main.py.
    const auto clickRow = [&](int index) {
        const ImGuiWindow* tree = window("/tree_");
        REQUIRE(tree);
        const float height = ImGui::GetTextLineHeight() + ui::px(5);
        h.ui.click({tree->Pos.x + ui::px(80), tree->Pos.y + ui::px(3) + (static_cast<float>(index) + 0.5f) * height});
        h.ui.frames(3);
    };
    clickRow(2);
    REQUIRE(document());
    CHECK(document()->path() == "lib/blocks.py"); // shown, but the keyboard stays in the Explorer
    CHECK(h.main.undoStore().focused() == bench().fileActions());
    clickRow(3);
    CHECK(document()->path() == "main.py");
    CHECK(h.main.undoStore().focused() == bench().fileActions());

    h.ui.key(ImGuiKey_Delete);
    h.ui.frames(3);
    CHECK_FALSE(h.main.dialogs().isOpen());
    CHECK_FALSE(has("main.py"));
    CHECK_FALSE(fs::exists(folder / "main.py"));
    CHECK(document()->path() == "lib/blocks.py"); // the next tab, without taking the focus
    CHECK(h.main.undoStore().focused() == bench().fileActions());
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    h.ui.frames(3);
    CHECK(has("main.py"));
    CHECK(onDisk("main.py") == "print(1)\r\nprint(2)\r\n");

    // In an editor the same keys act on its text only.
    projects().openFile(id, "main.py");
    h.ui.frames(3);
    clickEditor();
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_End);
    h.ui.type("x");
    h.ui.frames(2);
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    h.ui.frames(3);
    CHECK(has("main.py"));
    CHECK(document()->editor()->text() == "print(1)\nprint(2)\n");

    clickRow(3);
    h.ui.key(ImGuiMod_Shift | ImGuiKey_Delete);
    h.ui.frames(3);
    REQUIRE(h.main.dialogs().isOpen());
    CHECK(has("main.py"));
    h.ui.key(ImGuiKey_Escape);
    h.ui.frames(3);
    CHECK(has("main.py"));

    // Renaming takes its open editor along, also back.
    projects().renameEntry(id, "main.py", "app.py", false);
    h.ui.frames(2);
    CHECK(document()->path() == "app.py");
    REQUIRE(bench().fileActions()->undo());
    h.ui.frames(2);
    CHECK(document()->path() == "main.py");
}

TEST_CASE_FIXTURE(Setup, "A project in the list: deleted without a question, and brought back")
{
    open();
    h.main.panels().show("projects");
    h.ui.frames(3);
    projects().deleteProject(folder, false);
    h.ui.frames(3);
    CHECK_FALSE(h.main.dialogs().isOpen());
    CHECK_FALSE(fs::exists(folder));
    CHECK(h.main.editors().count() == 0);
    CHECK(h.main.undoStore().focused() == bench().projectActions());
    h.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    h.ui.frames(2);
    CHECK(onDisk("main.py") == "print(1)\r\nprint(2)\r\n");
    projects().deleteProject(folder, true);
    h.ui.frames(2);
    CHECK(h.main.dialogs().isOpen());
    CHECK(fs::exists(folder));
}
#endif
