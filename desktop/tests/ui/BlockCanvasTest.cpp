// The block canvas drawn by the software renderer: pictures of typical blocks in both themes
// at three zoom levels (tests/data/pictures/blocks-*.qoi).

#include "UiHarness.h"
#include "blocks/BlockCanvas.h"
#include "blocks/BlockPainter.h"
#include "blocks/Actions.h"
#include "blocks/Serialize.h"

#include "base/Files.h"
#include "base/Json.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>

using namespace b2op;

namespace
{

std::string sampleJson(const char* name)
{
    const base::Json sample = base::readJsonFile(std::filesystem::path(B2OP_SOURCE_DIR) / "data" / "generated" / "blocks" / "samples" /
                                                 (std::string(name) + ".json"))
                                  .value();
    return sample["saved"].dump();
}

void canvasWindow(ui::BlockCanvas& canvas, bool dark)
{
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("blocks", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
    canvas.draw(dark);
    ImGui::End();
}

} // namespace

TEST_CASE("block canvas: pictures of the program sample")
{
    for (const bool dark : {false, true})
    {
        test::UiHarness ui({900, 640}, 1, dark);
        ui::BlockCanvas canvas;
        canvas.show(sampleJson("program"));
        REQUIRE(canvas.error().empty());
        ui.content = [&] { canvasWindow(canvas, dark); };
        for (const float zoom : {0.5f, 0.9f, 1.5f})
        {
            CAPTURE(zoom);
            canvas.setZoom(zoom);
            const std::string name = std::string("blocks-") + (dark ? "dark-" : "light-") + std::to_string(std::lround(zoom * 100));
            const std::string problem = test::checkPicture(name, ui.picture(), 3, 200);
            CHECK_MESSAGE(problem.empty(), problem);
        }
    }
}

TEST_CASE("block canvas: every block type, comments, collapsed and disabled blocks")
{
    for (const auto& [sample, picture] : {std::pair{"allTypes", "blocks-all-types"}, std::pair{"comments", "blocks-comments"}})
    {
        CAPTURE(sample);
        test::UiHarness ui({1600, 1000}, 1, false);
        ui::BlockCanvas canvas;
        canvas.show(sampleJson(sample));
        REQUIRE(canvas.error().empty());
        ui.content = [&] { canvasWindow(canvas, false); };
        const std::string problem = test::checkPicture(picture, ui.picture(), 3, 400);
        CHECK_MESSAGE(problem.empty(), problem);
    }
}

TEST_CASE("block painter: arcs and curves are flattened as SVG draws them")
{
    using Op = blocks::PathCommand::Op;
    // From (0, 4) a quarter circle to (4, 0), clockwise around (4, 4): Blockly's top-left corner.
    const blocks::Path corner = {{Op::MoveBy, 0, 4}, {Op::ArcBy, 4, 4, -4, 0, 0, 0, 1}, {Op::HBy, 10}, {Op::VBy, 10}, {Op::Close}};
    const auto polygons = ui::flattenPath(corner, 0.05f);
    REQUIRE(polygons.size() == 1);
    // The arc's points lie on the circle around (4, 4), in its top left quarter, and the pieces
    // between them stay within the tolerance.
    std::vector<ImVec2> arc;
    for (const ImVec2& p : polygons[0])
    {
        if (p.x > 4.01f || p.y > 4.01f)
            continue;
        CHECK(std::hypot(p.x - 4, p.y - 4) == doctest::Approx(4).epsilon(0.01));
        arc.push_back(p);
    }
    CHECK(arc.size() > 4);
    for (std::size_t i = 0; i + 1 < arc.size(); ++i)
    {
        const ImVec2 middle{(arc[i].x + arc[i + 1].x) / 2, (arc[i].y + arc[i + 1].y) / 2};
        CHECK(4 - std::hypot(middle.x - 4, middle.y - 4) <= 0.05f);
    }
    // A coarser tolerance needs fewer points.
    CHECK(ui::flattenPath(corner, 0.5f)[0].size() < polygons[0].size());
    // A curve (Blockly's notch) too.
    const blocks::Path notch = {{Op::MoveBy, 0, 0}, {Op::CurveBy, 3, 0, 3, 4, 6, 4}, {Op::VBy, 10}, {Op::HBy, -6}, {Op::Close}};
    const auto fine = ui::flattenPath(notch, 0.05f);
    const auto coarse = ui::flattenPath(notch, 0.5f);
    CHECK(coarse[0].size() < fine[0].size());
    for (const ImVec2& p : fine[0])
        CHECK(p.y <= 14.01f);
    // A concave shape (a C) triangulates into triangles that cover it exactly.
    const std::vector<ImVec2> c = {{0, 0}, {10, 0}, {10, 2}, {2, 2}, {2, 8}, {10, 8}, {10, 10}, {0, 10}};
    const std::vector<unsigned> triangles = ui::triangulate(c);
    REQUIRE(triangles.size() == 18);
    float area = 0;
    for (std::size_t i = 0; i < triangles.size(); i += 3)
    {
        const ImVec2 a = c[triangles[i]], b = c[triangles[i + 1]], d = c[triangles[i + 2]];
        area += std::abs((b.x - a.x) * (d.y - a.y) - (b.y - a.y) * (d.x - a.x)) / 2;
    }
    CHECK(area == doctest::Approx(10 * 10 - 8 * 6));
}

namespace
{

/// The canvas with the program sample, ready for the mouse.
struct Editing
{
    test::UiHarness ui{{1200, 800}, 1, false};
    ui::BlockCanvas canvas;
    Editing()
    {
        canvas.show(sampleJson("program"));
        canvas.setZoom(1);
        ui.content = [&] { canvasWindow(canvas, false); };
        ui.frames(6);
    }
    blocks::Block& block(const char* id) const { return *canvas.workspace()->blockById(id); }
    ImVec2 at(const char* id, double dx = 10, double dy = 10) const { return *canvas.screenOf(id, {dx, dy}); }
    std::string saved() const { return blocks::saveWorkspace(*canvas.workspace()).dump(); }
};

} // namespace

TEST_CASE("block editor: dragging a block out of a stack and back with undo")
{
    Editing e;
    const std::string start = e.saved();
    // "wait 0.5 seconds" below the motor block, by its left edge (not a field).
    REQUIRE(e.block("b14").parent() == &e.block("b12"));
    e.ui.drag(e.at("b14", 4, 20), {900, 600});
    CHECK(e.block("b14").parent() == nullptr);
    CHECK(e.canvas.selected() == &e.block("b14"));
    CHECK(e.saved() != start);
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(e.saved() == start);
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Y);
    CHECK(e.block("b14").parent() == nullptr);
}

