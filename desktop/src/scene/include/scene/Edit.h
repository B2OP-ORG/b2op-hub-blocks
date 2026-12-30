#pragma once

#include "scene/Geometry.h"
#include "scene/Model.h"

#include <array>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Edits of a scene, as the scene editor makes them (ports of src/scene/reorder.ts and
// src/ui/scene/sceneOps.ts), plus what the desktop editor adds: several widgets at once, the
// clipboard, finding widgets on the screen.
namespace b2op::scene
{

// ── Outline drag and drop ────────────────────────────────────────────────────────────────

/// Where to drop: before / after a widget (as its sibling), or last inside a container (none =
/// the screen).
struct TreeDrop
{
    enum class At
    {
        Before,
        After,
        Into,
    };
    At at = At::Into;
    /// The widget before / after which, or the container (empty = the screen).
    std::string uid;
};

/// Can `uid` be dropped there? Not onto / into itself or its own children.
bool canDrop(const SceneDoc& doc, std::string_view uid, const TreeDrop& drop);
/// Moves widget `uid` with everything inside it. On a new parent / tab it keeps its place on the
/// screen, as far as it fits. Nothing when the drop isn't possible or changes nothing.
std::optional<SceneDoc> moveWidget(const SceneDoc& doc, std::string_view uid, const TreeDrop& drop);

// ── Changes ──────────────────────────────────────────────────────────────────────────────

/// Writes a number as the web app does: whole numbers without a fraction.
void setNumber(SceneWidget& w, std::string_view key, double value);
/// Merges `patch` (an object) into widget `uid`; null members are removed.
SceneDoc updateWidget(SceneDoc doc, std::string_view uid, const Json& patch);
/// Deletes the widgets and everything inside them.
SceneDoc removeWidgets(SceneDoc doc, const std::set<std::string>& uids);
/// The selected widgets without those inside another selected one.
std::set<std::string> outermost(const SceneDoc& doc, const std::set<std::string>& uids);
/// Moves the widgets (the outermost of them) by whole pixels in their parents.
SceneDoc nudge(SceneDoc doc, const std::set<std::string>& uids, double dx, double dy);
/// Swaps a widget with its previous (-1) or next (1) sibling: draw and focus order.
std::optional<SceneDoc> moveZ(const SceneDoc& doc, std::string_view uid, int direction);

/// A container's content area under a screen point, or the screen; x / y inside it.
struct Place
{
    std::optional<std::string> parent;
    std::optional<int> tab;
    double x = 0;
    double y = 0;
};
/// The deepest container whose content contains screen point (x, y).
Place containerAt(const SceneDoc& doc, double x, double y);
/// Adds a new widget; `clamp` keeps it inside the parent / screen as far as it fits. Returns its uid.
std::string addWidget(SceneDoc& doc, std::string_view kind, double x, double y, std::optional<std::string> parent = std::nullopt,
                      std::optional<int> tab = std::nullopt, bool clamp = true);
/// Palette click: into the selected container (or the screen), below the lowest sibling if it fits.
std::string addDefault(SceneDoc& doc, std::string_view kind, const SceneWidget* selected);
/// Palette drop: top-left (offX, offY) up-left of screen point (px, py), in the container under it.
std::string addAt(SceneDoc& doc, std::string_view kind, double px, double py, double offX = 0, double offY = 0);

// ── Drawing ──────────────────────────────────────────────────────────────────────────────

/// A finished drawing, in screen coordinates: a line through points (closed: back to the first),
/// or a box for a rectangle, an ellipse or an arc stroke.
struct DrawResult
{
    std::string kind;
    std::vector<Point> points;
    bool closed = false;
    Box box;
};
/// Adds the drawn widget in the container under its top-left corner; returns its uid.
std::string addShape(SceneDoc& doc, const DrawResult& drawn);
/// The point `b` snapped to a multiple of 45° around `a`.
Point snap45(Point a, Point b);
/// The box from `a` to `b`; `square` makes it square.
Box boxOf(Point a, Point b, bool square);

/// The angle while the rotate handle is dragged (the web app's dragAngle): the start angle `a0`
/// plus how far the pointer turned around the centre, snapped to `near` degrees while the pointer
/// is within `distance` screen pixels of the widget, else to `far`. `pivot`: the press relative to
/// the centre, `dx` / `dy`: the travel since (screen-aligned, LCD pixels); `frame`: rotation of the
/// containers; `scale`: screen pixels per LCD pixel.
struct RotateSnap
{
    double near = 15;
    double far = 1;
    double distance = 80;
};
double dragAngle(double a0, Vec pivot, double dx, double dy, double frame, double w, double h, double scale, const RotateSnap& snap);

// ── Clipboard ────────────────────────────────────────────────────────────────────────────

/// The widgets (with everything inside them) as clipboard text: {"format": "b2op-scene-widgets", …}.
std::string copyWidgets(const SceneDoc& doc, const std::set<std::string>& uids);
/// The widgets of clipboard text, or nothing when it holds none.
std::optional<std::vector<SceneWidget>> parseWidgets(std::string_view text);
/// Puts copied widgets into `target` (a container or the screen; the tab of a tab view): new
/// uids, free names, moved by `offset` until no widget of the same kind sits exactly there.
/// Returns the uids of the outermost new widgets.
std::vector<std::string> pasteWidgets(SceneDoc& doc, const std::vector<SceneWidget>& widgets, const Place& target, double offset = 8);

// ── Screen ───────────────────────────────────────────────────────────────────────────────

/// The tab a tab view shows.
using ShownTab = std::function<int(const SceneWidget& tabview)>;
/// The widget's box (drawn size) in screen coordinates: its four corners, rotations applied
/// (top-left, top-right, bottom-right, bottom-left).
std::array<Vec, 4> screenCorners(const SceneDoc& doc, const SceneWidget& w);
/// A screen point in the widget's own box (0, 0 = its top-left), rotations undone.
Vec toWidget(const SceneDoc& doc, const SceneWidget& w, Vec screen);
/// A point of the widget's own box on the screen.
Vec toScreen(const SceneDoc& doc, const SceneWidget& w, Vec local);
/// Widgets in drawing order: each container before its children, later siblings on top. Only
/// the shown tab of a tab view.
std::vector<const SceneWidget*> paintOrder(const SceneDoc& doc, const ShownTab& shownTab);
/// The topmost widget at a screen point that `pickable` accepts (containers clip their
/// children), or null.
const SceneWidget* widgetAt(const SceneDoc& doc, Vec screen, const ShownTab& shownTab,
                            const std::function<bool(const SceneWidget&)>& pickable = {});

/// Example Python for a widget (the "In Python" box of its properties).
std::string usageFor(const SceneWidget& w, std::string_view module);

} // namespace b2op::scene
