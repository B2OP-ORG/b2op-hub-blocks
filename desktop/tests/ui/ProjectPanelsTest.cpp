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
#include "projects/scene/ImageEditor.h"
#include "projects/scene/SceneEditor.h"
#include "imaging/Imaging.h"
#include "ui/Look.h"
#include "projects/scene/SceneView.h"
#include "scene/Codegen.h"
#include "settings/Schema.h"
#include "ui/Textures.h"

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
