// Edits of a scene: outline drag and drop (a port of tests/sceneReorder.spec.ts), adding,
// nudging, the clipboard and finding widgets on the screen.

#include "scene/Edit.h"

#include <doctest/doctest.h>

#include <cmath>

using namespace b2op;
using namespace b2op::scene;
using base::Json;

namespace
{

/// a, b on the screen; panel p at (40, 30) holding c at (5, 6).
SceneDoc reorderScene()
{
    SceneDoc doc = emptyScene();
    const auto add = [&](std::string_view kind, double x, double y, std::string uid, std::optional<std::string> parent = std::nullopt) {
        SceneWidget w = makeWidget(kind, x, y, doc, std::move(parent));
        w.json["uid"] = uid;
        doc.widgets.push_back(std::move(w));
        return &doc.widgets.back();
    };
    add("label", 1, 2, "a");
    add("label", 3, 4, "b");
    SceneWidget* p = add("panel", 40, 30, "p");
    p->json["w"] = 80;
    p->json["h"] = 60;
    add("label", 5, 6, "c", "p");
    return doc;
}

std::string order(const std::optional<SceneDoc>& doc)
{
    std::string out;
    if (doc)
        for (const SceneWidget& w : doc->widgets)
            out += w.uid();
    return out;
}

TreeDrop before(std::string uid)
{
    return {TreeDrop::At::Before, std::move(uid)};
}
TreeDrop after(std::string uid)
{
    return {TreeDrop::At::After, std::move(uid)};
}
TreeDrop into(std::string uid)
{
    return {TreeDrop::At::Into, std::move(uid)};
}

bool near(Vec a, Vec b)
{
    return std::abs(a.x - b.x) < 1e-9 && std::abs(a.y - b.y) < 1e-9;
}

} // namespace

TEST_CASE("scene outline reorder")
{
    SUBCASE("reorders siblings")
    {
        CHECK(order(moveWidget(reorderScene(), "b", before("a"))) == "bapc");
        CHECK(order(moveWidget(reorderScene(), "a", after("p"))) == "bpac");
        CHECK_FALSE(moveWidget(reorderScene(), "a", before("b")).has_value());
    }
    SUBCASE("moves into a container keeping the screen position")
    {
        const auto d = moveWidget(reorderScene(), "b", into("p"));
        REQUIRE(d);
        const SceneWidget* b = d->find("b");
        CHECK(b->parent() == "p");
        // Was at (3, 4) on screen; the panel starts at (40, 30) → clamped into it.
        CHECK(b->x() == 0);
        CHECK(b->y() == 0);
        CHECK(order(d) == "apcb");
    }
    SUBCASE("moves out of a container")
    {
        const auto d = moveWidget(reorderScene(), "c", before("a"));
        REQUIRE(d);
        const SceneWidget* c = d->find("c");
        CHECK_FALSE(c->parent().has_value());
        CHECK(c->x() == 45);
        CHECK(c->y() == 36);
        CHECK(order(d) == "cabp");
        // Whole numbers stay whole in the file.
        CHECK(c->at("x").is_number_integer());
    }
    SUBCASE("refuses drops into itself or its children")
    {
        const SceneDoc d = reorderScene();
        CHECK_FALSE(canDrop(d, "p", into("p")));
        CHECK_FALSE(canDrop(d, "p", before("c")));
        CHECK_FALSE(canDrop(d, "a", into("b"))); // not a container
        CHECK(canDrop(d, "c", into("")));
    }
}