TEST_CASE("block editor: a dropped block snaps to the nearest connection")
{
    Editing e;
    // Take "wait 0.5 seconds" away, then drop it with its top a few pixels off the bottom of
    // the last block in "count with".
    e.ui.drag(e.at("b14", 4, 20), {900, 600});
    REQUIRE(e.block("b14").parent() == nullptr);
    const ImVec2 grab = e.at("b14", 4, 20);
    const ImVec2 previous = *e.canvas.connectionScreen("b14", "previous");
    const ImVec2 next = *e.canvas.connectionScreen("b39", "next");
    e.ui.drag(grab, {next.x + grab.x - previous.x + 6, next.y + grab.y - previous.y + 9});
    CHECK(e.block("b14").parent() == &e.block("b39"));
    // A value block into an input: the random number into "red".
    const ImVec2 output = *e.canvas.connectionScreen("b36", "output");
    const ImVec2 red = *e.canvas.connectionScreen("b32", "R");
    const ImVec2 take = e.at("b36", 30, 10);
    e.ui.drag(take, {red.x + take.x - output.x - 5, red.y + take.y - output.y + 4});
    CHECK(e.block("b36").parent() == &e.block("b32"));
    CHECK(e.block("b32").input("R")->connection()->target() == &e.block("b36"));
    // The shadow of "blue" came back when the block left it.
    CHECK(e.block("b32").input("B")->connection()->target()->isShadow());
    // Both drops undo one by one.
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(e.block("b32").input("B")->connection()->target() == &e.block("b36"));
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(e.block("b14").parent() == nullptr);
}

TEST_CASE("block editor: delete key, trash and restoring from the trash")
{
    Editing e;
    e.ui.click(e.at("b39", 4, 20));
    REQUIRE(e.canvas.selected() == &e.block("b39"));
    e.ui.key(ImGuiKey_Delete);
    CHECK(e.canvas.workspace()->blockById("b39") == nullptr);
    REQUIRE(e.canvas.trash().size() == 1);
    CHECK(e.canvas.trash().front()["type"] == "hub_wait");
    // Dragging a block onto the trash can deletes it too.
    e.ui.drag(e.at("b14", 4, 20), e.canvas.trashCentre());
    CHECK(e.canvas.workspace()->blockById("b14") == nullptr);
    CHECK(e.canvas.trash().size() == 2);
    // Its list: dragging a block out of it makes a new one.
    e.ui.click(e.canvas.trashCentre());
    REQUIRE(e.canvas.isTrashOpen());
    const std::size_t before = e.canvas.workspace()->topBlocks().size();
    // The newest one is first: the "wait" block at the top of the list, near its left edge.
    e.ui.drag(e.canvas.flyoutBlock(0, 4, 20), {300, 500});
    CHECK(e.canvas.workspace()->topBlocks().size() == before + 1);
    // Undo three times: the new block goes, then both deleted ones come back.
    for (int i = 0; i < 3; ++i)
        e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(e.canvas.workspace()->blockById("b39"));
    CHECK(e.canvas.workspace()->blockById("b14"));
}

TEST_CASE("block editor: plus and minus buttons change the shape")
{
    Editing e;
    blocks::Block& join = e.block("b20");
    REQUIRE(join.state()["itemCount"] == 3);
    const auto plus = e.canvas.fieldRect("b20", "PLUS");
    REQUIRE(plus);
    e.ui.click(plus->GetCenter());
    CHECK(join.state()["itemCount"] == 4);
    const auto minus = e.canvas.fieldRect("b20", "MINUS");
    REQUIRE(minus);
    e.ui.click(minus->GetCenter());
    e.ui.click(minus->GetCenter());
    CHECK(join.state()["itemCount"] == 2);
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(join.state()["itemCount"] == 3);
}

TEST_CASE("block editor: picture of a drag with the insertion marker")
{
    Editing e;
    e.ui.drag(e.at("b14", 4, 20), {900, 600});
    const ImVec2 grab = e.at("b14", 4, 20);
    const ImVec2 previous = *e.canvas.connectionScreen("b14", "previous");
    const ImVec2 next = *e.canvas.connectionScreen("b32", "next");
    e.ui.moveMouse(grab);
    e.ui.press();
    for (int i = 1; i <= 8; ++i)
        e.ui.moveMouse({grab.x + (next.x + grab.x - previous.x + 10 - grab.x) * i / 8, grab.y + (next.y + grab.y - previous.y + 12 - grab.y) * i / 8});
    const std::string problem = test::checkPicture("blocks-dragging", e.ui.picture(), 3, 300);
    CHECK_MESSAGE(problem.empty(), problem);
    e.ui.release();
    // Dropped between "set hub LED" and "wait 0.2 seconds".
    CHECK(e.block("b14").parent() == &e.block("b32"));
    CHECK(e.block("b39").parent() == &e.block("b14"));
}

TEST_CASE("block editor: typing into fields, Enter, Escape and Tab")
{
    Editing e;
    // "n = " in the text join: a new text, one undo step.
    e.ui.click(e.canvas.fieldRect("b21", "TEXT")->GetCenter());
    REQUIRE(e.canvas.editedField() == "b21.TEXT");
    e.ui.type("total: ");
    e.ui.key(ImGuiKey_Enter);
    CHECK(e.canvas.editedField().empty());
    CHECK(e.block("b21").fieldValue("TEXT") == "total: ");
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(e.block("b21").fieldValue("TEXT") == "n = ");
    // Escape keeps what the field had.
    e.ui.click(e.canvas.fieldRect("b11", "NUM")->GetCenter());
    REQUIRE(e.canvas.editedField() == "b11.NUM");
    e.ui.type("42");
    e.ui.key(ImGuiKey_Escape);
    CHECK(e.canvas.editedField().empty());
    CHECK(e.block("b11").fieldValue("NUM") == "10");
    // Not a number: refused, nothing to undo.
    const std::uint64_t revision = e.canvas.history().revision();
    e.ui.click(e.canvas.fieldRect("b11", "NUM")->GetCenter());
    e.ui.type("abc");
    e.ui.key(ImGuiKey_Enter);
    CHECK(e.block("b11").fieldValue("NUM") == "10");
    CHECK(e.canvas.history().revision() == revision);
    // Tab: red, then green of "set LED".
    e.ui.click(e.canvas.fieldRect("b33", "NUM")->GetCenter());
    e.ui.type("7");
    e.ui.key(ImGuiKey_Tab);
    CHECK(e.block("b33").fieldValue("NUM") == "7");
    REQUIRE(e.canvas.editedField() == "b34.NUM");
    e.ui.type("9");
    e.ui.key(ImGuiKey_Enter);
    CHECK(e.block("b34").fieldValue("NUM") == "9");
    // Clicking on the canvas confirms too.
    e.ui.click(e.canvas.fieldRect("b40", "NUM")->GetCenter());
    e.ui.type("1.5");
    e.ui.click({1000, 700});
    CHECK(e.canvas.editedField().empty());
    CHECK(e.block("b40").fieldValue("NUM") == "1.5");
}

