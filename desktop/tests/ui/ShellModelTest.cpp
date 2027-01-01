#include "ui/ShellModel.h"

#include <doctest/doctest.h>

#include <vector>

using namespace b2op;
using namespace b2op::ui;

namespace
{

const std::vector<KnownView> kViews{
    {.id = "explorer", .area = ShellArea::Primary},
    {.id = "projects", .area = ShellArea::Primary},
    {.id = "devices", .area = ShellArea::Secondary},
    {.id = "outline", .area = ShellArea::Primary, .joins = "explorer"},
    {.id = "console", .area = ShellArea::Panel},
    {.id = "problems", .area = ShellArea::Panel},
    {.id = "files", .area = ShellArea::Secondary, .joins = "devices"},
};

std::vector<std::string> ids(const ShellModel& model, ShellArea area)
{
    std::vector<std::string> list;
    for (const ShellContainer& c : model.area(area).containers)
        list.push_back(c.id);
    return list;
}

std::vector<std::string> views(const ShellModel& model, std::string_view container)
{
    std::vector<std::string> list;
    for (const ShellView& v : model.container(container)->views)
        list.push_back(v.id);
    return list;
}

const ShellMetrics kMetrics{.activityBar = 40,
                            .minSidebar = 160,
                            .minPanel = 90,
                            .minEditors = 200,
                            .defaultSidebar = 250,
                            .defaultPanel = 200,
                            .defaultPanelSide = 300};
const ShellBox kWork{0, 30, 1200, 830};

} // namespace

TEST_CASE("Default containers follow the areas and the views they join")
{
    const ShellModel model = ShellModel::defaults(kViews);
    CHECK(ids(model, ShellArea::Primary) == std::vector<std::string>{"explorer", "projects"});
    CHECK(ids(model, ShellArea::Secondary) == std::vector<std::string>{"devices"});
    CHECK(ids(model, ShellArea::Panel) == std::vector<std::string>{"console", "problems"});
    CHECK(views(model, "explorer") == std::vector<std::string>{"explorer", "outline"});
    CHECK(views(model, "devices") == std::vector<std::string>{"devices", "files"});
    for (const ShellArea area : kShellAreas)
        CHECK(model.isAreaShown(area));
    CHECK(model.activeContainer(ShellArea::Panel)->id == "console");
}

TEST_CASE("Saved layouts come back, and unknown or new views are sorted out")
{
    ShellModel model = ShellModel::defaults(kViews);
    model.moveView("outline", "devices", 1);
    model.area(ShellArea::Primary).size = 300;
    model.area(ShellArea::Panel).maximised = true;
    model.setOpen("problems", false);
    base::Json json = model.toJson();
    // A view that no longer exists, and one that is new.
    json["areas"]["panel"]["containers"][0]["views"].push_back({{"id", "gone"}});
    std::vector<KnownView> known = kViews;
    known.push_back({.id = "search", .area = ShellArea::Primary});

    std::optional<ShellModel> back = ShellModel::fromJson(json);
    REQUIRE(back);
    back->normalise(known);
    CHECK(views(*back, "devices") == std::vector<std::string>{"devices", "outline", "files"});
    CHECK(views(*back, "console") == std::vector<std::string>{"console"});
    CHECK(ids(*back, ShellArea::Primary) == std::vector<std::string>{"explorer", "projects", "search"});
    CHECK(back->area(ShellArea::Primary).size == 300);
    CHECK(back->area(ShellArea::Panel).maximised);
    CHECK_FALSE(back->isShown("problems"));
    CHECK(back->isShown("console"));

    CHECK_FALSE(ShellModel::fromJson(base::Json::array()));
    CHECK_FALSE(ShellModel::fromJson({{"x", 1}}));
    CHECK(ShellModel::fromJson({{"areas", {{"primary", {{"containers", "nonsense"}}}}}}));
}

TEST_CASE("Activity icons collapse the sidebar and switch containers")
{
    ShellModel model = ShellModel::defaults(kViews);
    model.clickContainer("explorer");
    CHECK_FALSE(model.isAreaShown(ShellArea::Primary));
    model.clickContainer("projects");
    CHECK(model.isAreaShown(ShellArea::Primary));
    CHECK(model.activeContainer(ShellArea::Primary)->id == "projects");
    model.clickContainer("explorer");
    CHECK(model.activeContainer(ShellArea::Primary)->id == "explorer");
}

