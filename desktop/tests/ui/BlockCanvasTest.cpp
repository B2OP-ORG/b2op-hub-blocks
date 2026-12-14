// The block canvas drawn by the software renderer: pictures of typical blocks in both themes
// at three zoom levels (tests/data/pictures/blocks-*.qoi).

#include "UiHarness.h"
#include "blocks/BlockCanvas.h"
#include "blocks/BlockPainter.h"

#include "base/Files.h"
#include "base/Json.h"

#include <doctest/doctest.h>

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
    const auto polygons = ui::flattenPath(corner, 0.5f);
    REQUIRE(polygons.size() == 1);
    // The arc's points lie on the circle around (4, 4), in its top left quarter.
    int onArc = 0;
    for (const ImVec2& p : polygons[0])
    {
        if (p.x > 4.01f || p.y > 4.01f)
            continue;
        CHECK(std::hypot(p.x - 4, p.y - 4) == doctest::Approx(4).epsilon(0.01));
        ++onArc;
    }
    CHECK(onArc > 4);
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