TEST_CASE("block editor: dropdowns and the variable menu")
{
    Editing e;
    // "=", "≠", "<", "≤", ">", "≥": choose "<".
    e.ui.click(e.canvas.fieldRect("b9", "OP")->GetCenter());
    REQUIRE(e.canvas.isMenuOpen());
    REQUIRE(e.canvas.menuOptions().size() == 6);
    e.ui.click(e.canvas.menuOptions()[2].GetCenter());
    CHECK_FALSE(e.canvas.isMenuOpen());
    CHECK(e.block("b9").fieldValue("OP") == "LT");
    // Escape closes the menu without a change.
    e.ui.click(e.canvas.fieldRect("b9", "OP")->GetCenter());
    REQUIRE(e.canvas.isMenuOpen());
    e.ui.key(ImGuiKey_Escape);
    CHECK_FALSE(e.canvas.isMenuOpen());
    CHECK(e.block("b9").fieldValue("OP") == "LT");

    // Variables by name (Blockly's variables_get offers every type), then rename and delete.
    e.ui.click(e.canvas.fieldRect("b10", "VAR")->GetCenter());
    REQUIRE(e.canvas.isMenuOpen());
    const std::vector<ImRect> options = e.canvas.menuOptions();
    REQUIRE(options.size() == 8 + 2);
    // count, i, item, j, leds, strip, x, y
    e.ui.click(options[6].GetCenter());
    CHECK(e.block("b10").fieldValue("VAR") == "v-x");
    // Rename "x" to "speed"; a name in use is refused.
    e.ui.click(e.canvas.fieldRect("b10", "VAR")->GetCenter());
    e.ui.click(e.canvas.menuOptions()[8].GetCenter());
    REQUIRE(e.canvas.isPromptOpen());
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_A);
    e.ui.type("count");
    e.ui.key(ImGuiKey_Enter);
    CHECK(e.canvas.isPromptOpen());
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_A);
    e.ui.type("speed");
    e.ui.key(ImGuiKey_Enter);
    CHECK_FALSE(e.canvas.isPromptOpen());
    CHECK(e.canvas.workspace()->variables().byId("v-x")->name == "speed");
    // Deleting "count", used three times, asks first; undo brings blocks and variable back.
    const std::string before = e.saved();
    e.ui.click(e.canvas.fieldRect("b22", "VAR")->GetCenter());
    // No room below the field: the menu opens above it.
    REQUIRE(e.canvas.menuOptions().back().Max.y < e.canvas.fieldRect("b22", "VAR")->Min.y);
    e.ui.click(e.canvas.menuOptions().back().GetCenter());
    REQUIRE(e.canvas.isPromptOpen());
    e.ui.key(ImGuiKey_Escape);
    CHECK_FALSE(e.canvas.isPromptOpen());
    CHECK(e.canvas.workspace()->variables().byId("v-count"));
    e.ui.click(e.canvas.fieldRect("b22", "VAR")->GetCenter());
    e.ui.click(e.canvas.menuOptions().back().GetCenter());
    REQUIRE(e.canvas.isPromptOpen());
    e.ui.key(ImGuiKey_Enter);
    CHECK_FALSE(e.canvas.isPromptOpen());
    CHECK_FALSE(e.canvas.workspace()->variables().byId("v-count"));
    CHECK_FALSE(e.canvas.workspace()->blockById("b22"));
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(e.saved() == before);
    // "speed" is a parameter of "blink": Blockly refuses to delete it, with a message.
    e.ui.click(e.canvas.fieldRect("b30", "VAR")->GetCenter());
    e.ui.click(e.canvas.menuOptions().back().GetCenter());
    REQUIRE(e.canvas.isPromptOpen());
    e.ui.key(ImGuiKey_Enter);
    CHECK_FALSE(e.canvas.isPromptOpen());
    CHECK(e.canvas.workspace()->variables().byId("v-x"));
    CHECK(e.saved() == before);
}

TEST_CASE("block editor: comment bubbles and comments on the workspace")
{
    test::UiHarness ui({1200, 800}, 1, false);
    ui::BlockCanvas canvas;
    canvas.show(sampleJson("comments"));
    canvas.setZoom(1);
    ui.content = [&] { canvasWindow(canvas, false); };
    ui.frames(6);
    const auto saved = [&] { return blocks::saveWorkspace(*canvas.workspace()).dump(); };
    blocks::Block& wait = *canvas.workspace()->blockById("b1");
    // The open bubble of "wait" placed itself where it can be seen.
    const auto bubble = canvas.commentRect("b1");
    REQUIRE(bubble);
    CHECK(bubble->Min.y >= 0);
    CHECK(bubble->Min.x >= 0);
    CHECK_FALSE(wait.comment()->position);
    // The icon closes and opens it.
    const ImVec2 icon = *canvas.iconScreen("b1", blocks::IconBox::Kind::Comment);
    ui.click(icon);
    CHECK_FALSE(wait.comment()->pinned);
    CHECK_FALSE(canvas.commentRect("b1"));
    ui.click(icon);
    CHECK(wait.comment()->pinned);
    REQUIRE(canvas.commentRect("b1"));

    // Typing into it changes the comment once the text field is left.
    const ImRect box = *canvas.commentRect("b1");
    ui.click({box.Min.x + 20, box.Max.y - 20});
    ui.key(ImGuiMod_Ctrl | ImGuiKey_End);
    ui.type("!");
    ui.click({900, 700});
    CHECK(wait.comment()->text == "Wait a bit\nthen go on!");

    // Dragged by its bar: it keeps its place from then on, and moves with its block.
    const ImRect moved = *canvas.commentRect("b1");
    ui.drag({moved.Min.x + 20, moved.Min.y + 6}, {moved.Min.x + 120, moved.Min.y + 206});
    REQUIRE(wait.comment()->position);
    const blocks::Point place = *wait.comment()->position;
    const ImVec2 grab = *canvas.screenOf("b1", {60, 20});
    ui.drag(grab, {grab.x + 300, grab.y + 50});
    ui.frames(2);
    REQUIRE(wait.comment()->position);
    CHECK(wait.comment()->position->x == doctest::Approx(place.x + 300));
    CHECK(wait.comment()->position->y == doctest::Approx(place.y + 50));
    // Undo: the block, the bubble's place, the text.
    ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    ui.frames(2);
    CHECK(wait.comment()->position->x == doctest::Approx(place.x));
    ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK_FALSE(wait.comment()->position);
    ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(wait.comment()->text == "Wait a bit\nthen go on");

    // The note on the workspace: its text, its trash button.
    const std::string before = saved();
    const auto note = canvas.commentRect("c1");
    REQUIRE(note);
    ui.click({note->Min.x + 30, note->Min.y + 40});
    ui.key(ImGuiMod_Ctrl | ImGuiKey_End);
    ui.type(" too");
    ui.click({900, 700});
    REQUIRE(canvas.workspace()->comments().size() == 1);
    CHECK(canvas.workspace()->comments()[0].text == "A note on the workspace too");
    ui.click({note->Max.x - 8, note->Min.y + 8});
    CHECK(canvas.workspace()->comments().empty());
    ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(saved() == before);
}