TEST_CASE("Containers hide, come back and move")
{
    ShellModel model = ShellModel::defaults(kViews);
    CHECK(model.hideContainer("explorer"));
    CHECK(model.activeContainer(ShellArea::Primary)->id == "projects");
    // The last one of the primary sidebar stays.
    CHECK_FALSE(model.hideContainer("projects"));
    model.showContainer("explorer");
    CHECK(model.isShown("explorer"));
    CHECK(model.activeContainer(ShellArea::Primary)->id == "explorer");

    model.moveContainerBy("explorer", 1);
    CHECK(ids(model, ShellArea::Primary) == std::vector<std::string>{"projects", "explorer"});
    model.moveContainer("problems", ShellArea::Primary, 0);
    CHECK(ids(model, ShellArea::Primary) == std::vector<std::string>{"problems", "projects", "explorer"});
    CHECK(ids(model, ShellArea::Panel) == std::vector<std::string>{"console"});
    CHECK(model.activeContainer(ShellArea::Primary)->id == "problems");
    // Within its own area, the index counts before the move.
    model.moveContainer("problems", ShellArea::Primary, 3);
    CHECK(ids(model, ShellArea::Primary) == std::vector<std::string>{"projects", "explorer", "problems"});
}

TEST_CASE("Views move between containers and into new ones")
{
    ShellModel model = ShellModel::defaults(kViews);
    model.moveView("console", "explorer", 0);
    CHECK(views(model, "explorer") == std::vector<std::string>{"console", "explorer", "outline"});
    // The container left without views is gone.
    CHECK(ids(model, ShellArea::Panel) == std::vector<std::string>{"problems"});
    CHECK(model.activeContainer(ShellArea::Panel)->id == "problems");

    const std::string id = model.newContainer("outline", ShellArea::Secondary, 0);
    CHECK(id == "c.outline");
    CHECK(ids(model, ShellArea::Secondary) == std::vector<std::string>{"c.outline", "devices"});
    CHECK(model.activeContainer(ShellArea::Secondary)->id == "c.outline");
    // A second one with that name gets another.
    model.moveView("outline", "explorer", 9);
    CHECK_FALSE(model.container("c.outline"));
    CHECK(model.newContainer("outline", ShellArea::Panel, 0) == "c.outline");

    model.setOpen("devices", false);
    model.setOpen("files", false);
    // Devices has no open view left: out of the bar, the other one is active.
    CHECK(model.activeContainer(ShellArea::Secondary) == nullptr);
    CHECK_FALSE(model.isAreaShown(ShellArea::Secondary));
    model.reveal("files");
    CHECK(model.isAreaShown(ShellArea::Secondary));
    CHECK(model.activeContainer(ShellArea::Secondary)->id == "devices");
}

TEST_CASE("The areas share the window")
{
    ShellModel model = ShellModel::defaults(kViews);
    ShellRects r = model.rects(kWork, kMetrics);
    CHECK(r.activity == ShellBox{0, 30, 40, 830});
    CHECK(r.primary == ShellBox{40, 30, 290, 830});
    CHECK(r.secondary == ShellBox{950, 30, 1200, 830});
    CHECK(r.panel == ShellBox{290, 630, 950, 830});
    CHECK(r.editors == ShellBox{290, 30, 950, 630});

    ShellMetrics m = kMetrics;
    m.primaryLeft = false;
    m.alignment = PanelAlignment::Justify;
    r = model.rects(kWork, m);
    CHECK(r.activity == ShellBox{1160, 30, 1200, 830});
    CHECK(r.primary == ShellBox{910, 30, 1160, 630});
    CHECK(r.secondary == ShellBox{0, 30, 250, 630});
    CHECK(r.panel == ShellBox{0, 630, 1160, 830});

    m = kMetrics;
    m.position = PanelPosition::Top;
    m.alignment = PanelAlignment::Left;
    r = model.rects(kWork, m);
    CHECK(r.panel == ShellBox{40, 30, 950, 230});
    CHECK(r.primary == ShellBox{40, 230, 290, 830});
    CHECK(r.secondary == ShellBox{950, 30, 1200, 830});
    CHECK(r.editors == ShellBox{290, 230, 950, 830});

    m.position = PanelPosition::Right;
    r = model.rects(kWork, m);
    CHECK(r.panel == ShellBox{650, 30, 950, 830});
    CHECK(r.editors == ShellBox{290, 30, 650, 830});

    // Hidden areas leave their room to the others; maximised, the panel covers the editors.
    model.area(ShellArea::Secondary).visible = false;
    model.area(ShellArea::Panel).maximised = true;
    r = model.rects(kWork, kMetrics);
    CHECK(r.secondary.empty());
    CHECK(r.panel == ShellBox{290, 30, 1200, 830});
    CHECK(r.editors.height() == 0);

    // Stored sizes are unscaled, and there is always room for the editors.
    model.area(ShellArea::Panel).maximised = false;
    model.area(ShellArea::Primary).size = 2000;
    m = kMetrics;
    m.scale = 2;
    r = model.rects(kWork, m);
    CHECK(r.primary.width() == doctest::Approx(1160 * 0.45f));
    CHECK(r.panel.height() == 200);
}

