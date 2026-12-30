#pragma once

#include "base/Json.h"
#include "base/Result.h"

#include <array>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Scenes: LVGL screens laid out in the scene editor (a port of the web app's src/scene/model.ts).
// A scene lives in a `<module>.py` project file whose first line is `# __scene__: <json>`,
// followed by the Python made from it (Codegen.h).
//
// A widget keeps its JSON object as the file has it: properties this version doesn't know stay,
// and the members keep their order, so a scene saved again reads the same in the web app.
namespace b2op::scene
{

using base::Json;

inline constexpr std::string_view kFormat = "b2op-scene";
inline constexpr int kVersion = 1;
inline constexpr std::string_view kHeaderPrefix = "# __scene__: ";
/// The hub's LCD (ST7735, landscape).
inline constexpr int kScreenWidth = 160;
inline constexpr int kScreenHeight = 128;

/// Every kind the web app knows, in its order (KIND_LABEL).
const std::vector<std::string>& sceneKinds();
bool isKnownKind(std::string_view kind);
bool isContainer(std::string_view kind);
/// Kinds that report events to `<module>.on(name, cb)`.
bool isEventKind(std::string_view kind);
/// What `<module>.on(name, cb)` passes to `cb`: "index", "text", "value".
std::vector<std::string> eventArgs(std::string_view kind);

/// LVGL label long modes, arc modes, bar modes, in LVGL's order.
inline constexpr std::array<std::string_view, 5> kLongModes = {"wrap", "dots", "scroll", "circular", "clip"};
inline constexpr std::array<std::string_view, 3> kArcModes = {"normal", "symmetrical", "reverse"};
inline constexpr std::array<std::string_view, 2> kBarModes = {"normal", "symmetrical"};
/// LVGL symbols usable as list item icons (lv.SYMBOL.<name>); "" for none.
const std::vector<std::string>& symbolNames();

/// One widget: its JSON object, with accessors that read it as the web app does.
struct SceneWidget
{
    Json json = Json::object();

    std::string kind() const { return text("kind"); }
    std::string name() const { return text("name"); }
    std::string uid() const { return text("uid"); }
    /// The container it sits in; none for the screen.
    std::optional<std::string> parent() const;
    double x() const { return numberOr("x", 0); }
    double y() const { return numberOr("y", 0); }
    double w() const { return numberOr("w", 0); }
    double h() const { return numberOr("h", 0); }

    /// The member is there (even as null): JavaScript's `!== undefined`.
    bool has(std::string_view key) const { return json.contains(key); }
    /// The member, or null.
    const Json& at(std::string_view key) const;
    /// Truthiness of the member, as JavaScript sees it.
    bool truthy(std::string_view key) const;
    std::optional<double> number(std::string_view key) const;
    double numberOr(std::string_view key, double fallback) const { return number(key).value_or(fallback); }
    std::optional<std::string> string(std::string_view key) const;
    std::string text(std::string_view key) const { return string(key).value_or(""); }
    /// A list of strings (other elements as JavaScript's String() writes them).
    std::vector<std::string> strings(std::string_view key) const;
};

struct SceneDoc
{
    /// Scene background, "#rrggbb".
    std::string bg = "#000000";
    std::vector<SceneWidget> widgets;

    const SceneWidget* find(std::string_view uid) const;
    SceneWidget* find(std::string_view uid);
};

SceneDoc emptyScene();

/// Reads the header's JSON as parseScene() does: sizes and uids that are missing are made, a
/// parent that doesn't exist is dropped. Fails with a translated message (scene.errors.*).
base::Result<SceneDoc> parseScene(std::string_view json);
/// JSON.stringify() of a scene as the web app writes it: format, version, bg, widgets.
std::string sceneJson(const SceneDoc& doc);

/// Content with a scene header: the scene, or nothing (with the problem) when the header is
/// broken; `body` is what follows the header line.
struct SplitScene
{
    std::optional<SceneDoc> doc;
    std::optional<base::Error> error;
    std::string_view body;
};
bool isSceneContent(std::string_view content);
SplitScene splitSceneHeader(std::string_view content);
std::string withSceneHeader(const SceneDoc& doc, std::string_view body);

/// Kind-specific defaults (size and options), in the app's language for texts.
Json defaultsFor(std::string_view kind);

// ── Names ───────────────────────────────────────────────────────────────────────────────────

/// Globals every generated scene module defines itself.
const std::set<std::string, std::less<>>& moduleNames();
/// Extra module globals a widget brings along (besides its own name).
std::vector<std::string> helperGlobals(std::string_view kind, std::string_view name);
bool isIdentifier(std::string_view name);
/// What is wrong with a widget name in `doc` (ignoring widget `uid`), as a translated text; empty
/// for nothing.
std::string nameProblem(std::string_view name, const SceneDoc& doc, std::string_view uid = {}, std::string_view kind = {});
/// What is wrong with a scene file name (without .py); empty for nothing.
std::string moduleNameProblem(std::string_view name);
/// `<kind>0`, `<kind>1`, …: the first one free in `doc`.
std::string uniqueName(std::string_view kind, const SceneDoc& doc);
/// A new widget with its defaults (a new uid, a free name).
SceneWidget makeWidget(std::string_view kind, double x, double y, const SceneDoc& doc, std::optional<std::string> parent = std::nullopt,
                       std::optional<int> tab = std::nullopt);

// ── Tree ────────────────────────────────────────────────────────────────────────────────────

/// Widgets of a container (or the screen), on a tab of a tab view if given.
std::vector<const SceneWidget*> childrenOf(const SceneDoc& doc, std::optional<std::string_view> parent, std::optional<int> tab = std::nullopt);
/// `uid` and everything inside it.
std::set<std::string> subtree(const SceneDoc& doc, std::string_view uid);
/// Widgets parents-first, in document (z-) order otherwise.
std::vector<const SceneWidget*> creationOrder(const SceneDoc& doc);

/// "#rrggbb" → "0xRRGGBB"; anything else gives `fallback`.
std::string hexColor(const Json& colour, std::string_view fallback = "0x000000");
/// Python module of a scene file: "scenes/menu.py" → "scenes.menu".
std::string moduleOfPath(std::string_view path);
/// The project file an image widget's `src` names, seen from scene file `scenePath`; none for
/// a path on the hub ("/sd/x.png") or one outside the project.
std::optional<std::string> resolveSceneSrc(std::string_view scenePath, std::string_view src);
/// `src` for project file `path` as seen from scene file `scenePath` ("images/a.png", "../logo.png").
std::string sceneSrcFor(std::string_view scenePath, std::string_view path);
/// How many points / bars a chart shows (at least 2).
double chartPointCount(const SceneWidget& w);
/// The start values a chart keeps: the last chartPointCount() ones.
std::vector<Json> chartStartValues(const SceneWidget& w);

/// JavaScript's Math.round(): halves go up.
double jsRound(double value);
/// A number as the generated Python writes it: Math.round(Number.isFinite(v) ? v : fallback).
double roundedOr(const Json& value, double fallback);

} // namespace b2op::scene