TEST_CASE("block editor: blocks out of place are disabled with a warning")
{
    test::UiHarness ui({1200, 800}, 1, false);
    ui::BlockCanvas canvas;
    canvas.show(R"({"blocks":{"languageVersion":0,"blocks":[
        {"type":"controls_repeat_ext","id":"loop","x":20,"y":20,
         "inputs":{"TIMES":{"shadow":{"type":"math_number","id":"n","fields":{"NUM":3}}},
                   "DO":{"block":{"type":"controls_flow_statements","id":"brk","fields":{"FLOW":"BREAK"}}}}}]}})");
    canvas.setZoom(1);
    ui.content = [&] { canvasWindow(canvas, false); };
    ui.frames(6);
    blocks::Block& brk = *canvas.workspace()->blockById("brk");
    CHECK(brk.warning().empty());
    CHECK(brk.isEnabled());
    // Out of the loop: disabled, with a warning icon that opens the warning.
    const ImVec2 grab = *canvas.screenOf("brk", {4, 20});
    ui.drag(grab, {grab.x + 50, grab.y + 300});
    CHECK_FALSE(brk.isEnabled());
    CHECK_FALSE(brk.warning().empty());
    const auto icon = canvas.iconScreen("brk", blocks::IconBox::Kind::Warning);
    REQUIRE(icon);
    ui.click(*icon);
    CHECK(canvas.isWarningOpen("brk"));
    const std::string problem = test::checkPicture("blocks-warning", ui.picture(), 3, 300);
    CHECK_MESSAGE(problem.empty(), problem);
    ui.click(*icon);
    CHECK_FALSE(canvas.isWarningOpen("brk"));
    // Back into the loop: enabled again.
    ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    ui.frames(2);
    CHECK(brk.isEnabled());
    CHECK(brk.warning().empty());
}

TEST_CASE("block editor: scrolling with the background, the wheel and the touchpad")
{
    Editing e;
    const ImVec2 start = e.at("b1");
    // Dragging the empty background moves the blocks along.
    e.ui.drag({800, 500}, {700, 420});
    const ImVec2 dragged = e.at("b1");
    CHECK(dragged.x == doctest::Approx(start.x - 100));
    CHECK(dragged.y == doctest::Approx(start.y - 80));
    // With the setting "scroll", a mouse wheel scrolls up and down; with Shift sideways.
    e.canvas.setWheelZooms(false);
    e.ui.moveMouse({800, 500});
    e.ui.wheel(-1);
    const ImVec2 wheeled = e.at("b1");
    CHECK(wheeled.y < dragged.y);
    CHECK(wheeled.x == doctest::Approx(dragged.x));
    e.ui.frames(30);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    e.ui.wheel(-1);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    e.ui.frames(2);
    CHECK(e.at("b1").x < wheeled.x);
    CHECK(e.at("b1").y == doctest::Approx(wheeled.y));
    // Ctrl with the wheel zooms.
    const float width = e.canvas.fieldRect("b21", "TEXT")->GetWidth();
    e.ui.frames(30);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    e.ui.wheel(1);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    e.ui.frames(2);
    CHECK(e.canvas.fieldRect("b21", "TEXT")->GetWidth() > width);
}

TEST_CASE("block editor: the mouse wheel zooms by default")
{
    Editing e;
    e.ui.moveMouse({800, 500});
    e.ui.frames(2);
    const float width = e.canvas.fieldRect("b21", "TEXT")->GetWidth();
    const float zoom = e.canvas.zoom();
    // Around the mouse: the point under it stays.
    const ImVec2 before = e.at("b1");
    e.ui.wheel(1);
    e.ui.frames(2);
    CHECK(e.canvas.zoom() > zoom);
    CHECK(e.canvas.fieldRect("b21", "TEXT")->GetWidth() > width);
    const float ratio = e.canvas.zoom() / zoom;
    CHECK(e.at("b1").x == doctest::Approx(800 + (before.x - 800) * ratio).epsilon(0.01));
    CHECK(e.at("b1").y == doctest::Approx(500 + (before.y - 500) * ratio).epsilon(0.01));
    e.ui.frames(30);
    e.ui.wheel(-1);
    e.ui.frames(2);
    CHECK(e.canvas.zoom() == doctest::Approx(zoom));
    // Shift with the wheel scrolls sideways, without zooming.
    const ImVec2 at = e.at("b1");
    e.ui.frames(30);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    e.ui.wheel(-1);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    e.ui.frames(2);
    CHECK(e.canvas.zoom() == doctest::Approx(zoom));
    CHECK(e.at("b1").x < at.x);
    CHECK(e.at("b1").y == doctest::Approx(at.y));
    // A touchpad still scrolls.
    e.ui.frames(30);
    e.ui.wheel(-0.25f);
    e.ui.frames(2);
    CHECK(e.canvas.zoom() == doctest::Approx(zoom));
    CHECK(e.at("b1").y < at.y);
}

TEST_CASE("block editor: blocks stay put when the area around them changes")
{
    test::UiHarness ui({1200, 800}, 1, false);
    ui::BlockCanvas canvas;
    canvas.show(R"({"blocks":{"languageVersion":0,"blocks":[
        {"type":"hub_quit","id":"a","x":0,"y":0},{"type":"hub_quit","id":"b","x":300,"y":300}]}})");
    canvas.setZoom(1);
    ui.content = [&] { canvasWindow(canvas, false); };
    ui.frames(6);
    // "a" decides the top left; moved right and down, the area shrinks, "b" stays.
    const ImVec2 b = *canvas.screenOf("b");
    const ImVec2 grab = *canvas.screenOf("a", {4, 20});
    ui.drag(grab, {grab.x + 600, grab.y + 400});
    ui.frames(4);
    CHECK(canvas.screenOf("b")->x == doctest::Approx(b.x));
    CHECK(canvas.screenOf("b")->y == doctest::Approx(b.y));
    // And back: it grows again.
    ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    ui.frames(4);
    CHECK(canvas.screenOf("b")->x == doctest::Approx(b.x));
    CHECK(canvas.screenOf("b")->y == doctest::Approx(b.y));
    CHECK(canvas.screenOf("a")->x == doctest::Approx(grab.x - 4));
}

namespace
{

std::size_t firstBlock(const ui::BlockCanvas& canvas, std::string_view type)
{
    const auto& items = canvas.toolboxItems();
    for (std::size_t i = 0; i < items.size(); ++i)
        if (items[i].kind == blocks::FlyoutItem::Kind::Block && items[i].block.value("type", "") == type)
            return i;
    FAIL("no " << type << " in the flyout");
    return 0;
}

/// Clicks a category's chip, scrolling the column to it first.
void clickChip(test::UiHarness& ui, const ui::BlockCanvas& canvas, std::string_view id)
{
    REQUIRE(canvas.chipRect(id));
    for (int i = 0; i < 20 && canvas.chipRect(id)->Max.y > ImGui::GetIO().DisplaySize.y - 4; ++i)
    {
        ui.moveMouse({canvas.searchRect().GetCenter().x, ImGui::GetIO().DisplaySize.y / 2});
        ui.wheel(-1);
    }
    ui.click(canvas.chipRect(id)->GetCenter());
}

std::size_t countOf(const blocks::Workspace& ws, std::string_view type)
{
    std::size_t n = 0;
    for (blocks::Block* top : ws.topBlocks())
        top->forEachDescendant([&](blocks::Block& b) { n += b.type() == type; });
    return n;
}

} // namespace

