#pragma once

#include "scene/Model.h"

#include <array>
#include <optional>
#include <utility>
#include <vector>

// Scene geometry: positions, drawn sizes, QR layout, bounds, rotation, lines and arcs (ports of
// src/scene/geometry.ts and src/geometry/rotation.ts).
namespace b2op::scene
{

struct Box
{
    double x = 0;
    double y = 0;
    double w = 0;
    double h = 0;
    bool operator==(const Box&) const = default;
};

struct Vec
{
    double x = 0;
    double y = 0;
    bool operator==(const Vec&) const = default;
};

using Point = std::array<double, 2>;

// ── Rotation ─────────────────────────────────────────────────────────────────────────────────

/// Angle in 0..359 (whole degrees).
double normAngle(double angle);
/// (x, y) turned clockwise by `deg` (y down).
Vec rotateVec(double x, double y, double deg);
/// Axis-aligned box around a box turned by `angle` about its centre.
Box rotatedBounds(const Box& box, double angle);
/// New x / y for a box resized from (w0, h0) to (w1, h1) so its turned top-left corner stays.
Vec keepTopLeft(double x, double y, double w0, double h0, double w1, double h1, double angle);
/// Distance of a point (relative to the centre, in the box's frame) from a w × h box.
double distToBox(double px, double py, double w, double h);

// ── Scene ────────────────────────────────────────────────────────────────────────────────────

/// Where a container's content starts (tab views draw their tab bar on top).
Vec contentOffset(const SceneWidget& w);
/// Screen position of a widget's top-left corner.
Vec absolutePos(const SceneDoc& doc, const SceneWidget& w);
Vec lineSize(const SceneWidget& w);

/// Byte capacity of QR versions 1..40 at error correction M (what LVGL uses).
extern const std::array<int, 40> kQrCapacityM;
struct QrLayout
{
    int modules = 0;
    int scale = 0;
    int px = 0;
};
/// The QR code LVGL draws for `text` in a box of `size`.
QrLayout qrLayout(std::string_view text, double size);

/// The size a widget really takes (lines and QR codes differ from w × h).
Vec drawnSize(const SceneWidget& w);
/// The area a widget is placed in: its parent's content area, or the screen.
Vec parentArea(const SceneDoc& doc, const SceneWidget& w);
/// Whole-widget rotation (0..359); lines have none.
double widgetAngle(const SceneWidget& w);
/// Sum of the rotations of the containers around a widget.
double ancestorAngle(const SceneDoc& doc, const SceneWidget& w);
/// Box the widget covers in its parent (drawn size, rotation applied).
Box coveredBox(const SceneWidget& w);
bool isOutside(const SceneDoc& doc, const SceneWidget& w);
/// Position that keeps the widget inside its parent / the screen, as far as it fits.
Vec clampedPos(const SceneDoc& doc, const SceneWidget& w);

/// A line's points.
std::vector<Point> points(const SceneWidget& w);
void setPoints(SceneWidget& w, const std::vector<Point>& points);
/// A line turned by `deg` about the centre of its points (rounded, then normalised).
SceneWidget rotateLine(SceneWidget w, double deg);
/// Points moved so the smallest x / y is 0, the position the other way.
SceneWidget normalizeLine(SceneWidget w);
/// A freehand stroke as few whole-pixel points.
std::vector<Point> simplifyPoints(const std::vector<Point>& points, double eps = 1);

/// Clockwise sweep from a0 to a1 as lv_draw_arc sees it.
double sweepOf(double a0, double a1);
struct Circle
{
    double cx = 0;
    double cy = 0;
    double r = 0;
};
/// Where lv_arc draws in a w × h box.
Circle lvArcCircle(double w, double h);
/// Arc width LVGL's default theme gives arcs and spinners on the hub.
inline constexpr int kLvArcWidth = 12;
struct Stretch
{
    double s = 0;
    double sx = 256;
    double sy = 256;
};
/// Arcs stretched to their box: a square of the smaller side, scaled (256 = 1×).
std::optional<Stretch> arcStretch(const SceneWidget& w);
/// Points of a line as drawn (a closed one ends at its first point).
std::vector<Point> linePoints(const SceneWidget& w);
/// Triangles filling a closed polygon, flat: x1, y1, x2, y2, x3, y3, …
std::vector<double> triangulate(const std::vector<Point>& points);
/// Visible window of a cropped arc, inside its box; none when nothing is cut off.
std::optional<Box> effectiveCrop(const SceneWidget& w);
/// The crop window after dragging edge 0..3 (left, top, right, bottom) by (dx, dy).
Box dragCropEdge(const SceneWidget& w, int edge, double dx, double dy);

} // namespace b2op::scene
