#include "scene/Model.h"

#include "base/JsValue.h"
#include "i18n/Translations.h"
#include "project/Project.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace b2op::scene
{

using i18n::tr;

namespace
{

bool truthyJson(const Json& v)
{
    if (v.is_null())
        return false;
    if (v.is_boolean())
        return v.get<bool>();
    if (v.is_number())
    {
        const double d = v.get<double>();
        return d != 0 && !std::isnan(d);
    }
    if (v.is_string())
        return !v.get<std::string>().empty();
    return true;
}

const std::set<std::string, std::less<>> kPyKeywords = {
    "False", "None", "True", "and", "as", "assert", "async", "await", "break", "class", "continue", "def", "del",
    "elif", "else", "except", "finally", "for", "from", "global", "if", "import", "in", "is", "lambda", "nonlocal",
    "not", "or", "pass", "raise", "return", "try", "while", "with", "yield",
};

} // namespace

double jsRound(double value)
{
    return std::floor(value + 0.5);
}

double roundedOr(const Json& value, double fallback)
{
    const double n = value.is_number() ? value.get<double>() : NAN;
    return jsRound(std::isfinite(n) ? n : fallback);
}

const std::vector<std::string>& sceneKinds()
{
    static const std::vector<std::string> kinds = {
        "label", "panel", "line", "bar", "arc", "led", "spinner", "image", "qrcode", "chart", "scale", "table", "textarea",
        "button", "list", "roller", "dropdown", "slider", "checkbox", "switch", "scrollbox", "tabview", "rect", "ellipse", "arcline",
    };
    return kinds;
}

bool isKnownKind(std::string_view kind)
{
    const auto& kinds = sceneKinds();
    return std::ranges::find(kinds, kind) != kinds.end();
}

bool isContainer(std::string_view kind)
{
    return kind == "panel" || kind == "scrollbox" || kind == "tabview";
}

bool isEventKind(std::string_view kind)
{
    static const std::set<std::string, std::less<>> kinds = {"button", "list", "roller", "dropdown", "slider", "checkbox", "switch", "tabview"};
    return kinds.contains(kind);
}

std::vector<std::string> eventArgs(std::string_view kind)
{
    if (kind == "list" || kind == "roller" || kind == "dropdown" || kind == "tabview")
        return {"index", "text"};
    if (kind == "slider" || kind == "checkbox" || kind == "switch")
        return {"value"};
    return {};
}

const std::vector<std::string>& symbolNames()
{
    static const std::vector<std::string> names = {
        "", "PLAY", "PAUSE", "STOP", "PREV", "NEXT", "LEFT", "RIGHT", "UP", "DOWN", "OK", "CLOSE", "PLUS", "MINUS",
        "SETTINGS", "HOME", "POWER", "REFRESH", "LIST", "EDIT", "TRASH", "SAVE", "FILE", "DIRECTORY", "IMAGE", "AUDIO",
        "VIDEO", "VOLUME_MAX", "MUTE", "BELL", "WARNING", "CHARGE", "BATTERY_FULL", "BLUETOOTH", "WIFI", "USB", "GPS",
        "EYE_OPEN", "LOOP", "SHUFFLE", "BULLET",
    };
    return names;
}

// ── Widget ───────────────────────────────────────────────────────────────────────────────────

std::optional<std::string> SceneWidget::parent() const
{
    const Json& p = at("parent");
    if (!truthyJson(p) || !p.is_string())
        return std::nullopt;
    return p.get<std::string>();
}

const Json& SceneWidget::at(std::string_view key) const
{
    static const Json null;
    const auto it = json.find(key);
    return it == json.end() ? null : *it;
}

bool SceneWidget::truthy(std::string_view key) const
{
    return truthyJson(at(key));
}

std::optional<double> SceneWidget::number(std::string_view key) const
{
    const Json& v = at(key);
    return v.is_number() ? std::optional(v.get<double>()) : std::nullopt;
}

std::optional<std::string> SceneWidget::string(std::string_view key) const
{
    const Json& v = at(key);
    return v.is_string() ? std::optional(v.get<std::string>()) : std::nullopt;
}

std::vector<std::string> SceneWidget::strings(std::string_view key) const
{
    std::vector<std::string> out;
    const Json& v = at(key);
    if (v.is_array())
        for (const Json& item : v)
            out.push_back(item.is_null() ? std::string() : base::jsString(item));
    return out;
}

const SceneWidget* SceneDoc::find(std::string_view uid) const
{
    for (const SceneWidget& w : widgets)
        if (w.uid() == uid)
            return &w;
    return nullptr;
}

SceneWidget* SceneDoc::find(std::string_view uid)
{
    for (SceneWidget& w : widgets)
        if (w.uid() == uid)
            return &w;
    return nullptr;
}

SceneDoc emptyScene()
{
    return {};
}

// ── Reading and writing ──────────────────────────────────────────────────────────────────────

base::Result<SceneDoc> parseScene(std::string_view json)
{
    auto parsed = base::parseJson(json);
    if (!parsed)
        return base::fail("scene.errors.badJson", parsed.error().detail, {{"error", parsed.error().detail}});
    const Json& r = *parsed;
    if (!r.is_object() || r.value("format", Json()) != kFormat || !r.contains("widgets") || !r["widgets"].is_array())
        return base::fail("scene.errors.notScene", "not a scene");
    if (r.contains("version") && r["version"].is_number() && r["version"].get<double>() > kVersion)
        return base::fail("scene.errors.newer", "newer scene format", {{"version", base::jsString(r["version"])}});
    SceneDoc doc;
    doc.bg = r.contains("bg") && r["bg"].is_string() ? r["bg"].get<std::string>() : "#000000";
    for (const Json& raw : r["widgets"])
    {
        // Widgets of kinds this version doesn't know are kept (the web app drops them).
        if (!raw.is_object() || !raw.contains("kind") || !raw["kind"].is_string() || !raw.contains("name") || !raw["name"].is_string())
            continue;
        SceneWidget w{raw};
        // Only a missing position or size gets a default: every other member left out means
        // "LVGL's default" and stays left out.
        const Json defaults = defaultsFor(w.kind());
        const auto number = [&](const char* key, double fallback) { return raw.contains(key) && raw[key].is_number() ? raw[key] : Json(fallback); };
        w.json["x"] = number("x", 0);
        w.json["y"] = number("y", 0);
        w.json["w"] = number("w", defaults.contains("w") ? defaults["w"].get<double>() : 10);
        w.json["h"] = number("h", defaults.contains("h") ? defaults["h"].get<double>() : 10);
        if (!(raw.contains("uid") && raw["uid"].is_string() && !raw["uid"].get<std::string>().empty()))
            w.json["uid"] = project::newId();
        else
            w.json["uid"] = raw["uid"];
        for (const char* key : {"x", "y", "w", "h"})
            if (w.json[key].is_number_float() && std::trunc(w.json[key].get<double>()) == w.json[key].get<double>() && std::abs(w.json[key].get<double>()) < 9e15)
                w.json[key] = static_cast<std::int64_t>(w.json[key].get<double>());
        doc.widgets.push_back(std::move(w));
    }
    // A parent deleted by hand-editing: the widget sits on the screen.
    std::set<std::string> uids;
    for (const SceneWidget& w : doc.widgets)
        uids.insert(w.uid());
    for (SceneWidget& w : doc.widgets)
        if (const auto p = w.parent(); w.json.contains("parent") && truthyJson(w.json["parent"]) && (!p || !uids.contains(*p)))
            w.json.erase("parent");
    return doc;
}

std::string sceneJson(const SceneDoc& doc)
{
    Json out = Json::object();
    out["format"] = kFormat;
    out["version"] = kVersion;
    out["bg"] = doc.bg;
    out["widgets"] = Json::array();
    for (const SceneWidget& w : doc.widgets)
        out["widgets"].push_back(w.json);
    return out.dump(-1, ' ', false, Json::error_handler_t::replace);
}

bool isSceneContent(std::string_view content)
{
    return content.starts_with(kHeaderPrefix);
}

SplitScene splitSceneHeader(std::string_view content)
{
    SplitScene out;
    if (!isSceneContent(content))
    {
        out.body = content;
        return out;
    }
    const std::size_t nl = content.find('\n');
    std::string_view header = nl == std::string_view::npos ? content : content.substr(0, nl);
    if (header.ends_with('\r'))
        header.remove_suffix(1);
    out.body = nl == std::string_view::npos ? std::string_view() : content.substr(nl + 1);
    auto doc = parseScene(header.substr(kHeaderPrefix.size()));
    if (doc)
        out.doc = std::move(*doc);
    else
        out.error = doc.error();
    return out;
}

std::string withSceneHeader(const SceneDoc& doc, std::string_view body)
{
    return std::string(kHeaderPrefix) + sceneJson(doc) + "\n" + std::string(body);
}

Json defaultsFor(std::string_view kind)
{
    const auto t = [](const char* key) { return Json(std::string(tr(key))); };
    if (kind == "label")
        return {{"w", 80}, {"h", 16}, {"text", t("scene.defaults.text")}, {"color", "#ffffff"}};
    if (kind == "panel")
        return {{"w", 60}, {"h", 40}, {"bg", "#2196f3"}, {"radius", 4}, {"border", 0}};
    if (kind == "line")
        return {{"w", 60}, {"h", 20}, {"points", Json::array({Json::array({0, 0}), Json::array({60, 20})})}, {"width", 2}, {"color", "#ffffff"}};
    if (kind == "bar")
        return {{"w", 100}, {"h", 10}, {"min", 0}, {"max", 100}, {"value", 50}};
    if (kind == "arc")
        return {{"w", 60}, {"h", 60}, {"min", 0}, {"max", 100}, {"value", 50}, {"width", 6}};
    if (kind == "led")
        return {{"w", 16}, {"h", 16}, {"color", "#ff0000"}, {"checked", true}};
    if (kind == "spinner")
        return {{"w", 32}, {"h", 32}, {"width", 4}};
    if (kind == "image")
        return {{"w", 32}, {"h", 32}, {"src", "image.png"}};
    if (kind == "qrcode")
        return {{"w", 64}, {"h", 64}, {"text", "https://example.com"}};
    if (kind == "chart")
        return {{"w", 120}, {"h", 60}, {"min", 0}, {"max", 100}, {"values", Json::array({10, 40, 30, 70, 50})}, {"chartType", "line"}, {"pointCount", 5}};
    if (kind == "scale")
        return {{"w", 120}, {"h", 24}, {"min", 0}, {"max", 100}, {"ticks", 11}, {"majorEvery", 5}};
    if (kind == "table")
        return {{"w", 140}, {"h", 60}, {"cells", Json::array({Json::array({"A", "1"}), Json::array({"B", "2"})})}};
    if (kind == "textarea")
        return {{"w", 140}, {"h", 48}, {"text", t("scene.defaults.textarea")}};
    if (kind == "button")
        return {{"w", 60}, {"h", 24}, {"text", "OK"}};
    if (kind == "list")
        return {{"w", 120},
                {"h", 80},
                {"items", Json::array({t("scene.defaults.listStart"), t("scene.defaults.listSettings"), t("scene.defaults.listAbout")})},
                {"icons", Json::array({"PLAY", "SETTINGS", ""})}};
    if (kind == "roller")
        return {{"w", 80}, {"h", 60}, {"items", Json::array({t("scene.defaults.one"), t("scene.defaults.two"), t("scene.defaults.three")})}, {"value", 0}};
    if (kind == "dropdown")
        return {{"w", 100}, {"h", 24}, {"items", Json::array({t("scene.defaults.low"), t("scene.defaults.medium"), t("scene.defaults.high")})}, {"value", 0}};
    if (kind == "slider")
        return {{"w", 100}, {"h", 8}, {"min", 0}, {"max", 100}, {"value", 50}};
    if (kind == "checkbox")
        return {{"w", 80}, {"h", 20}, {"text", t("scene.defaults.checkbox")}, {"checked", false}};
    if (kind == "switch")
        return {{"w", 40}, {"h", 20}, {"checked", false}};
    if (kind == "scrollbox")
        return {{"w", 120}, {"h", 80}, {"border", 1}};
    if (kind == "tabview")
        return {{"w", 160},
                {"h", 128},
                {"items", Json::array({std::string(tr("scene.defaults.tabN", {{"n", 1}})), std::string(tr("scene.defaults.tabN", {{"n", 2}}))})},
                {"value", 0},
                {"barSize", 20}};
    if (kind == "rect")
        return {{"w", 40}, {"h", 24}, {"bg", "#2196f3"}, {"border", 0}, {"radius", 0}};
    if (kind == "ellipse")
        return {{"w", 32}, {"h", 32}, {"bg", "#2196f3"}, {"border", 0}};
    if (kind == "arcline")
        return {{"w", 48}, {"h", 48}, {"startAngle", 180}, {"endAngle", 0}, {"width", 3}, {"color", "#ffffff"}};
    return Json::object();
}

// ── Names ────────────────────────────────────────────────────────────────────────────────────

const std::set<std::string, std::less<>>& moduleNames()
{
    static const std::set<std::string, std::less<>> names = {"lv", "root", "group", "show", "hide", "is_shown", "on", "set_items",
                                                              "selected_index", "selected_text", "set_qr"};
    return names;
}

std::vector<std::string> helperGlobals(std::string_view kind, std::string_view name)
{
    const std::string n(name);
    if (kind == "button")
        return {n + "_label"};
    if (kind == "chart")
        return {n + "_series"};
    if (kind == "image")
        return {n + "_dsc"};
    if (kind == "tabview")
        return {n + "_tabs"};
    if (kind == "line")
        return {n + "_points", n + "_tris"};
    if (kind == "arcline" || kind == "arc")
        return {n + "_clip"};
    if (kind == "list")
        return {n + "_buttons"};
    return {};
}

bool isIdentifier(std::string_view name)
{
    if (name.empty() || std::isdigit(static_cast<unsigned char>(name[0])))
        return false;
    for (char c : name)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_') || static_cast<unsigned char>(c) >= 0x80)
            return false;
    return !kPyKeywords.contains(name);
}

std::string nameProblem(std::string_view name, const SceneDoc& doc, std::string_view uid, std::string_view kind)
{
    if (name.empty())
        return tr("scene.errors.nameEmpty");
    if (!isIdentifier(name) || name.starts_with('_'))
        return tr("scene.errors.nameWidgetChars");
    if (moduleNames().contains(name))
        return tr("scene.errors.nameModuleUses", {{"name", std::string(name)}});
    std::set<std::string, std::less<>> taken(moduleNames().begin(), moduleNames().end());
    for (const SceneWidget& w : doc.widgets)
    {
        if (!uid.empty() && w.uid() == uid)
            continue;
        taken.insert(w.name());
        for (const std::string& h : helperGlobals(w.kind(), w.name()))
            taken.insert(h);
    }
    if (taken.contains(name))
        return tr("scene.errors.nameTaken");
    if (!kind.empty())
        for (const std::string& h : helperGlobals(kind, name))
            if (taken.contains(h))
                return tr("scene.errors.nameHelperClash");
    return {};
}

std::string moduleNameProblem(std::string_view name)
{
    if (name.empty())
        return tr("scene.errors.nameEmpty");
    if (!isIdentifier(name))
        return tr("scene.errors.nameModuleChars");
    static const std::set<std::string, std::less<>> builtin = {"hub", "lpf2", "lvgl", "remote", "time", "sys", "math", "main"};
    if (builtin.contains(name))
        return tr("scene.errors.nameHidesBuiltin", {{"name", std::string(name)}});
    return {};
}

std::string uniqueName(std::string_view kind, const SceneDoc& doc)
{
    for (int n = 0;; ++n)
    {
        const std::string name = std::string(kind) + std::to_string(n);
        if (nameProblem(name, doc, {}, kind).empty())
            return name;
    }
}

SceneWidget makeWidget(std::string_view kind, double x, double y, const SceneDoc& doc, std::optional<std::string> parent, std::optional<int> tab)
{
    SceneWidget w;
    w.json["uid"] = project::newId();
    w.json["kind"] = std::string(kind);
    w.json["name"] = uniqueName(kind, doc);
    w.json["x"] = base::jsonNumber(jsRound(x));
    w.json["y"] = base::jsonNumber(jsRound(y));
    w.json["w"] = 0;
    w.json["h"] = 0;
    for (const auto& [key, value] : defaultsFor(kind).items())
        w.json[key] = value;
    if (parent)
        w.json["parent"] = *parent;
    if (tab)
        w.json["tab"] = *tab;
    return w;
}

// ── Tree ─────────────────────────────────────────────────────────────────────────────────────

std::vector<const SceneWidget*> childrenOf(const SceneDoc& doc, std::optional<std::string_view> parent, std::optional<int> tab)
{
    std::vector<const SceneWidget*> out;
    for (const SceneWidget& w : doc.widgets)
    {
        const auto p = w.parent();
        if ((p.has_value() != parent.has_value()) || (p && *p != *parent))
            continue;
        if (tab && w.numberOr("tab", 0) != *tab)
            continue;
        out.push_back(&w);
    }
    return out;
}

std::set<std::string> subtree(const SceneDoc& doc, std::string_view uid)
{
    std::set<std::string> out{std::string(uid)};
    for (bool grew = true; grew;)
    {
        grew = false;
        for (const SceneWidget& w : doc.widgets)
            if (const auto p = w.parent(); p && out.contains(*p) && !out.contains(w.uid()))
            {
                out.insert(w.uid());
                grew = true;
            }
    }
    return out;
}

std::vector<const SceneWidget*> creationOrder(const SceneDoc& doc)
{
    std::vector<const SceneWidget*> out;
    std::set<std::string> visited;
    const std::function<void(const std::optional<std::string>&)> visit = [&](const std::optional<std::string>& parent) {
        // A loop of parents (hand-edited) would never end: each container once.
        if (parent && !visited.insert(*parent).second)
            return;
        for (const SceneWidget& w : doc.widgets)
            if (w.parent() == parent)
            {
                out.push_back(&w);
                if (isContainer(w.kind()))
                    visit(w.uid());
            }
    };
    visit(std::nullopt);
    return out;
}

std::string hexColor(const Json& colour, std::string_view fallback)
{
    // /^#?([0-9a-f]{6})$/i on the value as a string
    std::string c = colour.is_null() ? std::string() : base::jsString(colour);
    std::string_view v = c;
    if (v.starts_with('#'))
        v.remove_prefix(1);
    if (v.size() != 6 || !std::ranges::all_of(v, [](char ch) { return std::isxdigit(static_cast<unsigned char>(ch)) != 0; }))
        return std::string(fallback);
    std::string out = "0x";
    for (char ch : v)
        out += static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return out;
}

namespace
{

/// Folders of a path's directory ("a/b/c.py" → a, b).
std::vector<std::string> folderSegments(std::string_view path)
{
    std::vector<std::string> out;
    const std::size_t slash = path.rfind('/');
    if (slash == std::string_view::npos)
        return out;
    std::string_view dir = path.substr(0, slash);
    while (!dir.empty())
    {
        const std::size_t next = dir.find('/');
        out.emplace_back(dir.substr(0, next));
        if (next == std::string_view::npos)
            break;
        dir.remove_prefix(next + 1);
    }
    return out;
}

} // namespace

std::optional<std::string> resolveSceneSrc(std::string_view scenePath, std::string_view src)
{
    if (src.empty() || src.starts_with('/'))
        return std::nullopt;
    std::vector<std::string> segs = folderSegments(scenePath);
    std::string normal(src);
    std::ranges::replace(normal, '\\', '/');
    std::string_view rest = normal;
    while (true)
    {
        const std::size_t next = rest.find('/');
        const std::string_view s = rest.substr(0, next);
        if (s == "..")
        {
            if (segs.empty())
                return std::nullopt;
            segs.pop_back();
        }
        else if (!s.empty() && s != ".")
            segs.emplace_back(s);
        if (next == std::string_view::npos)
            break;
        rest.remove_prefix(next + 1);
    }
    if (segs.empty())
        return std::nullopt;
    std::string out;
    for (const std::string& s : segs)
        out += (out.empty() ? "" : "/") + s;
    return out;
}

std::string sceneSrcFor(std::string_view scenePath, std::string_view path)
{
    const std::vector<std::string> from = folderSegments(scenePath);
    std::vector<std::string> to;
    for (std::string_view rest = path;;)
    {
        const std::size_t next = rest.find('/');
        to.emplace_back(rest.substr(0, next));
        if (next == std::string_view::npos)
            break;
        rest.remove_prefix(next + 1);
    }
    std::size_t i = 0;
    while (i < from.size() && i + 1 < to.size() && from[i] == to[i])
        ++i;
    std::string out;
    for (std::size_t k = i; k < from.size(); ++k)
        out += "../";
    for (std::size_t k = i; k < to.size(); ++k)
        out += to[k] + (k + 1 < to.size() ? "/" : "");
    return out;
}

std::string moduleOfPath(std::string_view path)
{
    std::string out(path);
    if (out.size() >= 3)
    {
        std::string end = out.substr(out.size() - 3);
        std::ranges::transform(end, end.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        if (end == ".py")
            out.resize(out.size() - 3);
    }
    std::ranges::replace(out, '/', '.');
    return out;
}

double chartPointCount(const SceneWidget& w)
{
    const Json& pc = w.at("pointCount");
    double n = 0;
    if (!pc.is_null())
        n = pc.is_number() ? pc.get<double>() : NAN;
    else if (w.at("values").is_array())
        n = static_cast<double>(w.at("values").size());
    return std::isnan(n) ? NAN : std::max(2.0, jsRound(n));
}

std::vector<Json> chartStartValues(const SceneWidget& w)
{
    std::vector<Json> values;
    if (w.at("values").is_array())
        for (const Json& v : w.at("values"))
            values.push_back(v);
    const double count = chartPointCount(w);
    // values.slice(-count)
    if (!std::isnan(count) && count < static_cast<double>(values.size()))
        values.erase(values.begin(), values.end() - static_cast<std::ptrdiff_t>(count));
    return values;
}

} // namespace b2op::scene