TEST_CASE("block editor: blocks out of the toolbox, and back into it")
{
    Editing e;
    blocks::Workspace& ws = *e.canvas.workspace();
    const auto motor = e.canvas.chipRect("motor");
    REQUIRE(motor);
    e.ui.click(motor->GetCenter());
    REQUIRE(e.canvas.openCategory() == "motor");
    // Clicking the chip again closes it.
    e.ui.click(motor->GetCenter());
    CHECK(e.canvas.openCategory().empty());
    e.ui.click(motor->GetCenter());
    const std::size_t stop = firstBlock(e.canvas, "motor_stop");
    e.ui.drag(e.canvas.toolboxItem(stop, 4, 20), {800, 600});
    CHECK(countOf(ws, "motor_stop") == 1);
    // The flyout closes when a block leaves it.
    CHECK(e.canvas.openCategory().empty());
    // A block with a value input gets its shadow from the toolbox.
    clickChip(e.ui, e.canvas, "control");
    const std::size_t repeat = firstBlock(e.canvas, "controls_repeat_ext");
    e.ui.drag(e.canvas.toolboxItem(repeat, 4, 20), {800, 300});
    blocks::Block* made = nullptr;
    for (blocks::Block* top : ws.topBlocks())
        if (top->type() == "controls_repeat_ext")
            made = top;
    REQUIRE(made);
    CHECK(made->input("TIMES")->connection()->target()->isShadow());
    // Dropped onto the toolbox, a block is deleted.
    e.ui.drag(*e.canvas.screenOf(made->id(), {4, 20}), e.canvas.chipRect("logic")->GetCenter());
    CHECK(countOf(ws, "controls_repeat_ext") == 0);
    // Undo: back, then gone, then the motor block gone too.
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(countOf(ws, "controls_repeat_ext") == 1);
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(countOf(ws, "controls_repeat_ext") == 0);
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(countOf(ws, "motor_stop") == 0);
}

TEST_CASE("block editor: new variables and strips from the toolbox's buttons")
{
    Editing e;
    blocks::Workspace& ws = *e.canvas.workspace();
    clickChip(e.ui, e.canvas, "variables");
    REQUIRE(e.canvas.toolboxItems().at(0).kind == blocks::FlyoutItem::Kind::Button);
    e.ui.click(e.canvas.toolboxButton(0).GetCenter());
    REQUIRE(e.canvas.isPromptOpen());
    // A name in use (in any case) is refused.
    e.ui.type("COUNT");
    e.ui.key(ImGuiKey_Enter);
    CHECK(e.canvas.isPromptOpen());
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_A);
    e.ui.type("speed");
    e.ui.key(ImGuiKey_Enter);
    CHECK_FALSE(e.canvas.isPromptOpen());
    const blocks::Variable* speed = ws.variables().byName("speed", "");
    REQUIRE(speed);
    // The open flyout lists it at once.
    e.ui.frames(2);
    bool listed = false;
    for (const blocks::FlyoutItem& item : e.canvas.toolboxItems())
        listed = listed || (item.kind == blocks::FlyoutItem::Kind::Block && item.block.value("type", "") == "variables_get" &&
                            item.block["fields"]["VAR"]["id"] == speed->id);
    CHECK(listed);
    // A NeoPixel strip: offered "strip2" (the program has a "strip"), which the category's
    // blocks then use.
    clickChip(e.ui, e.canvas, "neopixel");
    REQUIRE(e.canvas.openCategory() == "neopixel");
    e.ui.click(e.canvas.toolboxButton(0).GetCenter());
    REQUIRE(e.canvas.isPromptOpen());
    e.ui.key(ImGuiKey_Enter);
    CHECK_FALSE(e.canvas.isPromptOpen());
    REQUIRE(ws.variables().byName("strip2", "NeoPixel"));
    e.ui.frames(2);
    const std::size_t fill = firstBlock(e.canvas, "neopixel_fill");
    CHECK(e.canvas.toolboxItems()[fill].block["fields"]["STRIP"]["name"] == "strip2");
    // Undo takes them away again.
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK_FALSE(ws.variables().byName("strip2", "NeoPixel"));
}

TEST_CASE("block editor: searching the toolbox")
{
    Editing e;
    e.ui.click(e.canvas.searchRect().GetCenter());
    e.ui.type("wait");
    CHECK(e.canvas.openCategory() == "?");
    const std::size_t wait = firstBlock(e.canvas, "hub_wait");
    const std::size_t before = countOf(*e.canvas.workspace(), "hub_wait");
    e.ui.drag(e.canvas.toolboxItem(wait, 4, 20), {800, 600});
    CHECK(countOf(*e.canvas.workspace(), "hub_wait") == before + 1);
    // Nothing found: a note.
    e.ui.click(e.canvas.searchRect().GetCenter());
    e.ui.type("qwertzuiop");
    REQUIRE(e.canvas.toolboxItems().size() == 1);
    CHECK(e.canvas.toolboxItems()[0].kind == blocks::FlyoutItem::Kind::Label);
    // Escape empties the field and closes the list.
    e.ui.key(ImGuiKey_Escape);
    CHECK(e.canvas.openCategory().empty());
}

TEST_CASE("block editor: the board decides the toolbox and the warnings")
{
    Editing e;
    ui::BlockCanvas::Environment env;
    env.board = blocks::ToolboxBoard{"Generic ESP32-S3", {"net", "live"}, true};
    env.pins = {{4, ""}, {5, "BOOT"}};
    env.analogPins = {{4, ""}};
    env.boardLabel = "Generic ESP32-S3";
    env.boardTag = "auto";
    env.hubNames = {"kitchen", "garage"};
    bool chosen = false;
    env.chooseBoard = [&] { chosen = true; };
    e.ui.content = [&] {
        e.canvas.setEnvironment(env);
        canvasWindow(e.canvas, false);
    };
    e.ui.frames(3);
    CHECK_FALSE(e.canvas.chipRect("motor"));
    CHECK(e.canvas.chipRect("pins"));
    // Blocks of the program the board can't run say so.
    CHECK(e.block("b12").warning().find("Generic ESP32-S3") != std::string::npos);
    CHECK(e.block("b6").warning().find("hub buttons") != std::string::npos);
    CHECK(e.block("b14").warning().empty());
    // The chip in the corner chooses another board.
    REQUIRE(e.canvas.boardChipRect().GetWidth() > 0);
    e.ui.click(e.canvas.boardChipRect().GetCenter());
    CHECK(chosen);
    // Back to every block.
    env.board.reset();
    e.ui.frames(3);
    CHECK(e.canvas.chipRect("motor"));
    CHECK(e.block("b12").warning().empty());
}

TEST_CASE("block editor: pictures of the toolbox's flyouts")
{
    Editing e;
    ui::BlockCanvas::Environment env;
    env.boardLabel = "B2OP Hub";
    env.boardTag = "auto";
    e.ui.content = [&] {
        e.canvas.setEnvironment(env);
        canvasWindow(e.canvas, false);
    };
    e.ui.frames(3);
    std::string problem = test::checkPicture("blocks-toolbox-corner", e.ui.picture(), 3, 300);
    CHECK_MESSAGE(problem.empty(), problem);
    e.ui.click(e.canvas.chipRect("hub")->GetCenter());
    problem = test::checkPicture("blocks-toolbox-hub", e.ui.picture(), 3, 300);
    CHECK_MESSAGE(problem.empty(), problem);
    clickChip(e.ui, e.canvas, "variables");
    problem = test::checkPicture("blocks-toolbox-variables", e.ui.picture(), 3, 300);
    CHECK_MESSAGE(problem.empty(), problem);
    e.ui.click(e.canvas.searchRect().GetCenter());
    e.ui.type("led");
    problem = test::checkPicture("blocks-toolbox-search", e.ui.picture(), 3, 300);
    CHECK_MESSAGE(problem.empty(), problem);
}

