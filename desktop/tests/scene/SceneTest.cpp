// Scenes: the model, geometry and generated Python. The golden file comes from the web app
// (npm run export-desktop): each case is a scene header as a file has it, the scene parseScene()
// reads from it and the Python sceneToPython() writes. The C++ port must give the same bytes.
// The other tests are ports of tests/scene.spec.ts and tests/rotation.spec.ts.

#include "scene/Codegen.h"
#include "scene/Geometry.h"
#include "scene/Model.h"

#include "base/Files.h"
#include "i18n/Translations.h"

#include <doctest/doctest.h>

#include <cmath>
#include <regex>

using namespace b2op;
using namespace b2op::scene;
using base::Json;

namespace
{

const bool translations = [] {
    i18n::setTranslations(i18n::Translations::load(std::filesystem::path(B2OP_SOURCE_DIR) / "data" / "generated" / "i18n").value());
    return true;
}();

/// "line N: expected … got …" for the first line that differs.
std::string firstDifference(const std::string& expected, const std::string& actual)
{
    std::size_t line = 1;
    std::size_t i = 0;
    while (i < expected.size() && i < actual.size() && expected[i] == actual[i])
    {
        if (expected[i] == '\n')
            ++line;
        ++i;
    }
    const auto lineAt = [](const std::string& s, std::size_t at) {
        const std::size_t start = s.rfind('\n', at == 0 ? 0 : at - 1);
        const std::size_t from = start == std::string::npos ? 0 : start + 1;
        return s.substr(from, s.find('\n', from) - from);
    };
    return "line " + std::to_string(line) + ":\n  expected: " + lineAt(expected, i) + "\n  actual:   " + lineAt(actual, i);
}

SceneDoc docWith(std::initializer_list<std::string_view> kinds)
{
    SceneDoc doc = emptyScene();
    for (std::string_view k : kinds)
        doc.widgets.push_back(makeWidget(k, 0, 0, doc));
    return doc;
}

SceneDoc docWithAll()
{
    SceneDoc doc = emptyScene();
    for (const std::string& k : sceneKinds())
        doc.widgets.push_back(makeWidget(k, 0, 0, doc));
    return doc;
}

SceneWidget widget(Json json)
{
    return SceneWidget{std::move(json)};
}

/// One widget of `kind` with `patch` merged in (null removes a member), as Python.
std::string one(Json patch, std::string_view kind)
{
    SceneDoc doc = docWith({kind});
    for (auto& [k, v] : patch.items())
    {
        if (v.is_null())
            doc.widgets[0].json.erase(k);
        else
            doc.widgets[0].json[k] = v;
    }
    return sceneToPython(doc, "s");
}

bool contains(const std::string& s, std::string_view part)
{
    return s.find(part) != std::string::npos;
}

bool matches(const std::string& s, const std::string& pattern)
{
    return std::regex_search(s, std::regex(pattern, std::regex::multiline));
}

void close(double a, double b)
{
    CHECK(std::abs(a - b) < 1e-9);
}

} // namespace

TEST_CASE("scenes read and generate Python as the web app does")
{
    const Json golden = base::readJsonFile(std::filesystem::path(B2OP_TEST_DATA) / "golden" / "scenes.json").value();
    REQUIRE(golden["cases"].size() > 50);
    for (const Json& c : golden["cases"])
    {
        CAPTURE(c["name"].get<std::string>());
        const auto parsed = parseScene(c["header"].get<std::string>());
        if (c["doc"].is_null())
        {
            CHECK_FALSE(parsed.has_value());
            continue;
        }
        REQUIRE(parsed.has_value());
        // Widgets of unknown kinds stay here (the web app drops them); they make no Python.
        SceneDoc known = *parsed;
        std::erase_if(known.widgets, [](const SceneWidget& w) { return !isKnownKind(w.kind()); });
        CHECK(sceneJson(known) == c["doc"].get<std::string>());
        const std::string expected = c["python"].get<std::string>();
        const std::string actual = sceneToPython(*parsed, c["module"].get<std::string>());
        if (actual != expected)
            FAIL_CHECK(firstDifference(expected, actual));
    }
}