TEST_CASE("Views of a container share its room")
{
    ShellModel model = ShellModel::defaults(kViews);
    const ShellContainer& explorer = *model.container("explorer");
    const ShellBox box{0, 0, 200, 424};
    std::vector<ShellSection> s = ShellModel::sections(explorer, box, 24, 40, false);
    REQUIRE(s.size() == 2);
    CHECK(s[0].header == ShellBox{0, 0, 200, 24});
    CHECK(s[0].body == ShellBox{0, 24, 200, 212});
    CHECK(s[1].header == ShellBox{0, 212, 200, 236});
    CHECK(s[1].body == ShellBox{0, 236, 200, 424});

    ShellModel::resizeSections(*model.container("explorer"), s, 0, 100, 40, false);
    s = ShellModel::sections(explorer, box, 24, 40, false);
    CHECK(s[0].body.height() == doctest::Approx(288));
    CHECK(s[1].body.height() == doctest::Approx(88));
    // Not below the minimum.
    ShellModel::resizeSections(*model.container("explorer"), s, 0, 500, 40, false);
    s = ShellModel::sections(explorer, box, 24, 40, false);
    CHECK(s[1].body.height() == doctest::Approx(40));

    model.toggleCollapsed("explorer");
    s = ShellModel::sections(explorer, box, 24, 40, false);
    CHECK(s[0].body.empty());
    CHECK(s[1].header == ShellBox{0, 24, 200, 48});
    CHECK(s[1].body == ShellBox{0, 48, 200, 424});

    // One open view: no header.
    model.setOpen("outline", false);
    s = ShellModel::sections(explorer, box, 24, 40, false);
    REQUIRE(s.size() == 1);
    CHECK(s[0].header.empty());
    CHECK(s[0].body == box);

    // Side by side in a panel at the bottom.
    model.moveView("problems", "console", 1);
    s = ShellModel::sections(*model.container("console"), {0, 0, 600, 200}, 24, 40, true);
    REQUIRE(s.size() == 2);
    CHECK(s[0].header == ShellBox{0, 0, 300, 24});
    CHECK(s[1].body == ShellBox{300, 24, 600, 200});
}

TEST_CASE("A container merges into another")
{
    ShellModel model = ShellModel::defaults(kViews);
    model.setOpen("files", false);
    model.mergeContainer("devices", "explorer", 1);
    CHECK_FALSE(model.container("devices"));
    CHECK(views(model, "explorer") == std::vector<std::string>{"explorer", "devices", "files", "outline"});
    // Moved views open, as with every move.
    CHECK(model.isShown("files"));
    CHECK(model.activeContainer(ShellArea::Primary)->id == "explorer");
    CHECK_FALSE(model.isAreaShown(ShellArea::Secondary));
    model.mergeContainer("explorer", "explorer", 0);
    CHECK(model.container("explorer"));
}

TEST_CASE("Floating views leave their container and come back to it")
{
    ShellModel model = ShellModel::defaults(kViews);
    model.floatView("outline", {10, 20, 310, 420});
    CHECK(model.isShown("outline"));
    CHECK(model.floatingViews().size() == 1);
    // Not a section of the explorer any more.
    CHECK(ShellModel::sections(*model.container("explorer"), {0, 0, 200, 400}, 24, 40, false).size() == 1);

    // Saved and loaded with its place.
    std::optional<ShellModel> back = ShellModel::fromJson(model.toJson());
    REQUIRE(back);
    back->normalise(kViews);
    const ShellView* outline = back->view("outline");
    REQUIRE(outline);
    CHECK(outline->floating);
    CHECK(outline->floatX == 10);
    CHECK(outline->floatHeight == 400);

    // Closed, it stays floating; shown again, it floats again.
    model.setOpen("outline", false);
    CHECK(model.floatingViews().empty());
    model.reveal("outline");
    CHECK(model.view("outline")->floating);
    model.dockView("outline");
    CHECK_FALSE(model.view("outline")->floating);
    CHECK(ShellModel::sections(*model.container("explorer"), {0, 0, 200, 400}, 24, 40, false).size() == 2);

    // A container whose only view floats leaves the bar, and the next one is in front.
    model.floatView("console", {0, 0, 100, 100});
    CHECK(model.activeContainer(ShellArea::Panel)->id == "problems");
    CHECK(model.container("console"));
    // Moved into a container, it docks.
    model.moveView("console", "problems", 0);
    CHECK_FALSE(model.view("console")->floating);
}