// ── Step 7: clipboard, context menus, keyboard ───────────────────────────────────────────────

namespace
{

std::vector<std::string> menuTexts(const ui::BlockCanvas& canvas)
{
    std::vector<std::string> out;
    for (const auto& item : canvas.contextMenuItems())
        out.push_back(item.text);
    return out;
}

/// Clicks an item of the open context menu by its text; false when there is none.
bool chooseItem(test::UiHarness& ui, const ui::BlockCanvas& canvas, std::string_view text)
{
    for (const auto& item : canvas.contextMenuItems())
        if (item.text == text)
        {
            ui.click(item.rect.GetCenter());
            return true;
        }
    return false;
}

std::string message(const ui::BlockCanvas& canvas, const char* key, const std::string& value = {})
{
    std::string text = canvas.workspace()->library().message(key);
    if (const auto at = text.find("%1"); at != std::string::npos)
        text.replace(at, 2, value);
    return text;
}

/// A point on the comparison b9 itself: just right of its operator (not on a field).
ImVec2 onCompare(ui::BlockCanvas& canvas)
{
    const ImRect op = *canvas.fieldRect("b9", "OP");
    return {op.Max.x + 3, op.GetCenter().y};
}

/// Chooses the first match of a type in the open block list with the arrow keys.
void chooseInList(test::UiHarness& ui, const ui::BlockCanvas& canvas, std::string_view type)
{
    for (int i = 0; i < 30 && canvas.blockListChoice(); ++i)
    {
        if (canvas.blockListItems().at(*canvas.blockListChoice()).block.value("type", "") == type)
            return;
        ui.key(ImGuiKey_DownArrow);
    }
}

blocks::Block* newest(blocks::Workspace& ws, std::string_view type, const std::vector<std::string>& except)
{
    for (blocks::Block* top : ws.topBlocks())
        if (top->type() == type && std::ranges::find(except, top->id()) == except.end())
            return top;
    return nullptr;
}

std::vector<std::string> topIds(const blocks::Workspace& ws)
{
    std::vector<std::string> out;
    for (const blocks::Block* top : ws.topBlocks())
        out.push_back(top->id());
    return out;
}

} // namespace

TEST_CASE("block editor: copy, cut, paste and duplicate")
{
    Editing e;
    blocks::Workspace& ws = *e.canvas.workspace();
    const std::string start = e.saved();
    // Ctrl+C: Blockly's JSON of the block on the clipboard, without ids, without what follows.
    e.ui.click(e.at("b12", 4, 20));
    REQUIRE(e.canvas.selected() == &e.block("b12"));
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_C);
    const auto copied = blocks::parseClipboard(ImGui::GetClipboardText());
    REQUIRE(copied);
    CHECK((*copied)["type"] == "motor_start_speed");
    CHECK_FALSE(copied->contains("id"));
    CHECK_FALSE(copied->contains("next"));
    // Ctrl+V: a new stack where it was copied from, moved off the original, selected.
    std::vector<std::string> before = topIds(ws);
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_V);
    blocks::Block* pasted = newest(ws, "motor_start_speed", before);
    REQUIRE(pasted);
    CHECK(e.canvas.selected() == pasted);
    CHECK(pasted->input("SPEED")->connection()->target()->isShadow());
    const ImVec2 original = e.at("b12", 0, 0), copy = *e.canvas.screenOf(pasted->id(), {0, 0});
    CHECK((std::abs(copy.x - original.x) > 10 || std::abs(copy.y - original.y) > 10));
    // Undo: one step.
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(e.saved() == start);

    // Ctrl+X: copied and gone (into the trash), the block below closes the gap.
    e.ui.click(e.at("b39", 4, 20));
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_X);
    CHECK(ws.blockById("b39") == nullptr);
    CHECK(e.canvas.trash().size() == 1);
    CHECK((*blocks::parseClipboard(ImGui::GetClipboardText()))["type"] == "hub_wait");

    // Duplicate from the block's menu.
    before = topIds(ws);
    e.ui.click(onCompare(e.canvas), ImGuiMouseButton_Right);
    REQUIRE(e.canvas.isContextMenuOpen());
    REQUIRE(chooseItem(e.ui, e.canvas, message(e.canvas, "DUPLICATE_BLOCK")));
    CHECK_FALSE(e.canvas.isContextMenuOpen());
    blocks::Block* twin = newest(ws, "logic_compare", before);
    REQUIRE(twin);
    CHECK(e.canvas.selected() == twin);
    // With its inputs: the variable and the shadow.
    CHECK(twin->input("A")->connection()->target()->type() == "variables_get");

    // Into another program: the variable comes along.
    e.ui.click(e.at("b2", 4, 20));
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_C);
    e.canvas.show(R"({"blocks":{"languageVersion":0,"blocks":[]}})");
    e.ui.frames(4);
    REQUIRE(e.canvas.workspace()->topBlocks().empty());
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_V);
    // The canvas has no focus yet: click into it first.
    if (e.canvas.workspace()->topBlocks().empty())
    {
        e.ui.click({700, 400});
        e.ui.key(ImGuiMod_Ctrl | ImGuiKey_V);
    }
    REQUIRE(e.canvas.workspace()->topBlocks().size() == 1);
    CHECK(e.canvas.workspace()->topBlocks()[0]->type() == "variables_set");
    CHECK(e.canvas.workspace()->variables().byName("count", ""));
    // Text that is no block does nothing.
    ImGui::SetClipboardText("hello");
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_V);
    CHECK(e.canvas.workspace()->topBlocks().size() == 1);
}

