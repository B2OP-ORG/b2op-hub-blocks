#pragma once

#include "base/Json.h"
#include "base/Result.h"

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Remote controller layouts: the `.remote` project files (a port of the web app's
// src/remote/layout.ts). A layout is a canvas of widgets. Controls (slider, switch, button,
// joystick, text input) are values from the computer the program reads as `remote.<name>`;
// indicators (display, LED, gauge) show what the program sends. Controls and indicators share
// one set of ids and names, as on the hub.
//
// A widget keeps its JSON object as the web app holds it after reading (defaults first, then the
// file's members), so a layout written again is the web app's, byte for byte.
namespace b2op::remote
{

using base::Json;

inline constexpr std::string_view kExtension = ".remote";
inline constexpr std::string_view kDefaultFile = "controller.remote";
inline constexpr std::string_view kFormat = "b2op-remote";
inline constexpr int kVersion = 1;
/// Widgets snap to it while moved and resized.
inline constexpr int kGrid = 8;
/// Longest name in bytes (the protocol's).
inline constexpr std::size_t kMaxName = 32;

/// Every widget kind, controls first (the web app's KIND_LABEL order).
const std::vector<std::string>& widgetKinds();
bool isKnownKind(std::string_view kind);
bool isIndicator(std::string_view kind);
/// "control" or "indicator".
std::string roleOf(std::string_view kind);
bool isRemoteFile(std::string_view name);

/// The protocol's value types.
enum class ValueType : int
{
    Int = 0,
    Float = 1,
    Bool = 2,
    Str = 3,
};

struct Widget
{
    Json json = Json::object();

    std::string uid() const { return text("uid"); }
    std::string kind() const { return text("kind"); }
    std::string name() const { return text("name"); }
    int id() const { return static_cast<int>(numberOr("id", 0)); }
    double x() const { return numberOr("x", 0); }
    double y() const { return numberOr("y", 0); }
    double w() const { return numberOr("w", 0); }
    double h() const { return numberOr("h", 0); }
    /// Turned about the box's centre, clockwise (0..359).
    double angle() const { return numberOr("angle", 0); }

    bool has(std::string_view key) const { return json.contains(key); }
    const Json& at(std::string_view key) const;
    std::optional<double> number(std::string_view key) const;
    double numberOr(std::string_view key, double fallback) const { return number(key).value_or(fallback); }
    std::string text(std::string_view key) const;
};

struct Layout
{
    std::vector<Widget> widgets;
    /// Project files (entry paths) whose hubs get this controller; none or empty: every hub.
    std::vector<std::string> files;

    const Widget* find(std::string_view uid) const;
    Widget* find(std::string_view uid);
};

Layout emptyLayout();
/// The file's text: JSON.stringify(layout, null, 2) and a line break.
std::string serializeLayout(const Layout& layout);
/// Empty content is an empty layout. Fails with a translated message (scene.errors.badJson,
/// remote.errors.notLayout, remote.errors.newer).
base::Result<Layout> parseLayout(std::string_view content);
/// Kind-specific defaults: size and options.
Json defaultsFor(std::string_view kind);
/// Whether a hub running `entry` (unknown: none) gets this layout.
bool layoutAppliesTo(const Layout& layout, const std::optional<std::string>& entry);

// ── Symbols ──────────────────────────────────────────────────────────────────────────────

/// One remote name a layout defines.
struct Symbol
{
    std::string name;
    int id = 0;
    ValueType type = ValueType::Int;
    /// "control" or "indicator".
    std::string role;
    std::string kind;
    /// The file that defines it.
    std::string file;
    /// The widget that defines it.
    std::string uid;
    bool operator==(const Symbol&) const = default;
};

ValueType valueTypeOf(std::string_view valueType);
/// Joystick: `<name>_x`, `<name>_y`.
std::pair<std::string, std::string> joystickNames(std::string_view name);
std::vector<Symbol> widgetSymbols(const Widget& w, std::string_view file);
std::vector<Symbol> layoutSymbols(const Layout& layout, std::string_view file);

// ── Checks ───────────────────────────────────────────────────────────────────────────────

/// `remote.<name>` reads the control: an identifier, not a keyword or a name of the module.
bool isAttrName(std::string_view name);
/// What is wrong with a widget name, translated; empty for nothing.
std::string nameProblem(std::string_view name, std::string_view kind);
/// Names and ids used more than once.
struct Conflicts
{
    std::set<std::string> names;
    std::set<int> ids;
};
Conflicts symbolConflicts(const std::vector<Symbol>& symbols);
bool conflicted(const Conflicts& conflicts, const Symbol& symbol);
/// The smallest id (0..255) from `from` not used, or -1.
int freeId(const std::vector<int>& used, int from = 0);
/// `base`, else base2, base3, …
std::string uniqueSymbolName(const std::string& base, const std::set<std::string>& taken);

/// A new widget at (x, y) with a free name and id(s) among `symbols` (every symbol of the project).
Widget makeWidget(std::string_view kind, double x, double y, const std::vector<Symbol>& symbols, std::optional<std::string> name = std::nullopt);
/// Rounded to the grid; positions may be negative.
double snap(double v);
/// A spot below every widget, for widgets added from elsewhere.
std::pair<double, double> freeSpot(const Layout& layout);

// ── Values ───────────────────────────────────────────────────────────────────────────────

/// What a control starts at in run mode (bool, number or text).
Json initialValue(const Symbol& symbol, const Widget* widget);
/// What an indicator shows in preview mode, where no program sends anything; none for controls.
std::optional<Json> previewIndicatorValue(const Widget& w);
/// Where a widget's controls go when nobody holds them (springy sliders, buttons, joysticks),
/// by control name; empty for widgets that stay where they were put.
std::vector<std::pair<std::string, Json>> restValues(const Widget& w);

} // namespace b2op::remote
