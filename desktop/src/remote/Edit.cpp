#include "remote/Edit.h"

#include "base/Json.h"
#include "base/JsValue.h"
#include "project/Project.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <limits>
#include <numbers>

namespace b2op::remote
{

namespace
{

constexpr std::string_view kClipboardFormat = "b2op-remote-widgets";

/// Math.round().
double jsRound(double v)
{
    const double r = std::floor(v + 0.5);
    return r == 0 ? 0 : r;
}

void setNumber(Widget& w, std::string_view key, double value)
{
    w.json[std::string(key)] = base::jsonNumber(value == 0 ? 0 : value);
}

std::vector<std::string> namesOf(const Widget& w)
{
    if (w.kind() == "joystick")
    {
        const auto [x, y] = joystickNames(w.name());
        return {x, y};
    }
    return {w.name()};
}

} // namespace

// ── Geometry ─────────────────────────────────────────────────────────────────────────────────

double normAngle(double a)
{
    const double r = std::fmod(jsRound(a), 360.0);
    const double n = r < 0 ? r + 360 : r;
    return n == 0 ? 0 : n;
}

Vec rotateVec(double x, double y, double deg)
{
    if (deg == 0)
        return {x, y};
    const double r = deg * std::numbers::pi / 180;
    const double c = std::cos(r);
    const double s = std::sin(r);
    return {x * c - y * s, x * s + y * c};
}

Box rotatedBounds(const Widget& w)
{
    const double a = w.angle();
    if (a == 0)
        return {w.x(), w.y(), w.w(), w.h()};
    const double r = a * std::numbers::pi / 180;
    const double c = std::abs(std::cos(r));
    const double s = std::abs(std::sin(r));
    const double bw = w.w() * c + w.h() * s;
    const double bh = w.w() * s + w.h() * c;
    return {w.x() + w.w() / 2 - bw / 2, w.y() + w.h() / 2 - bh / 2, bw, bh};
}

Vec keepTopLeft(double x, double y, double w0, double h0, double w1, double h1, double angle)
{
    if (angle == 0)
        return {x, y};
    const Vec r = rotateVec((w1 - w0) / 2, (h1 - h0) / 2, angle);
    return {x + r.x - (w1 - w0) / 2, y + r.y - (h1 - h0) / 2};
}

Vec toLocal(const Widget& w, Vec p)
{
    const double cx = w.x() + w.w() / 2;
    const double cy = w.y() + w.h() / 2;
    const Vec r = rotateVec(p.x - cx, p.y - cy, -w.angle());
    return {r.x + w.w() / 2, r.y + w.h() / 2};
}

Vec fromLocal(const Widget& w, Vec local)
{
    const Vec r = rotateVec(local.x - w.w() / 2, local.y - w.h() / 2, w.angle());
    return {w.x() + w.w() / 2 + r.x, w.y() + w.h() / 2 + r.y};
}

const Widget* widgetAt(const Layout& layout, Vec p)
{
    for (auto it = layout.widgets.rbegin(); it != layout.widgets.rend(); ++it)
    {
        const Vec l = toLocal(*it, p);
        if (l.x >= 0 && l.y >= 0 && l.x <= it->w() && l.y <= it->h())
            return &*it;
    }
    return nullptr;
}

Upright uprightFrame(const Widget& w)
{
    const double a = w.angle();
    const double turns = jsRound(a / 90);
    const int quarter = ((static_cast<int>(turns) % 4) + 4) % 4;
    const bool odd = quarter % 2 == 1;
    return {quarter, a - turns * 90, odd ? w.h() : w.w(), odd ? w.w() : w.h()};
}

bool isVertical(double w, double h)
{
    // The card minus its padding and name line.
    return h - 38 > w - 24;
}

double quantize(double raw, double min, double max, double step, bool isFloat)
{
    double v = step > 0 ? min + jsRound((raw - min) / step) * step : raw;
    v = std::max(min, std::min(max, v));
    return isFloat ? jsRound(v * 1e6) / 1e6 : jsRound(v);
}

double numberOf(const Json& v, double fallback)
{
    if (v.is_number())
        return v.get<double>();
    if (v.is_boolean())
        return v.get<bool>() ? 1 : 0;
    return fallback;
}

std::string formatValue(const std::optional<Json>& v, bool isFloat)
{
    if (!v || v->is_null())
        return "—";
    if (v->is_boolean())
        return v->get<bool>() ? "True" : "False";
    if (v->is_string())
        return v->get<std::string>();
    if (!v->is_number())
        return "—";
    const double n = v->get<double>();
    if (!isFloat)
        return base::jsNumberToString(jsRound(n));
    if (n == std::floor(n) && std::isfinite(n))
        return base::jsNumberToString(n) + (std::abs(n) < 1e21 ? ".0" : "");
    return base::jsNumberToString(jsRound(n * 100) / 100);
}

Bounds canvasBounds(const std::vector<Widget>& widgets, double viewW, double viewH)
{
    if (widgets.empty())
        return {0, 0, viewW, viewH};
    double minX = std::numeric_limits<double>::infinity();
    double minY = minX;
    double maxX = -minX;
    double maxY = -minX;
    for (const Widget& w : widgets)
    {
        const Box b = rotatedBounds(w);
        minX = std::min(minX, b.x);
        minY = std::min(minY, b.y);
        maxX = std::max(maxX, b.x + b.w);
        maxY = std::max(maxY, b.y + b.h);
    }
    minX = std::floor(minX);
    minY = std::floor(minY);
    maxX = std::ceil(maxX);
    maxY = std::ceil(maxY);
    return {minX < 0 ? minX - kExtra : 0, minY < 0 ? minY - kExtra : 0, maxX + kMargin > viewW ? maxX + kExtra : viewW,
            maxY + kMargin > viewH ? maxY + kExtra : viewH};
}

// ── Changes ──────────────────────────────────────────────────────────────────────────────────

Widget patched(Widget w, const Json& patch)
{
    for (const auto& [key, value] : patch.items())
    {
        if (value.is_null())
            w.json.erase(key);
        else
            w.json[key] = value;
    }
    return w;
}

Layout moved(Layout layout, const std::set<std::string>& uids, double dx, double dy)
{
    for (Widget& w : layout.widgets)
        if (uids.contains(w.uid()))
        {
            setNumber(w, "x", snap(w.x() + dx));
            setNumber(w, "y", snap(w.y() + dy));
        }
    return layout;
}

Widget resized(const Widget& o, double dx, double dy)
{
    const Vec l = rotateVec(dx, dy, -o.angle());
    const double w = std::max(kMinW, snap(o.w() + l.x));
    const double h = std::max(kMinH, snap(o.h() + l.y));
    const Vec tl = keepTopLeft(o.x(), o.y(), o.w(), o.h(), w, h, o.angle());
    Widget n = o;
    setNumber(n, "x", jsRound(tl.x));
    setNumber(n, "y", jsRound(tl.y));
    setNumber(n, "w", w);
    setNumber(n, "h", h);
    return n;
}

Layout aligned(Layout layout, const std::set<std::string>& uids, Align align)
{
    std::vector<Widget*> sel;
    for (Widget& w : layout.widgets)
        if (uids.contains(w.uid()))
            sel.push_back(&w);
    if (sel.size() < 2)
        return layout;
    double minX = std::numeric_limits<double>::infinity();
    double minY = minX;
    double maxX = -minX;
    double maxY = -minX;
    for (const Widget* w : sel)
    {
        const Box b = rotatedBounds(*w);
        minX = std::min(minX, b.x);
        minY = std::min(minY, b.y);
        maxX = std::max(maxX, b.x + b.w);
        maxY = std::max(maxY, b.y + b.h);
    }
    for (Widget* w : sel)
    {
        const Box b = rotatedBounds(*w);
        double dx = 0;
        double dy = 0;
        switch (align)
        {
        case Align::Left: dx = minX - b.x; break;
        case Align::Centre: dx = (minX + maxX) / 2 - (b.x + b.w / 2); break;
        case Align::Right: dx = maxX - (b.x + b.w); break;
        case Align::Top: dy = minY - b.y; break;
        case Align::Middle: dy = (minY + maxY) / 2 - (b.y + b.h / 2); break;
        case Align::Bottom: dy = maxY - (b.y + b.h); break;
        }
        setNumber(*w, "x", jsRound(w->x() + dx));
        setNumber(*w, "y", jsRound(w->y() + dy));
    }
    return layout;
}

std::optional<Layout> fitted(const Layout& layout, Vec* extent)
{
    if (layout.widgets.empty())
    {
        if (extent)
            *extent = {};
        return std::nullopt;
    }
    double minX = std::numeric_limits<double>::infinity();
    double minY = minX;
    double maxX = -minX;
    double maxY = -minX;
    for (const Widget& w : layout.widgets)
    {
        const Box b = rotatedBounds(w);
        minX = std::min(minX, b.x);
        minY = std::min(minY, b.y);
        maxX = std::max(maxX, b.x + b.w);
        maxY = std::max(maxY, b.y + b.h);
    }
    // Whole units: turned boxes have fractional edges.
    const double dx = jsRound(kMargin - minX);
    const double dy = jsRound(kMargin - minY);
    if (extent)
        *extent = {maxX + dx + kMargin, maxY + dy + kMargin};
    if (dx == 0 && dy == 0)
        return std::nullopt;
    Layout next = layout;
    for (Widget& w : next.widgets)
    {
        setNumber(w, "x", w.x() + dx);
        setNumber(w, "y", w.y() + dy);
    }
    return next;
}

Vec addSpot(const Layout& layout)
{
    double bottom = 0;
    for (const Widget& w : layout.widgets)
    {
        const Box b = rotatedBounds(w);
        bottom = std::max(bottom, b.y + b.h);
    }
    return {16, bottom + 16};
}

std::vector<Symbol> projectSymbols(const std::vector<project::ProjectFile>& files)
{
    std::vector<Symbol> out;
    for (const project::ProjectFile& f : files)
    {
        if (f.binary || !isRemoteFile(f.path))
            continue;
        if (const base::Result<Layout> l = parseLayout(f.content))
            for (Symbol& s : layoutSymbols(*l, f.path))
                out.push_back(std::move(s));
    }
    return out;
}

// ── Clipboard ────────────────────────────────────────────────────────────────────────────────

std::string copyWidgets(const Layout& layout, const std::set<std::string>& uids)
{
    Json widgets = Json::array();
    for (const Widget& w : layout.widgets)
        if (uids.contains(w.uid()))
            widgets.push_back(w.json);
    Json j = Json::object();
    j["format"] = std::string(kClipboardFormat);
    j["widgets"] = std::move(widgets);
    return base::jsonStringify(j);
}

std::optional<std::vector<Widget>> parseWidgets(std::string_view text)
{
    const base::Result<Json> j = base::parseJson(text);
    if (!j || !j->is_object() || j->value("format", Json()) != kClipboardFormat || !j->contains("widgets") || !(*j)["widgets"].is_array())
        return std::nullopt;
    // Read as a layout would be: defaults first, unknown kinds dropped.
    Json doc = Json::object();
    doc["format"] = std::string(kFormat);
    doc["version"] = kVersion;
    doc["widgets"] = (*j)["widgets"];
    const base::Result<Layout> l = parseLayout(base::jsonStringify(doc));
    if (!l || l->widgets.empty())
        return std::nullopt;
    return l->widgets;
}

std::vector<std::string> pasteWidgets(Layout& layout, const std::vector<Widget>& widgets, std::vector<Symbol> symbols, std::string_view file, double offset)
{
    std::vector<std::string> added;
    for (const Widget& from : widgets)
    {
        std::set<std::string> taken;
        std::vector<int> used;
        for (const Symbol& s : symbols)
        {
            taken.insert(s.name);
            used.push_back(s.id);
        }
        Widget w = from;
        w.json["uid"] = project::newId();
        const auto free = [&](const Widget& c) { return std::ranges::none_of(namesOf(c), [&](const std::string& n) { return taken.contains(n); }); };
        if (!free(w))
        {
            // speed2 → speed3: the next free number after the name's own digits.
            std::string base = w.name();
            while (!base.empty() && std::isdigit(static_cast<unsigned char>(base.back())))
                base.pop_back();
            if (base.empty())
                base = w.name();
            for (int n = 2; n < 100000; ++n)
            {
                w.json["name"] = base + std::to_string(n);
                if (free(w))
                    break;
            }
        }
        if (std::ranges::find(used, w.id()) != used.end())
            w.json["id"] = std::max(freeId(used), 0);
        if (w.kind() == "joystick")
        {
            used.push_back(w.id());
            const int y = static_cast<int>(w.numberOr("idY", w.id() + 1));
            if (std::ranges::find(used, y) != used.end())
                w.json["idY"] = std::max(freeId(used), 0);
        }
        setNumber(w, "x", w.x() + offset);
        setNumber(w, "y", w.y() + offset);
        for (Symbol& s : widgetSymbols(w, file))
            symbols.push_back(std::move(s));
        added.push_back(w.uid());
        layout.widgets.push_back(std::move(w));
    }
    return added;
}

// ── Python ───────────────────────────────────────────────────────────────────────────────────

std::string widgetUsage(const Widget& w, std::string_view file)
{
    const std::vector<Symbol> syms = widgetSymbols(w, file);
    std::vector<std::string> lines;
    if (roleOf(w.kind()) == "control")
    {
        for (const std::string& n : namesOf(w))
            lines.push_back(isAttrName(n) ? "remote." + n : "remote.get(\"" + n + "\")");
        std::vector<int> ids{w.id()};
        if (w.kind() == "joystick")
            ids.push_back(static_cast<int>(w.numberOr("idY", w.id() + 1)));
        for (const int i : ids)
            lines.push_back("remote.send(" + std::to_string(i) + ", value)  # set it");
    }
    else
    {
        static const std::array<const char*, 4> types = {"remote.INT", "remote.FLOAT", "remote.BOOL", "remote.STR"};
        const std::string type = syms.empty() ? "" : types[static_cast<std::size_t>(syms.front().type)];
        lines.push_back("remote.create_message(" + std::to_string(w.id()) + ", \"" + w.name() + "\", " + type + ")");
        lines.push_back("remote.send(" + std::to_string(w.id()) + ", value)");
    }
    std::string out;
    for (const std::string& l : lines)
        out += (out.empty() ? "" : "\n") + l;
    return out;
}

std::string layoutUsage(const Layout& layout)
{
    const Widget* control = nullptr;
    const Widget* indicator = nullptr;
    for (const Widget& w : layout.widgets)
    {
        if (roleOf(w.kind()) == "control" && (!control || (control->kind() == "joystick" && w.kind() != "joystick")))
            control = &w;
        if (roleOf(w.kind()) == "indicator" && !indicator)
            indicator = &w;
    }
    std::string code = "import remote";
    if (control)
    {
        const std::string read = control->kind() == "joystick" ? control->name() + "_x" : control->name();
        code += "\n" + (isAttrName(read) ? "remote." + read : "remote.get(\"" + read + "\")") + "  # read a control";
    }
    if (indicator)
        code += "\nremote.send(" + std::to_string(indicator->id()) + ", value)  # update " + indicator->name();
    return code;
}

} // namespace b2op::remote