TEST_CASE("widgets of a newer version stay in the file")
{
    const std::string header = R"({"format":"b2op-scene","version":1,"bg":"#000000","widgets":[{"uid":"c","kind":"from_the_future","name":"z","x":1,"y":1,"w":5,"h":5,"glow":3}]})";
    const auto doc = parseScene(header);
    REQUIRE(doc.has_value());
    REQUIRE(doc->widgets.size() == 1);
    CHECK(sceneJson(*doc) == header);
    CHECK_FALSE(contains(sceneToPython(*doc, "s"), "from_the_future"));
}

TEST_CASE("scene model")
{
    SUBCASE("round-trips through the file header")
    {
        const SceneDoc doc = docWith({"label", "list"});
        const std::string body = sceneToPython(doc, "menu");
        const std::string content = withSceneHeader(doc, body);
        CHECK(content.starts_with(kHeaderPrefix));
        const SplitScene split = splitSceneHeader(content);
        CHECK_FALSE(split.error.has_value());
        REQUIRE(split.doc.has_value());
        CHECK(sceneJson(*split.doc) == sceneJson(doc));
        CHECK(split.body == body);
    }
    SUBCASE("reports a broken header and drops dangling parents")
    {
        CHECK(splitSceneHeader(std::string(kHeaderPrefix) + "{oops\nx = 1\n").error.has_value());
        const auto doc = parseScene(R"({"format":"b2op-scene","version":1,"bg":"#000000","widgets":[{"kind":"label","name":"l","parent":"missing","x":1,"y":2,"w":3,"h":4}]})");
        REQUIRE(doc.has_value());
        REQUIRE(doc->widgets.size() == 1);
        CHECK_FALSE(doc->widgets[0].parent().has_value());
        // Absent options stay absent (= LVGL default), they aren't refilled from the kind defaults.
        CHECK_FALSE(doc->widgets[0].has("text"));
        CHECK(doc->widgets[0].w() == 3);
        CHECK_FALSE(doc->widgets[0].uid().empty());
    }
    SUBCASE("names widgets label0, label1, … and validates names")
    {
        const SceneDoc doc = docWith({"label", "label", "button"});
        CHECK(doc.widgets[0].name() == "label0");
        CHECK(doc.widgets[1].name() == "label1");
        CHECK(doc.widgets[2].name() == "button0");
        CHECK(uniqueName("label", doc) == "label2");
        CHECK(contains(nameProblem("label0", doc), "already"));
        CHECK(contains(nameProblem("show", doc), "scene module"));
        CHECK(contains(nameProblem("button0_label", doc), "already"));
        CHECK(contains(nameProblem("2x", doc), "letters"));
        CHECK(contains(nameProblem("_x", doc), "letters"));
        CHECK(nameProblem("title", doc).empty());
        CHECK(contains(moduleNameProblem("lvgl"), "built-in"));
        CHECK(moduleNameProblem("menu").empty());
    }
    SUBCASE("computes absolute positions through containers")
    {
        SceneDoc doc = emptyScene();
        doc.widgets.push_back(makeWidget("tabview", 0, 0, doc));
        const std::string tv = doc.widgets[0].uid();
        doc.widgets.push_back(makeWidget("label", 5, 6, doc, tv, 1));
        CHECK(absolutePos(doc, doc.widgets[1]) == Vec{5, 6 + doc.widgets[0].numberOr("barSize", 20)});
    }
    SUBCASE("resolves image paths relative to the scene")
    {
        CHECK(resolveSceneSrc("scenes/menu.py", "images/a.png") == "scenes/images/a.png");
        CHECK(resolveSceneSrc("menu.py", "images/a.png") == "images/a.png");
        CHECK(resolveSceneSrc("scenes/menu.py", "../logo.png") == "logo.png");
        CHECK_FALSE(resolveSceneSrc("menu.py", "../logo.png").has_value());
        CHECK_FALSE(resolveSceneSrc("menu.py", "/sd/x.png").has_value());
        CHECK(sceneSrcFor("scenes/menu.py", "scenes/images/a.png") == "images/a.png");
        CHECK(sceneSrcFor("scenes/menu.py", "logo.png") == "../logo.png");
        CHECK(sceneSrcFor("menu.py", "images/a.png") == "images/a.png");
    }
    SUBCASE("module of a scene file")
    {
        CHECK(moduleOfPath("scenes/menu.py") == "scenes.menu");
        CHECK(moduleOfPath("menu.py") == "menu");
    }
}

TEST_CASE("scene bounds")
{
    SceneDoc doc = emptyScene();
    SceneWidget w = makeWidget("label", 300, 10, doc);
    doc.widgets.push_back(w);
    CHECK(isOutside(doc, w));
    CHECK(clampedPos(doc, w) == Vec{160 - w.w(), 10});
    SceneWidget back = w;
    const Vec p = clampedPos(doc, w);
    back.json["x"] = p.x;
    back.json["y"] = p.y;
    CHECK_FALSE(isOutside(doc, back));
    doc.widgets.push_back(makeWidget("panel", 0, 0, doc));
    const SceneWidget& panel = doc.widgets.back();
    const SceneWidget child = makeWidget("led", 100, 0, doc, panel.uid());
    CHECK(isOutside(doc, child));
    CHECK(clampedPos(doc, child).x == panel.w() - child.w());
}

TEST_CASE("QR codes and charts")
{
    SUBCASE("matches LVGL's module count and draws whole modules only")
    {
        const QrLayout a = qrLayout("hi", 64);
        CHECK(a.modules == 21);
        CHECK(a.scale == 3);
        CHECK(a.px == 63);
        const QrLayout b = qrLayout("https://example.com", 64);
        CHECK(b.modules == 29);
        CHECK(b.scale == 2);
        CHECK(b.px == 58);
        SceneDoc doc = emptyScene();
        SceneWidget qr = makeWidget("qrcode", 0, 0, doc);
        qr.json["text"] = "hi";
        qr.json["w"] = 64;
        qr.json["h"] = 64;
        CHECK(drawnSize(qr) == Vec{63, 63});
        doc.widgets.push_back(qr);
        const std::string py = sceneToPython(doc, "s");
        CHECK(contains(py, R"(_qr["qrcode0"] = (qrcode0, 64))"));
        CHECK(contains(py, R"(set_qr("qrcode0", "hi"))"));
        CHECK(contains(py, "qr.set_size((17 + 4 * v) * scale)"));
    }
    SUBCASE("sets a chart's point count and keeps the newest start values")
    {
        const std::string py = one({{"values", {1, 2, 3, 4}}, {"pointCount", 3}}, "chart");
        CHECK(contains(py, "chart0.set_point_count(3)"));
        CHECK(contains(py, "for _v in [2, 3, 4]:"));
        CHECK(contains(one({{"values", {1, 2, 3, 4}}, {"pointCount", nullptr}}, "chart"), "chart0.set_point_count(4)"));
    }
}

TEST_CASE("scene codegen")
{
    const SceneDoc all = docWithAll();
    const std::string py = sceneToPython(all, "menu");

    SUBCASE("never restarts LVGL and indents with 4 spaces")
    {
        CHECK_FALSE(contains(py, "hub.lcd.init"));
        CHECK_FALSE(contains(py, "\t"));
        std::size_t start = 0;
        while (start < py.size())
        {
            const std::size_t end = py.find('\n', start);
            const std::string line = py.substr(start, end - start);
            const std::size_t indent = line.find_first_not_of(' ');
            CHECK((indent == std::string::npos || indent % 4 == 0));
            start = end == std::string::npos ? py.size() : end + 1;
        }
        CHECK(matches(py, "^import lvgl as lv$"));
        CHECK_FALSE(matches(py, "^import hub"));
    }
    SUBCASE("builds the scene hidden in a full-screen container")
    {
        CHECK(contains(py, "root = lv.obj(lv.screen_active())"));
        CHECK(contains(py, "root.set_size(160, 128)"));
        CHECK(contains(py, "root.add_flag(lv.obj.FLAG.HIDDEN)"));
        CHECK(contains(py, "group = lv.group_create()"));
        CHECK(contains(py, "group.set_default()\n    if group.get_focused() is None:\n        group.focus_next()"));
    }
    SUBCASE("creates every widget kind as a module global")
    {
        for (const SceneWidget& w : all.widgets)
            CHECK(matches(py, "^" + w.name() + " = lv\\."));
        CHECK(contains(py, "button0_label = lv.label(button0)"));
        CHECK(contains(py, R"(list0_buttons = _fill_list(list0, "list0", ["Start", "Settings", "About"], ["PLAY", "SETTINGS", ""]))"));
        CHECK(contains(py, R"(roller0.set_options("One\nTwo\nThree", 0))"));
        CHECK(contains(py, "chart0_series = chart0.add_series("));
    }
    SUBCASE("puts focusable widgets in the scene group and wires events")
    {
        for (const char* n : {"button0", "roller0", "dropdown0", "slider0", "checkbox0", "switch0", "scrollbox0"})
            CHECK(contains(py, std::string("group.add_obj(") + n + ")"));
        CHECK_FALSE(contains(py, "group.add_obj(label0)"));
        CHECK(contains(py, R"(button0.add_event_cb(lambda e: _emit("button0"), lv.EVENT.CLICKED, None))"));
        CHECK(contains(py, R"(slider0.add_event_cb(lambda e: _emit("slider0", slider0.get_value()), lv.EVENT.VALUE_CHANGED, None))"));
        CHECK(contains(py, "elif name == \"roller0\":\n        roller0.set_options"));
    }
    SUBCASE("creates children in their container (tab pages too)")
    {
        SceneDoc doc = emptyScene();
        doc.widgets.push_back(makeWidget("tabview", 0, 0, doc));
        doc.widgets.push_back(makeWidget("panel", 0, 0, doc, doc.widgets[0].uid(), 1));
        doc.widgets.insert(doc.widgets.begin(), makeWidget("label", 1, 1, doc, doc.widgets[1].uid()));
        const std::string out = sceneToPython(doc, "s");
        CHECK(contains(out, "panel0 = lv.obj(tabview0_tabs[1])"));
        CHECK(contains(out, "label0 = lv.label(panel0)"));
        CHECK(out.find("panel0 = lv.obj") < out.find("label0 = lv.label"));
    }
}

TEST_CASE("scene shapes and styles")
{
    SUBCASE("keeps cleared defaults cleared across a reload")
    {
        SceneDoc doc = docWith({"rect", "label"});
        doc.widgets[0].json.erase("bg");
        doc.widgets[1].json.erase("color");
        const SceneDoc back = *splitSceneHeader(withSceneHeader(doc, "")).doc;
        CHECK_FALSE(back.widgets[0].has("bg"));
        CHECK_FALSE(back.widgets[1].has("color"));
        CHECK(contains(sceneToPython(back, "s"), "rect0.set_style_bg_opa(lv.OPA.TRANSP, 0)"));
        Json raw = Json::parse(sceneJson(doc));
        raw["widgets"][0].erase("w");
        CHECK(parseScene(raw.dump())->widgets[0].w() == 40);
    }
    SUBCASE("draws rectangles, circles and arc strokes with plain LVGL objects")
    {
        const std::string rect = one(Json::object(), "rect");
        CHECK(contains(rect, "rect0 = lv.obj(root)"));
        CHECK(contains(rect, "rect0.remove_flag(lv.obj.FLAG.SCROLLABLE)"));
        CHECK(contains(rect, "rect0.set_style_bg_color(lv.color_hex(0x2196F3), 0)"));
        CHECK(contains(one({{"bg", nullptr}}, "rect"), "rect0.set_style_bg_opa(lv.OPA.TRANSP, 0)"));
        CHECK(contains(one(Json::object(), "ellipse"), "ellipse0.set_style_radius(lv.RADIUS_CIRCLE, 0)"));
        const std::string arc = one({{"w", 60}, {"h", 20}}, "arcline");
        CHECK(contains(arc, "arcline0 = lv.arc(root)"));
        CHECK(contains(arc, "arcline0.set_size(20, 20)"));
        CHECK(contains(arc, "arcline0.set_style_transform_scale_x(768, 0)"));
        CHECK_FALSE(contains(arc, "transform_scale_y"));
        CHECK(contains(arc, "arcline0.set_bg_angles(180, 0)"));
        CHECK(contains(arc, "arcline0.set_style_arc_opa(lv.OPA.TRANSP, lv.PART.INDICATOR)"));
        CHECK(contains(arc, "arcline0.set_style_arc_color(lv.color_hex(0xFFFFFF), 0)"));
        CHECK(contains(one({{"w", 60}, {"h", 30}}, "arc"), "arc0.set_size(60, 30)"));
        CHECK(contains(one({{"w", 60}, {"h", 30}, {"stretch", true}}, "arc"), "arc0.set_style_transform_scale_x(512, 0)"));
    }
    SUBCASE("sets arc angles, mode, track colour and rounding")
    {
        const std::string py = one({{"startAngle", 180}, {"endAngle", 0}, {"arcMode", "symmetrical"}, {"bg", "#112233"}, {"rounded", false}}, "arc");
        CHECK(contains(py, "arc0.set_bg_angles(180, 0)"));
        CHECK(contains(py, "arc0.set_mode(1)  # symmetrical"));
        CHECK(contains(py, "arc0.set_style_arc_color(lv.color_hex(0x112233), 0)"));
        CHECK(contains(py, "arc0.set_style_arc_rounded(False, lv.PART.INDICATOR)"));
        CHECK_FALSE(matches(one(Json::object(), "arc"), "set_bg_angles|set_mode|set_rotation"));
    }
    SUBCASE("styles lines, bars, spinners, text and opacity")
    {
        const std::string line = one({{"dashWidth", 4}, {"dashGap", 2}, {"rounded", false}}, "line");
        CHECK(contains(line, "line0.set_style_line_dash_width(4, 0)"));
        CHECK(contains(line, "line0.set_style_line_dash_gap(2, 0)"));
        CHECK(contains(line, "line0.set_style_line_rounded(False, 0)"));
        CHECK(contains(one({{"barMode", "symmetrical"}}, "bar"), "bar0.set_mode(1)  # symmetrical"));
        CHECK(contains(one({{"spinTime", 2000}, {"spinArc", 90}}, "spinner"), "spinner0.set_anim_params(2000, 90)"));
        const std::string label = one({{"letterSpace", 2}, {"lineSpace", 3}, {"opacity", 50}}, "label");
        CHECK(contains(label, "label0.set_style_text_letter_space(2, 0)"));
        CHECK(contains(label, "label0.set_style_text_line_space(3, 0)"));
        CHECK(contains(label, "label0.set_style_opa(128, 0)"));
        CHECK_FALSE(contains(one({{"opacity", 100}}, "label"), "set_style_opa"));
    }
    SUBCASE("follows lv_draw_arc's angle rules and stretches with transforms")
    {
        CHECK(sweepOf(180, 0) == 180);
        CHECK(sweepOf(0, 360) == 360);
        CHECK(sweepOf(90, 90) == 0);
        const auto a = arcStretch(widget({{"kind", "arcline"}, {"w", 40}, {"h", 40}}));
        REQUIRE(a.has_value());
        CHECK(a->s == 40);
        CHECK(a->sx == 256);
        CHECK(a->sy == 256);
        const auto b = arcStretch(widget({{"kind", "arcline"}, {"w", 30}, {"h", 45}}));
        REQUIRE(b.has_value());
        CHECK(b->s == 30);
        CHECK(b->sy == 384);
        CHECK_FALSE(arcStretch(widget({{"kind", "arc"}, {"w", 30}, {"h", 45}})).has_value());
    }
    SUBCASE("closes and fills lines with triangles")
    {
        const std::vector<Point> square = {{0, 0}, {10, 0}, {10, 10}, {0, 10}};
        CHECK(triangulate(square).size() == 12);
        const std::vector<double> t = triangulate({{0, 0}, {20, 0}, {20, 20}, {10, 5}, {0, 20}});
        CHECK(t.size() == 18);
        double area = 0;
        for (std::size_t i = 0; i + 5 < t.size(); i += 6)
            area += std::abs((t[i + 2] - t[i]) * (t[i + 5] - t[i + 1]) - (t[i + 4] - t[i]) * (t[i + 3] - t[i + 1])) / 2;
        CHECK(area == 250);
        const Json pts = {{0, 0}, {10, 0}, {10, 10}, {0, 10}};
        const std::string py = one({{"points", pts}, {"closed", true}, {"bg", "#ff0000"}}, "line");
        CHECK(contains(py, R"(line0_points = [{"x": 0, "y": 0}, {"x": 10, "y": 0}, {"x": 10, "y": 10}, {"x": 0, "y": 10}, {"x": 0, "y": 0}])"));
        CHECK(matches(py, R"(^line0_tris = \((\d+, ){11}\d+\)$)"));
        CHECK(contains(py, "line0.add_event_cb(lambda e: _fill_tris(e, line0_tris, lv.color_hex(0xFF0000)), lv.EVENT.DRAW_MAIN_BEGIN, None)"));
        CHECK(contains(py, "def _fill_tris(e, tris, color):"));
        CHECK_FALSE(contains(one({{"points", pts}, {"closed", true}}, "line"), "_fill_tris"));
    }
    SUBCASE("puts lv_arc circles in the top-left corner of their box")
    {
        const Circle a = lvArcCircle(100, 41);
        CHECK(a.cx == 20);
        CHECK(a.cy == 20);
        CHECK(a.r == 20);
        const Circle b = lvArcCircle(30, 80);
        CHECK(b.cx == 15);
        CHECK(b.r == 15);
    }
    SUBCASE("crops arcs with a clipping container")
    {
        SceneDoc doc = docWith({"arc"});
        doc.widgets[0].json.update({{"x", 10}, {"y", 20}, {"w", 60}, {"h", 60}, {"crop", {{"x", 0}, {"y", 0}, {"w", 60}, {"h", 30}}}});
        const std::string py = sceneToPython(doc, "s");
        CHECK(contains(py, "arc0_clip = lv.obj(root)"));
        CHECK(contains(py, "arc0_clip.set_pos(10, 20)"));
        CHECK(contains(py, "arc0_clip.set_size(60, 30)"));
        CHECK(contains(py, "arc0 = lv.arc(arc0_clip)"));
        CHECK(contains(py, "arc0.set_pos(0, 0)"));
        CHECK(py.find("arc0_clip = lv.obj") < py.find("arc0 = lv.arc"));
        CHECK_FALSE(effectiveCrop(widget({{"kind", "arc"}, {"w", 60}, {"h", 60}, {"crop", {{"x", 0}, {"y", 0}, {"w", 60}, {"h", 60}}}})).has_value());
        CHECK(effectiveCrop(widget({{"kind", "arc"}, {"w", 60}, {"h", 60}, {"crop", {{"x", 50}, {"y", -5}, {"w", 30}, {"h", 10}}}})) == Box{50, 0, 10, 10});
        CHECK(dragCropEdge(widget({{"kind", "arc"}, {"w", 60}, {"h", 60}, {"crop", {{"x", 0}, {"y", 0}, {"w", 60}, {"h", 30}}}}), 3, 0, 100) == Box{0, 0, 60, 60});
        CHECK(nameProblem("arc0_clip", doc) == "Another widget already uses this name.");
    }
    SUBCASE("keeps line points at the origin and simplifies pen strokes")
    {
        const SceneWidget n = normalizeLine(widget({{"x", 10}, {"y", 10}, {"points", {{-5, 2}, {5, -3}}}}));
        CHECK(n.x() == 5);
        CHECK(n.y() == 7);
        CHECK(points(n) == std::vector<Point>{{0, 5}, {10, 0}});
        const SceneWidget w = widget({{"x", 1}, {"y", 2}, {"points", {{0, 0}, {3, 4}}}});
        CHECK(normalizeLine(w).json == w.json);
        std::vector<Point> stroke;
        for (int i = 0; i < 21; ++i)
            stroke.push_back({static_cast<double>(i), i < 10 ? 0 : i - 10 + 0.2});
        const std::vector<Point> s = simplifyPoints(stroke, 0.8);
        CHECK(s.front() == Point{0, 0});
        CHECK(s.back() == Point{20, 10});
        CHECK(s.size() <= 4);
    }
}

TEST_CASE("rotation maths")
{
    CHECK(normAngle(-90) == 270);
    CHECK(normAngle(360) == 0);
    CHECK(normAngle(725) == 5);
    const Vec r = rotateVec(1, 0, 90);
    close(r.x, 0);
    close(r.y, 1);
    const Box b = rotatedBounds({0, 0, 40, 20}, 90);
    close(b.x, 10);
    close(b.y, -10);
    close(b.w, 20);
    close(b.h, 40);
    const auto corner = [](double x, double y, double w, double h, double a) {
        const Vec v = rotateVec(-w / 2, -h / 2, a);
        return Vec{x + w / 2 + v.x, y + h / 2 + v.y};
    };
    const Vec before = corner(10, 20, 40, 30, 37);
    const Vec p = keepTopLeft(10, 20, 40, 30, 70, 50, 37);
    const Vec after = corner(p.x, p.y, 70, 50, 37);
    close(after.x, before.x);
    close(after.y, before.y);
    CHECK(distToBox(0, 0, 10, 10) == 0);
    CHECK(distToBox(8, 0, 10, 10) == 3);
}

TEST_CASE("scene rotation")
{
    SUBCASE("rotates lines by turning their points")
    {
        SceneDoc doc = emptyScene();
        SceneWidget line = makeWidget("line", 10, 10, doc);
        line.json["points"] = {{0, 0}, {20, 0}};
        const SceneWidget r = rotateLine(line, 90);
        CHECK(points(r) == std::vector<Point>{{0, 0}, {0, 20}});
        CHECK(r.x() == 20);
        CHECK(r.y() == 0);
        CHECK(widgetAngle(widget({{"kind", "line"}, {"angle", 45}})) == 0);
    }
    SUBCASE("uses the rotated box for the outside check and clamping")
    {
        const SceneDoc doc = emptyScene();
        SceneWidget w = makeWidget("panel", 0, 0, doc);
        w.json.update({{"w", 100}, {"h", 10}, {"angle", 90}});
        CHECK_FALSE(isOutside(doc, w));
        CHECK(clampedPos(doc, w) == Vec{0, 45});
    }
    SUBCASE("emits LVGL rotation around the centre")
    {
        SceneDoc doc = emptyScene();
        doc.widgets.push_back(makeWidget("label", 5, 5, doc));
        const std::string plain = sceneToPython(doc, "s");
        CHECK_FALSE(contains(plain, "transform_rotation"));
        doc.widgets[0].json["angle"] = 45;
        const std::string py = sceneToPython(doc, "s");
        CHECK(contains(py, "set_style_transform_pivot_x(lv.pct(50), 0)"));
        CHECK(contains(py, "set_style_transform_rotation(450, 0)"));
    }
    SUBCASE("rotates a stretched arc around its box centre")
    {
        SceneDoc doc = emptyScene();
        doc.widgets.push_back(makeWidget("arcline", 10, 20, doc));
        doc.widgets[0].json.update({{"w", 60}, {"h", 40}, {"angle", 90}});
        const std::string py = sceneToPython(doc, "s");
        CHECK(contains(py, "set_pos(20, 20)"));
        CHECK(contains(py, "set_style_transform_pivot_x(20, 0)"));
        CHECK(contains(py, "set_style_transform_rotation(900, 0)"));
    }
    SUBCASE("rotates a cropped arc's clip container about the arc centre")
    {
        SceneDoc doc = emptyScene();
        doc.widgets.push_back(makeWidget("arc", 0, 0, doc));
        doc.widgets[0].json.update({{"w", 60}, {"h", 60}, {"crop", {{"x", 10}, {"y", 0}, {"w", 50}, {"h", 30}}}, {"angle", 30}});
        const std::string py = sceneToPython(doc, "s");
        CHECK(contains(py, "arc0_clip.set_style_transform_pivot_x(20, 0)"));
        CHECK(contains(py, "arc0_clip.set_style_transform_pivot_y(30, 0)"));
        CHECK(contains(py, "arc0_clip.set_style_transform_rotation(300, 0)"));
    }
}