TEST_CASE("scene changes")
{
    SceneDoc doc = reorderScene();
    SUBCASE("update merges and removes members, keeping their order")
    {
        const SceneDoc d = updateWidget(doc, "a", {{"text", "Hi"}, {"color", nullptr}, {"x", 9}});
        const SceneWidget* a = d.find("a");
        CHECK(a->text("text") == "Hi");
        CHECK_FALSE(a->has("color"));
        CHECK(a->x() == 9);
        CHECK(a->json.begin().key() == "uid");
    }
    SUBCASE("remove takes the contents of containers along")
    {
        CHECK(order(removeWidgets(doc, {"p", "a"})) == "b");
    }
    SUBCASE("nudge moves the outermost selected widgets only")
    {
        const SceneDoc d = nudge(doc, {"p", "c", "a"}, 2, -1);
        CHECK(d.find("p")->x() == 42);
        CHECK(d.find("c")->x() == 5);
        CHECK(d.find("a")->y() == 1);
    }
    SUBCASE("moveZ swaps siblings")
    {
        CHECK(order(moveZ(doc, "b", -1)) == "bapc");
        CHECK_FALSE(moveZ(doc, "a", -1).has_value());
        CHECK_FALSE(moveZ(doc, "c", 1).has_value());
    }
    SUBCASE("palette clicks go below the lowest sibling, into the selected container")
    {
        const std::string first = addDefault(doc, "led", nullptr);
        const SceneWidget* led = doc.find(first);
        CHECK(led->x() == 4);
        CHECK(led->y() == 30 + 60 + 4);
        const std::string inner = addDefault(doc, "label", doc.find("p"));
        CHECK(doc.find(inner)->parent() == "p");
        CHECK(doc.find(inner)->y() == 6 + 16 + 4);
    }
    SUBCASE("drops land in the container under the point")
    {
        const std::string uid = addAt(doc, "led", 50, 40, 2, 2);
        const SceneWidget* w = doc.find(uid);
        CHECK(w->parent() == "p");
        CHECK(w->x() == 8);
        CHECK(w->y() == 8);
        CHECK(containerAt(doc, 5, 5).parent == std::nullopt);
    }
}

TEST_CASE("scene clipboard")
{
    SceneDoc doc = reorderScene();
    const std::string text = copyWidgets(doc, {"p", "c"});
    const auto widgets = parseWidgets(text);
    REQUIRE(widgets);
    CHECK(widgets->size() == 2);
    CHECK_FALSE(parseWidgets("{\"format\":\"b2op-scene\"}").has_value());
    CHECK_FALSE(parseWidgets("not json").has_value());

    SUBCASE("paste on the screen: new uids and names, children follow, moved off the original")
    {
        const std::vector<std::string> top = pasteWidgets(doc, *widgets, Place{});
        REQUIRE(top.size() == 1);
        const SceneWidget* panel = doc.find(top[0]);
        CHECK(panel->name() == "panel1");
        CHECK(panel->x() == 48);
        CHECK(panel->y() == 38);
        const auto inner = childrenOf(doc, top[0]);
        REQUIRE(inner.size() == 1);
        CHECK(inner[0]->name() == "label3");
        CHECK(inner[0]->uid() != "c");
        CHECK(inner[0]->x() == 5);
    }
    SUBCASE("paste into a container, with a free name kept")
    {
        const auto label = parseWidgets(copyWidgets(doc, {"a"}));
        doc = removeWidgets(doc, {"a"});
        const std::vector<std::string> top = pasteWidgets(doc, *label, Place{std::string("p"), std::nullopt, 0, 0});
        REQUIRE(top.size() == 1);
        CHECK(doc.find(top[0])->name() == "label0");
        CHECK(doc.find(top[0])->parent() == "p");
    }
}

TEST_CASE("widgets on the screen")
{
    SceneDoc doc = reorderScene();
    const auto shown = [](const SceneWidget&) { return 0; };
    // c (label 80 × 16) is clipped by the panel (80 × 60 at 40, 30).
    CHECK(widgetAt(doc, {46, 37}, shown)->uid() == "c");
    CHECK(widgetAt(doc, {119, 40}, shown)->uid() == "c");
    CHECK(widgetAt(doc, {121, 40}, shown) == nullptr);
    CHECK(widgetAt(doc, {50, 80}, shown)->uid() == "p");
    CHECK(widgetAt(doc, {4, 5}, shown)->uid() == "b"); // on top of a
    CHECK(widgetAt(doc, {4, 5}, shown, [](const SceneWidget& w) { return w.uid() != "b"; })->uid() == "a");
    // Rotation about the box centre.
    doc.find("p")->json["angle"] = 90;
    const auto corners = screenCorners(doc, *doc.find("p"));
    CHECK(near(corners[0], {110, 20}));
    CHECK(near(toWidget(doc, *doc.find("c"), toScreen(doc, *doc.find("c"), {3, 4})), {3, 4}));
    CHECK(usageFor(*doc.find("a"), "menu") == "menu.label0.set_text(\"Hello\")");
}
