// Editing remote controller layouts: ports of tests/rotation.spec.ts (rotation maths, remote card
// contents) and the rules of src/ui/remote/bounds.ts, widgetUtils.ts and RemoteView.tsx; aligning
// and the clipboard are the desktop app's own.

#include "remote/Edit.h"

#include "project/Project.h"

#include <doctest/doctest.h>

#include <cmath>

using namespace b2op;
using namespace b2op::remote;

namespace
{

void close(double a, double b)
{
    CHECK(std::abs(a - b) < 1e-9);
}

Widget box(double x, double y, double w, double h, double angle = 0)
{
    Widget out = makeWidget("button", 0, 0, {});
    out.json.update({{"x", x}, {"y", y}, {"w", w}, {"h", h}});
    if (angle != 0)
        out.json["angle"] = angle;
    return out;
}

} // namespace

TEST_CASE("rotation maths (tests/rotation.spec.ts)")
{
    CHECK(normAngle(-90) == 270);
    CHECK(normAngle(360) == 0);
    CHECK(normAngle(725) == 5);
    const Vec r = rotateVec(1, 0, 90);
    close(r.x, 0);
    close(r.y, 1);
    const Box b = rotatedBounds(box(0, 0, 40, 20, 90));
    close(b.x, 10);
    close(b.y, -10);
    close(b.w, 20);
    close(b.h, 40);
    const auto corner = [](double x, double y, double w, double h, double a) {
        const Vec q = rotateVec(-w / 2, -h / 2, a);
        return Vec{x + w / 2 + q.x, y + h / 2 + q.y};
    };
    const Vec before = corner(10, 20, 40, 30, 37);
    const Vec p = keepTopLeft(10, 20, 40, 30, 70, 50, 37);
    const Vec after = corner(p.x, p.y, 70, 50, 37);
    close(after.x, before.x);
    close(after.y, before.y);
}

TEST_CASE("remote card contents turn back by the nearest quarter (tests/rotation.spec.ts)")
{
    const auto frame = [](double angle) {
        const Upright u = uprightFrame(box(0, 0, 240, 72, angle));
        return std::tuple{u.quarter, u.tilt, u.w, u.h};
    };
    CHECK(frame(0) == std::tuple{0, 0.0, 240.0, 72.0});
    CHECK(frame(90) == std::tuple{1, 0.0, 72.0, 240.0});
    CHECK(frame(180) == std::tuple{2, 0.0, 240.0, 72.0});
    CHECK(frame(300) == std::tuple{3, 30.0, 72.0, 240.0});
    CHECK(frame(30) == std::tuple{0, 30.0, 240.0, 72.0});
    CHECK(frame(60) == std::tuple{1, -30.0, 72.0, 240.0});
}

TEST_CASE("pointer positions go into the turned widget's own frame")
{
    const Widget w = box(100, 100, 200, 100, 90);
    // Turned a quarter clockwise: its own top-left corner is at the top-right on screen.
    const Vec tl = fromLocal(w, {0, 0});
    close(tl.x, 250);
    close(tl.y, 50);
    const Vec back = toLocal(w, tl);
    close(back.x, 0);
    close(back.y, 0);
    Layout l;
    l.widgets = {box(0, 0, 100, 100), w};
    CHECK(widgetAt(l, {240, 60})->uid() == w.uid());
    CHECK(widgetAt(l, {290, 60}) == nullptr); // inside the unturned box, outside the turned one
    CHECK(widgetAt(l, {10, 10})->uid() == l.widgets[0].uid());
}

TEST_CASE("the canvas grows past widgets that stick out (src/ui/remote/bounds.ts)")
{
    CHECK(canvasBounds({}, 800, 600) == Bounds{0, 0, 800, 600});
    CHECK(canvasBounds({box(10, 10, 100, 50)}, 800, 600) == Bounds{0, 0, 800, 600});
    // Within kMargin of the right edge: grows.
    CHECK(canvasBounds({box(700, 10, 90, 50)}, 800, 600) == Bounds{0, 0, 790 + kExtra, 600});
    CHECK(canvasBounds({box(-16, -8.5, 100, 50)}, 800, 600) == Bounds{-16 - kExtra, -9 - kExtra, 800, 600});
}

TEST_CASE("values: quantized sliders and how widgets show them (widgetUtils.ts)")
{
    CHECK(quantize(13.4, -100, 100, 5, false) == 15);
    CHECK(quantize(500, -100, 100, 1, false) == 100);
    CHECK(quantize(0.123456789, 0, 1, 0, true) == 0.123457);
    CHECK(formatValue(std::nullopt, true) == "—");
    CHECK(formatValue(Json(true), false) == "True");
    CHECK(formatValue(Json("hi"), false) == "hi");
    CHECK(formatValue(Json(2.6), false) == "3");
    CHECK(formatValue(Json(5), true) == "5.0");
    CHECK(formatValue(Json(1.23456), true) == "1.23");
    CHECK(numberOf(Json(true)) == 1);
    CHECK(numberOf(Json("x"), 7) == 7);
    CHECK(isVertical(72, 240));
    CHECK_FALSE(isVertical(240, 72));
}