TEST_CASE("block editor: the menus of blocks")
{
    Editing e;
    blocks::Workspace& ws = *e.canvas.workspace();
    // A comparison: Blockly's items, ours (copy, cut), its help.
    e.ui.click(onCompare(e.canvas), ImGuiMouseButton_Right);
    REQUIRE(e.canvas.isContextMenuOpen());
    CHECK(e.canvas.selected() == &e.block("b9"));
    const std::vector<std::string> texts = menuTexts(e.canvas);
    const std::vector<std::string> expected = {message(e.canvas, "DUPLICATE_BLOCK"),
                                               "Copy",
                                               "Cut",
                                               message(e.canvas, "ADD_COMMENT"),
                                               message(e.canvas, e.block("b9").inputsInline() ? "EXTERNAL_INPUTS" : "INLINE_INPUTS"),
                                               message(e.canvas, "COLLAPSE_BLOCK"),
                                               message(e.canvas, "DISABLE_BLOCK"),
                                               message(e.canvas, "DELETE_X_BLOCKS", "3"),
                                               message(e.canvas, "HELP")};
    CHECK(texts == expected);
    // Collapse, then expand from the same menu.
    REQUIRE(chooseItem(e.ui, e.canvas, message(e.canvas, "COLLAPSE_BLOCK")));
    CHECK(e.block("b9").isCollapsed());
    e.ui.frames(2);
    e.ui.click(e.at("b9", 14, 10), ImGuiMouseButton_Right);
    REQUIRE(chooseItem(e.ui, e.canvas, message(e.canvas, "EXPAND_BLOCK")));
    CHECK_FALSE(e.block("b9").isCollapsed());
    // Disable: the blocks inside can't be enabled on their own.
    e.ui.click(e.at("b12", 4, 20), ImGuiMouseButton_Right);
    REQUIRE(chooseItem(e.ui, e.canvas, message(e.canvas, "DISABLE_BLOCK")));
    CHECK_FALSE(e.block("b12").isEnabled());
    e.ui.frames(2);
    e.ui.click(e.at("b12", 4, 20), ImGuiMouseButton_Right);
    const std::vector<std::string> disabled = menuTexts(e.canvas);
    CHECK(std::ranges::find(disabled, message(e.canvas, "ENABLE_BLOCK")) != disabled.end());
    e.ui.key(ImGuiKey_Escape);
    CHECK_FALSE(e.canvas.isContextMenuOpen());
    // A comment, added closed as in Blockly.
    e.ui.click(e.at("b14", 4, 20), ImGuiMouseButton_Right);
    REQUIRE(chooseItem(e.ui, e.canvas, message(e.canvas, "ADD_COMMENT")));
    REQUIRE(e.block("b14").comment());
    CHECK(e.block("b14").comment()->text.empty());
    // Delete: the block with its shadow, the one below moves up.
    e.ui.click(e.at("b7", 4, 20), ImGuiMouseButton_Right);
    REQUIRE(chooseItem(e.ui, e.canvas, message(e.canvas, "DELETE_X_BLOCKS", "2")));
    CHECK(ws.blockById("b7") == nullptr);
    CHECK(e.canvas.trash().size() == 1);

    // A call: where its function is.
    e.ui.click(e.at("b24", 4, 20), ImGuiMouseButton_Right);
    REQUIRE(chooseItem(e.ui, e.canvas, message(e.canvas, "PROCEDURES_HIGHLIGHT_DEF")));
    CHECK(e.canvas.selected() == &e.block("b26"));
    // The function: a call of it, next to it and selected.
    e.ui.frames(2);
    std::vector<std::string> before = topIds(ws);
    e.ui.click(e.canvas.fieldRect("b26", "NAME")->GetCenter(), ImGuiMouseButton_Right);
    REQUIRE(chooseItem(e.ui, e.canvas, message(e.canvas, "PROCEDURES_CREATE_DO", "blink")));
    blocks::Block* call = newest(ws, "procedures_callnoreturn", before);
    REQUIRE(call);
    CHECK(call->fieldValue("NAME") == "blink");
    CHECK(call->position().x == e.block("b26").position().x + 28);
    CHECK(call->position().y == e.block("b26").position().y + 56);
    CHECK(e.canvas.selected() == call);
    // A loop: a getter of its counter.
    before = topIds(ws);
    e.ui.click(e.at("b27", 4, 10), ImGuiMouseButton_Right);
    REQUIRE(chooseItem(e.ui, e.canvas, message(e.canvas, "VARIABLES_SET_CREATE_GET", "i")));
    blocks::Block* getter = newest(ws, "variables_get", before);
    REQUIRE(getter);
    CHECK(ws.variables().byId(getter->fieldValue("VAR"))->name == "i");
}

TEST_CASE("block editor: the menu of the workspace")
{
    Editing e;
    blocks::Workspace& ws = *e.canvas.workspace();
    const std::string start = e.saved();
    const ImVec2 empty{1100, 700};
    e.ui.click(empty, ImGuiMouseButton_Right);
    REQUIRE(e.canvas.isContextMenuOpen());
    const std::vector<std::string> texts = menuTexts(e.canvas);
    REQUIRE(texts.size() == 7);
    CHECK(texts[0] == message(e.canvas, "UNDO"));
    CHECK(texts[2] == "Paste");
    // Nothing to undo yet, nothing to paste.
    CHECK_FALSE(e.canvas.contextMenuItems()[0].enabled);
    CHECK(texts[6] == message(e.canvas, "DELETE_X_BLOCKS", std::to_string(ws.blockCount())));

    // Clean up: the stacks in a column at the left.
    REQUIRE(chooseItem(e.ui, e.canvas, message(e.canvas, "CLEAN_UP")));
    for (const blocks::Block* top : ws.topBlocks())
        CHECK(top->position().x == 0);
    // Undo from the menu.
    e.ui.click(empty, ImGuiMouseButton_Right);
    CHECK(e.canvas.contextMenuItems()[0].enabled);
    REQUIRE(chooseItem(e.ui, e.canvas, message(e.canvas, "UNDO")));
    CHECK(e.saved() == start);

    // Collapse all, expand all.
    e.ui.click(empty, ImGuiMouseButton_Right);
    REQUIRE(chooseItem(e.ui, e.canvas, message(e.canvas, "COLLAPSE_ALL")));
    CHECK(e.block("b4").isCollapsed());
    e.ui.click(empty, ImGuiMouseButton_Right);
    REQUIRE(chooseItem(e.ui, e.canvas, message(e.canvas, "EXPAND_ALL")));
    CHECK_FALSE(e.block("b4").isCollapsed());

    // Paste at the mouse.
    e.ui.click(e.at("b14", 4, 20));
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_C);
    std::vector<std::string> before = topIds(ws);
    e.ui.click({900, 650}, ImGuiMouseButton_Right);
    REQUIRE(chooseItem(e.ui, e.canvas, "Paste"));
    blocks::Block* pasted = newest(ws, "hub_wait", before);
    REQUIRE(pasted);
    const ImVec2 at = *e.canvas.screenOf(pasted->id(), {0, 0});
    CHECK(std::abs(at.x - 900) < 2);
    CHECK(std::abs(at.y - 650) < 2);

    // Delete everything: asks first.
    const std::size_t count = ws.blockCount();
    e.ui.click(empty, ImGuiMouseButton_Right);
    REQUIRE(chooseItem(e.ui, e.canvas, message(e.canvas, "DELETE_X_BLOCKS", std::to_string(count))));
    REQUIRE(e.canvas.isConfirmOpen());
    e.ui.key(ImGuiKey_Escape);
    CHECK_FALSE(e.canvas.isConfirmOpen());
    CHECK(ws.blockCount() == count);
    e.ui.click(empty, ImGuiMouseButton_Right);
    REQUIRE(chooseItem(e.ui, e.canvas, message(e.canvas, "DELETE_X_BLOCKS", std::to_string(count))));
    e.ui.key(ImGuiKey_Enter);
    CHECK(ws.blockCount() == 0);
    // One undo brings all of it back.
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK(ws.blockCount() == count);
}

TEST_CASE("block editor: a toolbox block's menu renames and deletes its variable")
{
    Editing e;
    clickChip(e.ui, e.canvas, "variables");
    const std::size_t get = firstBlock(e.canvas, "variables_get");
    e.ui.click(e.canvas.toolboxItem(get, 4, 10), ImGuiMouseButton_Right);
    REQUIRE(e.canvas.isContextMenuOpen());
    const std::string name = e.canvas.toolboxItems()[get].block["fields"]["VAR"]["name"];
    const std::vector<std::string> texts = menuTexts(e.canvas);
    REQUIRE(texts.size() >= 2);
    CHECK(texts[0] == message(e.canvas, "DELETE_VARIABLE", name));
    CHECK(texts[1] == message(e.canvas, "RENAME_VARIABLE"));
    REQUIRE(chooseItem(e.ui, e.canvas, texts[1]));
    REQUIRE(e.canvas.isPromptOpen());
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_A);
    e.ui.type("renamed");
    e.ui.key(ImGuiKey_Enter);
    CHECK(e.canvas.workspace()->variables().byName("renamed", ""));
}

