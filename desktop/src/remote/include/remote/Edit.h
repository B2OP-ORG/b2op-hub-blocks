#pragma once

#include "remote/Layout.h"

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace b2op::project
{
struct ProjectFile;
}

// Editing remote controller layouts: the geometry of turned widgets, the canvas area, moving,
// resizing, aligning and the clipboard. Rules of the web app's src/geometry/rotation.ts,
// src/ui/remote/bounds.ts, widgetUtils.ts and RemoteView.tsx; aligning, several widgets at once
// and the clipboard are the desktop app's own.
namespace b2op::remote
{

/// Smallest widget, in layout units (px at 100 %).
inline constexpr double kMinW = 64;
inline constexpr double kMinH = 48;
/// Widgets this close to the home view's right / bottom edge still count as inside.
inline constexpr double kMargin = kGrid * 2;
/// Room added past a widget that sticks out of the home view.
inline constexpr double kExtra = kGrid * 30;

struct Vec
{
    double x = 0;
    double y = 0;
    bool operator==(const Vec&) const = default;
};
struct Box
{
    double x = 0;
    double y = 0;
    double w = 0;
    double h = 0;
    bool operator==(const Box&) const = default;
};

/// Angle in 0..359, whole degrees.
double normAngle(double a);
/// (x, y) turned clockwise by `deg` (y down).
Vec rotateVec(double x, double y, double deg);
/// The axis-aligned box a turned widget covers.
Box rotatedBounds(const Widget& w);
/// New x / y for a box resized from (w0, h0) to (w1, h1) so its turned top-left corner stays.
Vec keepTopLeft(double x, double y, double w0, double h0, double w1, double h1, double angle);
/// A point of the layout in the widget's own frame (0, 0: its top-left corner, not turned).
Vec toLocal(const Widget& w, Vec p);
/// A point of the widget's own frame in the layout.
Vec fromLocal(const Widget& w, Vec local);
/// The topmost widget at a point of the layout (the last one drawn), or none.
const Widget* widgetAt(const Layout& layout, Vec p);

/// How a turned card lays out its contents: they turn back by the nearest quarter turn
/// (`quarter`, 0..3) so that text stays upright, in a box `w` × `h` (swapped on odd quarters);
/// `tilt` is what is left of the turn on screen, -45..45°.
struct Upright
{
    int quarter = 0;
    double tilt = 0;
    double w = 0;
    double h = 0;
};
Upright uprightFrame(const Widget& w);
/// A slider or switch in a card this size runs bottom to top.
bool isVertical(double w, double h);
/// A slider's value snapped to its step, range and type.
double quantize(double raw, double min, double max, double step, bool isFloat);
/// A number from a value (bools 1 / 0), else `fallback`.
double numberOf(const Json& v, double fallback = 0);
/// A value as a widget shows it ("—" for none).
std::string formatValue(const std::optional<Json>& v, bool isFloat);

/// The canvas area in layout units: the home view (0, 0 and the visible size) grown by kExtra
/// past any widget that sticks out.
struct Bounds
{
    double left = 0;
    double top = 0;
    double right = 0;
    double bottom = 0;
    bool operator==(const Bounds&) const = default;
};
Bounds canvasBounds(const std::vector<Widget>& widgets, double viewW, double viewH);

// ── Changes ──────────────────────────────────────────────────────────────────────────────

/// `patch` merged into the widget; null members are removed.
Widget patched(Widget w, const Json& patch);
/// Each widget of `uids` moved by (dx, dy), snapped to the grid.
Layout moved(Layout layout, const std::set<std::string>& uids, double dx, double dy);
/// The widget resized by its bottom-right handle dragged by (dx, dy) on screen (layout units):
/// in its own frame, on the grid, the turned top-left corner staying.
Widget resized(const Widget& o, double dx, double dy);

enum class Align
{
    Left,
    Centre,
    Right,
    Top,
    Middle,
    Bottom,
};
/// The widgets' covered boxes lined up with the outermost one (or the middle of them all).
Layout aligned(Layout layout, const std::set<std::string>& uids, Align align);

/// Every widget moved so that the group starts kMargin from the top-left; none when nothing
/// moves. `extent` gets the size the widgets then cover with the margin.
std::optional<Layout> fitted(const Layout& layout, Vec* extent = nullptr);
/// Where the palette puts a new widget: at the left, below every widget.
Vec addSpot(const Layout& layout);

/// Every remote name of the project's `.remote` files (broken files are skipped).
std::vector<Symbol> projectSymbols(const std::vector<project::ProjectFile>& files);

// ── Clipboard ────────────────────────────────────────────────────────────────────────────

/// The widgets as clipboard text: {"format": "b2op-remote-widgets", "widgets": […]}.
std::string copyWidgets(const Layout& layout, const std::set<std::string>& uids);
std::optional<std::vector<Widget>> parseWidgets(std::string_view text);
/// Adds copies `offset` units further, with new uids and, where taken in `symbols` (the
/// project's), new names and ids. Returns the new uids.
std::vector<std::string> pasteWidgets(Layout& layout, const std::vector<Widget>& widgets, std::vector<Symbol> symbols, std::string_view file,
                                      double offset = kGrid * 2);

// ── Python ───────────────────────────────────────────────────────────────────────────────

/// How a program uses a widget (RemoteProperties.tsx).
std::string widgetUsage(const Widget& w, std::string_view file);
/// How a program uses the layout (LayoutProperties.tsx).
std::string layoutUsage(const Layout& layout);

} // namespace b2op::remote