TEST_CASE("moving, resizing, aligning and fitting")
{
    Layout l;
    l.widgets = {box(0, 0, 128, 64), box(200, 40, 128, 64)};
    const std::string a = l.widgets[0].uid();
    const std::string b = l.widgets[1].uid();
    // Moves snap each widget to the grid.
    const Layout m = moved(l, {a, b}, 13, -3);
    CHECK(m.widgets[0].x() == 16);
    CHECK(m.widgets[0].y() == 0);
    CHECK(m.widgets[1].x() == 216);
    CHECK(m.widgets[1].y() == 40);
    // Resizing: on the grid, never smaller than the minimum; turned, the top-left corner stays.
    const Widget r = resized(l.widgets[0], 21, -100);
    CHECK(r.w() == 152);
    CHECK(r.h() == kMinH);
    const Widget t = box(0, 0, 128, 64, 90);
    const Widget rt = resized(t, 0, 40); // down on screen = wider in its own frame
    CHECK(rt.w() == 168);
    CHECK(rt.h() == 64);
    const Vec c0 = fromLocal(t, {0, 0});
    const Vec c1 = fromLocal(rt, {0, 0});
    CHECK(std::abs(c0.x - c1.x) <= 0.5);
    CHECK(std::abs(c0.y - c1.y) <= 0.5);
    // Aligning lines up the covered boxes.
    CHECK(aligned(l, {a, b}, Align::Right).widgets[0].x() == 200);
    CHECK(aligned(l, {a, b}, Align::Top).widgets[1].y() == 0);
    CHECK(aligned(l, {a, b}, Align::Middle).widgets[0].y() == 20);
    CHECK(aligned(l, {a}, Align::Left).widgets[1].x() == 200); // one widget: nothing to line up with
    // Fit: the group starts kMargin from the top-left.
    l.widgets[0].json["x"] = -40;
    Vec extent;
    const std::optional<Layout> f = fitted(l, &extent);
    REQUIRE(f);
    CHECK(f->widgets[0].x() == kMargin);
    CHECK(f->widgets[1].x() == 200 + 40 + kMargin);
    CHECK(extent == Vec{328 + 40 + 2 * kMargin, 104 + 2 * kMargin - 0});
    CHECK_FALSE(fitted(*f).has_value());
    // The palette adds below everything.
    CHECK(addSpot(l) == Vec{16, 104 + 16});
}

TEST_CASE("copy and paste give new uids, names and ids where taken")
{
    Layout l = emptyLayout();
    l.widgets.push_back(makeWidget("slider", 0, 0, {}));
    l.widgets.push_back(makeWidget("joystick", 0, 80, layoutSymbols(l, kDefaultFile)));
    const std::string text = copyWidgets(l, {l.widgets[0].uid(), l.widgets[1].uid()});
    CHECK(text.starts_with(R"({"format":"b2op-remote-widgets")"));
    const auto widgets = parseWidgets(text);
    REQUIRE(widgets);
    REQUIRE(widgets->size() == 2);
    const std::vector<std::string> added = pasteWidgets(l, *widgets, layoutSymbols(l, kDefaultFile), kDefaultFile);
    REQUIRE(added.size() == 2);
    REQUIRE(l.widgets.size() == 4);
    CHECK(l.widgets[2].uid() == added[0]);
    CHECK(l.widgets[2].uid() != l.widgets[0].uid());
    CHECK(l.widgets[2].name() == "speed2");
    CHECK(l.widgets[3].name() == "stick2");
    CHECK(l.widgets[2].x() == 16);
    CHECK(l.widgets[3].y() == 96);
    const Conflicts c = symbolConflicts(layoutSymbols(l, kDefaultFile));
    CHECK(c.names.empty());
    CHECK(c.ids.empty());
    CHECK_FALSE(parseWidgets("{}").has_value());
    CHECK_FALSE(parseWidgets("not json").has_value());
}

TEST_CASE("project symbols and how programs use widgets")
{
    Layout l = emptyLayout();
    l.widgets.push_back(makeWidget("joystick", 0, 0, {}));
    l.widgets.push_back(makeWidget("gauge", 0, 0, layoutSymbols(l, "a.remote")));
    const std::vector<project::ProjectFile> files = {{"a.remote", serializeLayout(l), false}, {"b.remote", "{", false}, {"main.py", "x", false}};
    const std::vector<Symbol> syms = projectSymbols(files);
    REQUIRE(syms.size() == 3);
    CHECK(syms[0].file == "a.remote");
    CHECK(widgetUsage(l.widgets[0], "a.remote") == "remote.stick_x\nremote.stick_y\nremote.send(0, value)  # set it\nremote.send(1, value)  # set it");
    CHECK(widgetUsage(l.widgets[1], "a.remote") == "remote.create_message(2, \"level\", remote.FLOAT)\nremote.send(2, value)");
    CHECK(layoutUsage(l) == "import remote\nremote.stick_x  # read a control\nremote.send(2, value)  # update level");
}