TEST_CASE("block editor: the arrow keys move a cursor over the blocks")
{
    Editing e;
    // In a statement input: below the block is an empty place.
    e.ui.click(e.at("b2", 4, 20));
    e.ui.key(ImGuiKey_DownArrow);
    CHECK(e.canvas.selected() == &e.block("b2"));
    CHECK(e.canvas.cursorSlot() == ui::BlockCanvas::kNextSlot);
    e.ui.key(ImGuiKey_UpArrow);
    CHECK(e.canvas.cursorSlot().empty());
    // Right: into the value input (a shadow: its place); Enter opens the shadow's field.
    e.ui.key(ImGuiKey_RightArrow);
    CHECK(e.canvas.selected() == &e.block("b2"));
    CHECK(e.canvas.cursorSlot() == "VALUE");
    e.ui.key(ImGuiKey_Enter);
    CHECK(e.canvas.editedField() == "b3.NUM");
    e.ui.type("7");
    e.ui.key(ImGuiKey_Enter);
    CHECK(e.block("b3").fieldValue("NUM") == "7");
    // Left: out to the block, then out of the statement input.
    e.ui.click(e.at("b12", 4, 20));
    e.ui.key(ImGuiKey_LeftArrow);
    CHECK(e.canvas.selected() == &e.block("b5"));
    // Down through the "if": into its first branch.
    e.ui.key(ImGuiKey_DownArrow);
    CHECK(e.canvas.selected() == &e.block("b7"));
    // Value inputs side by side: up and down among them.
    e.ui.click(onCompare(e.canvas));
    e.ui.key(ImGuiKey_RightArrow);
    CHECK(e.canvas.selected() == &e.block("b10"));
    e.ui.key(ImGuiKey_DownArrow);
    CHECK(e.canvas.selected() == &e.block("b9"));
    CHECK(e.canvas.cursorSlot() == "B");
    e.ui.key(ImGuiKey_UpArrow);
    CHECK(e.canvas.selected() == &e.block("b10"));
    e.ui.key(ImGuiKey_LeftArrow);
    CHECK(e.canvas.selected() == &e.block("b9"));
    // Delete: the cursor stays where the block was.
    e.ui.click(e.at("b14", 4, 20));
    e.ui.key(ImGuiKey_Delete);
    CHECK(e.canvas.selected() == &e.block("b12"));
    CHECK(e.canvas.cursorSlot() == ui::BlockCanvas::kNextSlot);
    // Ctrl+Enter: the menu of the block at the cursor; Escape closes it, then the cursor goes.
    e.ui.click(e.at("b12", 4, 20));
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Enter);
    CHECK(e.canvas.isContextMenuOpen());
    e.ui.key(ImGuiKey_Escape);
    CHECK_FALSE(e.canvas.isContextMenuOpen());
    e.ui.key(ImGuiKey_Escape);
    CHECK(e.canvas.selected() == nullptr);
    // Without a cursor, an arrow starts at the first stack.
    e.ui.key(ImGuiKey_DownArrow);
    CHECK(e.canvas.selected() == &e.block("b1"));
}

TEST_CASE("block editor: the block list puts a block where the cursor is")
{
    Editing e;
    blocks::Workspace& ws = *e.canvas.workspace();
    // Below "set count": a "wait" from the list goes there.
    e.ui.click(e.at("b2", 4, 20));
    e.ui.key(ImGuiKey_DownArrow);
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Space);
    REQUIRE(e.canvas.isBlockListOpen());
    e.ui.type("wait");
    REQUIRE(e.canvas.blockListChoice());
    chooseInList(e.ui, e.canvas, "hub_wait");
    CHECK(e.canvas.blockListItems().at(*e.canvas.blockListChoice()).block.value("type", "") == "hub_wait");
    e.ui.key(ImGuiKey_Enter);
    CHECK_FALSE(e.canvas.isBlockListOpen());
    blocks::Block* wait = e.block("b2").nextBlock();
    REQUIRE(wait);
    REQUIRE(wait->type() == "hub_wait");
    CHECK(e.canvas.selected() == wait);
    // Its number got its shadow.
    e.ui.frames(2);
    CHECK(wait->input("SECONDS")->connection()->target());
    // One undo step.
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    CHECK_FALSE(e.block("b2").nextBlock());

    // Into a value input over its shadow; the arrow keys choose among the matches.
    e.ui.click(onCompare(e.canvas));
    e.ui.key(ImGuiKey_RightArrow);
    e.ui.key(ImGuiKey_DownArrow);
    REQUIRE(e.canvas.cursorSlot() == "B");
    e.ui.key(ImGuiKey_Enter); // the shadow's number
    CHECK(e.canvas.editedField() == "b11.NUM");
    e.ui.key(ImGuiKey_Escape);
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Space);
    e.ui.type("random");
    const auto first = e.canvas.blockListChoice();
    REQUIRE(first);
    e.ui.key(ImGuiKey_DownArrow);
    CHECK(e.canvas.blockListChoice() != first);
    e.ui.key(ImGuiKey_UpArrow);
    CHECK(e.canvas.blockListChoice() == first);
    const std::string type = e.canvas.blockListItems().at(*first).block.value("type", "");
    e.ui.key(ImGuiKey_Enter);
    blocks::Block* in = e.block("b9").input("B")->connection()->target();
    REQUIRE(in);
    CHECK(in->type() == type);

    // A block that doesn't fit goes next to the stack.
    std::vector<std::string> before = topIds(ws);
    e.ui.click(e.at("b10", 2, 2));
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Space);
    e.ui.type("wait");
    chooseInList(e.ui, e.canvas, "hub_wait");
    e.ui.key(ImGuiKey_Enter);
    CHECK(newest(ws, "hub_wait", before));
    // Escape closes the list.
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Space);
    REQUIRE(e.canvas.isBlockListOpen());
    e.ui.key(ImGuiKey_Escape);
    CHECK_FALSE(e.canvas.isBlockListOpen());
}

TEST_CASE("block editor: pictures of a menu, the cursor and the block list")
{
    Editing e;
    e.ui.click(onCompare(e.canvas), ImGuiMouseButton_Right);
    std::string problem = test::checkPicture("blocks-context-menu", e.ui.picture(), 3, 300);
    CHECK_MESSAGE(problem.empty(), problem);
    e.ui.key(ImGuiKey_Escape);
    e.ui.click(e.at("b2", 4, 20));
    e.ui.key(ImGuiKey_DownArrow);
    e.ui.key(ImGuiMod_Ctrl | ImGuiKey_Space);
    e.ui.type("led");
    problem = test::checkPicture("blocks-block-list", e.ui.picture(), 3, 300);
    CHECK_MESSAGE(problem.empty(), problem);
}
