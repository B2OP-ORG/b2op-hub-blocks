#include "remote/Layout.h"

#include "base/Json.h"
#include "base/JsValue.h"
#include "base/Strings.h"
#include "i18n/Translations.h"
#include "project/Project.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace b2op::remote
{

using i18n::tr;

namespace
{

const std::set<std::string, std::less<>>& keywords()
{
    static const std::set<std::string, std::less<>> words = {
        "False", "None",     "True",  "and",    "as",     "assert", "async", "await",  "break",  "class",  "continue", "def",
        "del",   "elif",     "else",  "except", "finally", "for",   "from",  "global", "if",     "import", "in",       "is",
        "lambda", "nonlocal", "not",  "or",     "pass",   "raise",  "return", "try",   "while",  "with",   "yield",
    };
    return words;
}

/// Names the `remote` module itself has: `remote.<name>` is not a control.
const std::set<std::string, std::less<>>& moduleNames()
{
    static const std::set<std::string, std::less<>> names = {"get", "items", "age_ms", "send", "create_message", "INT", "FLOAT", "BOOL", "STR"};
    return names;
}

std::string defaultName(std::string_view kind)
{
    static const std::map<std::string, std::string, std::less<>> names = {
        {"slider", "speed"}, {"switch", "light"}, {"button", "go"},     {"joystick", "stick"},
        {"text_input", "text"}, {"display", "value"}, {"led", "lamp"}, {"gauge", "level"},
    };
    const auto it = names.find(kind);
    return it == names.end() ? std::string("widget") : it->second;
}

/// JavaScript's Math.round(): halves go up.
double jsRound(double v)
{
    return std::floor(v + 0.5);
}

} // namespace

const std::vector<std::string>& widgetKinds()
{
    static const std::vector<std::string> kinds = {"slider", "switch", "button", "joystick", "text_input", "display", "led", "gauge"};
    return kinds;
}

bool isKnownKind(std::string_view kind)
{
    return std::ranges::find(widgetKinds(), kind) != widgetKinds().end();
}

bool isIndicator(std::string_view kind)
{
    return kind == "display" || kind == "led" || kind == "gauge";
}

std::string roleOf(std::string_view kind)
{
    return isIndicator(kind) ? "indicator" : "control";
}

bool isRemoteFile(std::string_view name)
{
    std::string lower(name);
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower.ends_with(kExtension);
}

// ── Widget, Layout ───────────────────────────────────────────────────────────────────────

const Json& Widget::at(std::string_view key) const
{
    static const Json none;
    const auto it = json.find(key);
    return it == json.end() ? none : *it;
}

std::optional<double> Widget::number(std::string_view key) const
{
    const Json& v = at(key);
    return v.is_number() ? std::optional(v.get<double>()) : std::nullopt;
}

std::string Widget::text(std::string_view key) const
{
    const Json& v = at(key);
    return v.is_string() ? v.get<std::string>() : std::string();
}

const Widget* Layout::find(std::string_view uid) const
{
    const auto it = std::ranges::find_if(widgets, [&](const Widget& w) { return w.uid() == uid; });
    return it == widgets.end() ? nullptr : &*it;
}

Widget* Layout::find(std::string_view uid)
{
    const auto it = std::ranges::find_if(widgets, [&](const Widget& w) { return w.uid() == uid; });
    return it == widgets.end() ? nullptr : &*it;
}

Layout emptyLayout()
{
    return {};
}

std::string serializeLayout(const Layout& layout)
{
    Json j = Json::object();
    j["format"] = kFormat;
    j["version"] = kVersion;
    Json widgets = Json::array();
    for (const Widget& w : layout.widgets)
        widgets.push_back(w.json);
    j["widgets"] = std::move(widgets);
    if (!layout.files.empty())
        j["files"] = layout.files;
    return base::jsonStringify(j, 2) + "\n";
}

Json defaultsFor(std::string_view kind)
{
    Json d = Json::object();
    const auto set = [&](const char* key, Json value) { d[key] = std::move(value); };
    if (kind == "slider")
    {
        set("w", 240);
        set("h", 72);
        set("valueType", "int");
        set("min", -100);
        set("max", 100);
        set("step", 1);
        set("initial", 0);
        set("springBack", false);
    }
    else if (kind == "switch" || kind == "button")
    {
        set("w", 128);
        set("h", 64);
    }
    else if (kind == "joystick")
    {
        set("w", 168);
        set("h", 192);
        set("max", 100);
    }
    else if (kind == "text_input")
    {
        set("w", 240);
        set("h", 64);
    }
    else if (kind == "display")
    {
        set("w", 160);
        set("h", 64);
        set("valueType", "float");
    }
    else if (kind == "led")
    {
        set("w", 104);
        set("h", 72);
        set("color", "#22c55e");
    }
    else if (kind == "gauge")
    {
        set("w", 216);
        set("h", 88);
        set("valueType", "float");
        set("min", 0);
        set("max", 100);
        set("style", "bar");
    }
    return d;
}

base::Result<Layout> parseLayout(std::string_view content)
{
    if (base::trim(content).empty())
        return emptyLayout();
    const base::Result<Json> parsed = base::parseJson(content);
    if (!parsed)
        return base::fail("scene.errors.badJson", parsed.error().detail, {{"error", parsed.error().detail}});
    const Json& r = *parsed;
    if (!r.is_object() || r.value("format", Json()) != kFormat || !r.contains("widgets") || !r["widgets"].is_array())
        return base::fail("remote.errors.notLayout", "not a remote layout");
    if (r.contains("version") && r["version"].is_number() && r["version"].get<double>() > kVersion)
        return base::fail("remote.errors.newer", "newer layout", {{"version", base::jsString(r["version"])}});
    Layout layout;
    for (const Json& w : r["widgets"])
    {
        if (!w.is_object() || !w.contains("kind") || !w["kind"].is_string() || !isKnownKind(w["kind"].get<std::string>()) || !w.contains("name") ||
            !w["name"].is_string())
            continue;
        // { ...defaultsFor(kind), ...w, uid }: the defaults' members first, then the file's.
        Widget widget{defaultsFor(w["kind"].get<std::string>())};
        for (const auto& [key, value] : w.items())
            widget.json[key] = value;
        if (!(w.contains("uid") && w["uid"].is_string() && !w["uid"].get<std::string>().empty()))
            widget.json["uid"] = project::newId();
        layout.widgets.push_back(std::move(widget));
    }
    if (r.contains("files") && r["files"].is_array())
        for (const Json& f : r["files"])
            if (f.is_string())
                layout.files.push_back(f.get<std::string>());
    return layout;
}

bool layoutAppliesTo(const Layout& layout, const std::optional<std::string>& entry)
{
    return layout.files.empty() || (entry && std::ranges::find(layout.files, *entry) != layout.files.end());
}

// ── Symbols ──────────────────────────────────────────────────────────────────────────────

ValueType valueTypeOf(std::string_view v)
{
    return v == "int" ? ValueType::Int : v == "float" ? ValueType::Float : v == "bool" ? ValueType::Bool : ValueType::Str;
}

std::pair<std::string, std::string> joystickNames(std::string_view name)
{
    return {std::string(name) + "_x", std::string(name) + "_y"};
}

std::vector<Symbol> widgetSymbols(const Widget& w, std::string_view file)
{
    const std::string kind = w.kind();
    const Symbol base{w.name(), w.id(), ValueType::Int, roleOf(kind), kind, std::string(file), w.uid()};
    const auto with = [&](ValueType type) {
        Symbol s = base;
        s.type = type;
        return std::vector<Symbol>{s};
    };
    const std::string valueType = w.text("valueType");
    if (kind == "slider")
        return with(valueType == "float" ? ValueType::Float : ValueType::Int);
    if (kind == "switch" || kind == "button" || kind == "led")
        return with(ValueType::Bool);
    if (kind == "text_input")
        return with(ValueType::Str);
    if (kind == "joystick")
    {
        const auto [nx, ny] = joystickNames(w.name());
        Symbol x = base;
        x.name = nx;
        Symbol y = base;
        y.name = ny;
        y.id = w.has("idY") && !w.at("idY").is_null() ? static_cast<int>(w.numberOr("idY", 0)) : w.id() + 1;
        return {x, y};
    }
    if (kind == "display")
        return with(valueTypeOf(w.has("valueType") && !w.at("valueType").is_null() ? valueType : std::string("float")));
    if (kind == "gauge")
        return with(valueType == "int" ? ValueType::Int : ValueType::Float);
    return {};
}

std::vector<Symbol> layoutSymbols(const Layout& layout, std::string_view file)
{
    std::vector<Symbol> out;
    for (const Widget& w : layout.widgets)
        for (Symbol& s : widgetSymbols(w, file))
            out.push_back(std::move(s));
    return out;
}

// ── Checks ───────────────────────────────────────────────────────────────────────────────

bool isAttrName(std::string_view name)
{
    if (name.empty() || name.front() == '_' || std::isdigit(static_cast<unsigned char>(name.front())))
        return false;
    for (const char c : name)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_') || static_cast<unsigned char>(c) >= 0x80)
            return false;
    return !keywords().contains(name) && !moduleNames().contains(name);
}

std::string nameProblem(std::string_view name, std::string_view kind)
{
    if (name.empty())
        return tr("scene.errors.nameEmpty");
    const bool joystick = kind == "joystick";
    const std::size_t longest = joystick ? name.size() + 2 : name.size();
    if (longest > kMaxName)
        return tr(joystick ? "remote.errors.tooLongJoystick" : "remote.errors.tooLong", {{"max", static_cast<int>(kMaxName)}});
    if (!isAttrName(name))
        return tr("remote.errors.nameChars");
    return {};
}

Conflicts symbolConflicts(const std::vector<Symbol>& symbols)
{
    std::map<std::string, int> names;
    std::map<int, int> ids;
    for (const Symbol& s : symbols)
    {
        ++names[s.name];
        ++ids[s.id];
    }
    Conflicts out;
    for (const auto& [name, count] : names)
        if (count > 1)
            out.names.insert(name);
    for (const auto& [id, count] : ids)
        if (count > 1)
            out.ids.insert(id);
    return out;
}

bool conflicted(const Conflicts& conflicts, const Symbol& symbol)
{
    return conflicts.names.contains(symbol.name) || conflicts.ids.contains(symbol.id);
}

int freeId(const std::vector<int>& used, int from)
{
    const std::set<int> u(used.begin(), used.end());
    for (int i = from; i < 256; ++i)
        if (!u.contains(i))
            return i;
    return -1;
}

std::string uniqueSymbolName(const std::string& base, const std::set<std::string>& taken)
{
    if (!taken.contains(base))
        return base;
    for (int n = 2;; ++n)
        if (!taken.contains(base + std::to_string(n)))
            return base + std::to_string(n);
}

double snap(double v)
{
    const double r = jsRound(v / kGrid) * kGrid;
    return r == 0 ? 0 : r;
}

Widget makeWidget(std::string_view kind, double x, double y, const std::vector<Symbol>& symbols, std::optional<std::string> name)
{
    std::set<std::string> taken;
    std::vector<int> used;
    for (const Symbol& s : symbols)
    {
        taken.insert(s.name);
        used.push_back(s.id);
    }
    const int id = std::max(freeId(used), 0);
    Widget w;
    w.json["uid"] = project::newId();
    w.json["kind"] = std::string(kind);
    w.json["name"] = name ? *name : uniqueSymbolName(defaultName(kind), taken);
    w.json["id"] = id;
    w.json["x"] = base::jsonNumber(snap(x));
    w.json["y"] = base::jsonNumber(snap(y));
    w.json["w"] = 0;
    w.json["h"] = 0;
    for (const auto& [key, value] : defaultsFor(kind).items())
        w.json[key] = value;
    if (kind == "joystick")
    {
        used.push_back(id);
        w.json["idY"] = std::max(freeId(used), 0);
    }
    return w;
}

std::pair<double, double> freeSpot(const Layout& layout)
{
    double bottom = 0;
    for (const Widget& w : layout.widgets)
        bottom = std::max(bottom, w.y() + w.h());
    return {16, snap(bottom + 16)};
}

// ── Values ───────────────────────────────────────────────────────────────────────────────

Json initialValue(const Symbol& symbol, const Widget* widget)
{
    if (widget && widget->kind() == "slider")
        return widget->has("initial") && !widget->at("initial").is_null() ? widget->at("initial") : Json(0);
    return symbol.type == ValueType::Bool ? Json(false) : symbol.type == ValueType::Str ? Json("") : Json(0);
}

std::vector<std::pair<std::string, Json>> restValues(const Widget& w)
{
    const std::string kind = w.kind();
    if (kind == "slider" && w.at("springBack") == Json(true))
        return {{w.name(), base::jsonNumber(w.numberOr("initial", 0))}};
    if (kind == "button")
        return {{w.name(), false}};
    if (kind == "joystick")
    {
        const auto [x, y] = joystickNames(w.name());
        return {{x, 0}, {y, 0}};
    }
    return {};
}

std::optional<Json> previewIndicatorValue(const Widget& w)
{
    const std::string kind = w.kind();
    const std::string valueType = w.text("valueType");
    if (kind == "led")
        return Json(true);
    if (kind == "gauge")
    {
        const double min = w.numberOr("min", 0);
        const double max = w.numberOr("max", 100);
        const double v = min + (max - min) * 0.65;
        return base::jsonNumber(valueType == "int" ? jsRound(v) : jsRound(v * 10) / 10);
    }
    if (kind == "display")
    {
        if (valueType == "int")
            return Json(42);
        if (valueType == "bool")
            return Json(true);
        if (valueType == "str")
            return Json(tr("remote.sampleText"));
        return base::jsonNumber(12.5);
    }
    return std::nullopt;
}

} // namespace b2op::remote
