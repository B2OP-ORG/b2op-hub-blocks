#include "scene/Edit.h"

#include "base/JsValue.h"
#include "project/Project.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>

namespace b2op::scene
{

namespace
{

/// A member as the web app's `w.key`: missing stays missing.
std::optional<Json> member(const SceneWidget& w, std::string_view key)
{
    return w.has(key) ? std::optional(w.at(key)) : std::nullopt;
}

int tabValue(const Json& v)
{
    return v.is_number() ? static_cast<int>(v.get<double>()) : 0;
}

/// Lines: the box starts half a stroke up-left, so that the stroke (centred on the points, as in
/// LVGL) is inside it.
Vec boxPos(const SceneWidget& w)
{
    const double off = w.kind() == "line" ? w.numberOr("width", 2) / 2 : 0;
    return {w.x() - off, w.y() - off};
}

/// The widget and its containers, outermost first.
std::vector<const SceneWidget*> chain(const SceneDoc& doc, const SceneWidget& w)
{
    std::vector<const SceneWidget*> out{&w};
    std::set<std::string> seen{w.uid()};
    for (auto p = w.parent(); p;)
    {
        const SceneWidget* parent = doc.find(*p);
        if (!parent || !seen.insert(parent->uid()).second)
            break;
        out.push_back(parent);
        p = parent->parent();
    }
    std::ranges::reverse(out);
    return out;
}

Vec rotateAbout(Vec p, Vec centre, double angle)
{
    if (angle == 0)
        return p;
    const Vec r = rotateVec(p.x - centre.x, p.y - centre.y, angle);
    return {centre.x + r.x, centre.y + r.y};
}

} // namespace

// ── Outline drag and drop ────────────────────────────────────────────────────────────────────

bool canDrop(const SceneDoc& doc, std::string_view uid, const TreeDrop& drop)
{
    const std::set<std::string> own = subtree(doc, uid);
    if (drop.at == TreeDrop::At::Into)
    {
        if (drop.uid.empty())
            return true;
        const SceneWidget* p = doc.find(drop.uid);
        return p && isContainer(p->kind()) && !own.contains(p->uid());
    }
    return !own.contains(drop.uid) && doc.find(drop.uid) != nullptr;
}

std::optional<SceneDoc> moveWidget(const SceneDoc& doc, std::string_view uid, const TreeDrop& drop)
{
    const SceneWidget* w = doc.find(uid);
    if (!w || !canDrop(doc, uid, drop))
        return std::nullopt;
    const bool into = drop.at == TreeDrop::At::Into;
    const SceneWidget* target = into ? nullptr : doc.find(drop.uid);
    const std::optional<std::string> parent = into ? (drop.uid.empty() ? std::nullopt : std::optional(drop.uid)) : target->parent();
    const SceneWidget* parentW = parent ? doc.find(*parent) : nullptr;

    SceneWidget moved = *w;
    if (parent)
        moved.json["parent"] = *parent;
    else
        moved.json.erase("parent");
    // On a tab view: the sibling's tab, else the tab currently shown.
    if (parentW && parentW->kind() == "tabview")
        moved.json["tab"] = target ? (target->has("tab") ? target->at("tab") : Json(0)) : (parentW->has("value") ? parentW->at("value") : Json(0));
    else
        moved.json.erase("tab");

    std::vector<SceneWidget> rest;
    for (const SceneWidget& x : doc.widgets)
        if (x.uid() != uid)
            rest.push_back(x);
    if (member(moved, "parent") != member(*w, "parent") || member(moved, "tab") != member(*w, "tab"))
    {
        // Same place on screen, relative to the new parent's content area.
        const Vec abs = absolutePos(doc, *w);
        double ox = 0, oy = 0;
        if (parentW)
        {
            const Vec pa = absolutePos(doc, *parentW);
            const Vec off = contentOffset(*parentW);
            ox = pa.x + off.x;
            oy = pa.y + off.y;
        }
        setNumber(moved, "x", abs.x - ox);
        setNumber(moved, "y", abs.y - oy);
        SceneDoc probe = doc;
        probe.widgets = rest;
        probe.widgets.push_back(moved);
        const Vec c = clampedPos(probe, moved);
        setNumber(moved, "x", c.x);
        setNumber(moved, "y", c.y);
    }

    std::size_t idx = rest.size();
    if (!into)
    {
        const auto at = std::ranges::find_if(rest, [&](const SceneWidget& x) { return x.uid() == drop.uid; });
        idx = static_cast<std::size_t>(at - rest.begin()) + (drop.at == TreeDrop::At::After ? 1 : 0);
    }
    SceneDoc out = doc;
    out.widgets = rest;
    out.widgets.insert(out.widgets.begin() + static_cast<std::ptrdiff_t>(idx), moved);

    bool unchanged = member(moved, "parent") == member(*w, "parent") && member(moved, "tab") == member(*w, "tab") &&
                     moved.at("x") == w->at("x") && moved.at("y") == w->at("y");
    for (std::size_t i = 0; unchanged && i < out.widgets.size(); ++i)
        unchanged = out.widgets[i].uid() == doc.widgets[i].uid();
    if (unchanged)
        return std::nullopt;
    return out;
}

// ── Changes ──────────────────────────────────────────────────────────────────────────────────

void setNumber(SceneWidget& w, std::string_view key, double value)
{
    w.json[std::string(key)] = base::jsonNumber(value);
}

SceneDoc updateWidget(SceneDoc doc, std::string_view uid, const Json& patch)
{
    if (SceneWidget* w = doc.find(uid); w && patch.is_object())
        for (const auto& [key, value] : patch.items())
        {
            if (value.is_null())
                w->json.erase(key);
            else
                w->json[key] = value;
        }
    return doc;
}

SceneDoc removeWidgets(SceneDoc doc, const std::set<std::string>& uids)
{
    std::set<std::string> gone;
    for (const std::string& uid : uids)
        gone.merge(subtree(doc, uid));
    std::erase_if(doc.widgets, [&](const SceneWidget& w) { return gone.contains(w.uid()); });
    return doc;
}

std::set<std::string> outermost(const SceneDoc& doc, const std::set<std::string>& uids)
{
    std::set<std::string> out;
    for (const std::string& uid : uids)
    {
        const SceneWidget* w = doc.find(uid);
        if (!w)
            continue;
        const std::vector<const SceneWidget*> c = chain(doc, *w);
        if (std::ranges::none_of(c.begin(), c.end() - 1, [&](const SceneWidget* a) { return uids.contains(a->uid()); }))
            out.insert(uid);
    }
    return out;
}

SceneDoc nudge(SceneDoc doc, const std::set<std::string>& uids, double dx, double dy)
{
    for (const std::string& uid : outermost(doc, uids))
        if (SceneWidget* w = doc.find(uid))
        {
            setNumber(*w, "x", w->x() + dx);
            setNumber(*w, "y", w->y() + dy);
        }
    return doc;
}

std::optional<SceneDoc> moveZ(const SceneDoc& doc, std::string_view uid, int direction)
{
    const SceneWidget* w = doc.find(uid);
    if (!w)
        return std::nullopt;
    std::vector<std::size_t> siblings;
    for (std::size_t i = 0; i < doc.widgets.size(); ++i)
        if (member(doc.widgets[i], "parent") == member(*w, "parent"))
            siblings.push_back(i);
    const auto at = std::ranges::find_if(siblings, [&](std::size_t i) { return doc.widgets[i].uid() == uid; });
    const std::ptrdiff_t i = at - siblings.begin();
    const std::ptrdiff_t j = i + direction;
    if (j < 0 || j >= static_cast<std::ptrdiff_t>(siblings.size()))
        return std::nullopt;
    SceneDoc out = doc;
    std::swap(out.widgets[siblings[static_cast<std::size_t>(i)]], out.widgets[siblings[static_cast<std::size_t>(j)]]);
    return out;
}

Place containerAt(const SceneDoc& doc, double x, double y)
{
    Place best{std::nullopt, std::nullopt, x, y};
    int bestDepth = -1;
    for (const SceneWidget& w : doc.widgets)
    {
        if (!isContainer(w.kind()))
            continue;
        const Vec a = absolutePos(doc, w);
        const Vec off = contentOffset(w);
        const double cx = a.x + off.x;
        const double cy = a.y + off.y;
        if (x < cx || y < cy || x > a.x + w.w() || y > a.y + w.h())
            continue;
        const int depth = static_cast<int>(chain(doc, w).size()) - 1;
        if (depth > bestDepth)
        {
            bestDepth = depth;
            best = {w.uid(), w.kind() == "tabview" ? std::optional(tabValue(w.at("value"))) : std::nullopt, x - cx, y - cy};
        }
    }
    return best;
}

std::string addWidget(SceneDoc& doc, std::string_view kind, double x, double y, std::optional<std::string> parent, std::optional<int> tab, bool clamp)
{
    SceneWidget w = makeWidget(kind, x, y, doc, std::move(parent), tab);
    // Clicks land (as far as it fits) inside the parent / screen; drops stay where they were dropped.
    if (clamp)
    {
        const Vec c = clampedPos(doc, w);
        setNumber(w, "x", c.x);
        setNumber(w, "y", c.y);
    }
    std::string uid = w.uid();
    doc.widgets.push_back(std::move(w));
    return uid;
}

std::string addDefault(SceneDoc& doc, std::string_view kind, const SceneWidget* selected)
{
    const SceneWidget* parent = selected && isContainer(selected->kind()) ? selected : nullptr;
    const std::optional<int> tab = parent && parent->kind() == "tabview" ? std::optional(tabValue(parent->at("value"))) : std::nullopt;
    const std::optional<std::string> parentUid = parent ? std::optional(parent->uid()) : std::nullopt;
    const double parentH = parent ? parent->h() - contentOffset(*parent).y : kScreenHeight;
    // Below the lowest sibling when it still fits, else cascade from the top-left.
    const std::vector<const SceneWidget*> siblings = childrenOf(doc, parentUid, tab);
    double bottom = 0;
    for (const SceneWidget* w : siblings)
        bottom = std::max(bottom, w->y() + drawnSize(*w).y);
    const bool fits = bottom + 4 + makeWidget(kind, 0, 0, doc).h() <= parentH;
    const double n = static_cast<double>(siblings.size() % 8);
    return addWidget(doc, kind, fits ? 4 : 4 + n * 6, fits ? (siblings.empty() ? 4 : bottom + 4) : 4 + n * 6, parentUid, tab);
}

std::string addAt(SceneDoc& doc, std::string_view kind, double px, double py, double offX, double offY)
{
    const Place c = containerAt(doc, px, py);
    return addWidget(doc, kind, jsRound(c.x - offX), jsRound(c.y - offY), c.parent, c.tab, false);
}

// ── Drawing ──────────────────────────────────────────────────────────────────────────────────

std::string addShape(SceneDoc& doc, const DrawResult& drawn)
{
    if (drawn.kind == "line")
    {
        double mx = std::numeric_limits<double>::infinity(), my = mx;
        for (const Point& q : drawn.points)
        {
            mx = std::min(mx, q[0]);
            my = std::min(my, q[1]);
        }
        const Place c = containerAt(doc, mx, my);
        SceneWidget w = makeWidget("line", 0, 0, doc, c.parent, c.tab);
        // LVGL draws the points relative to the line's position, the stroke centred on them.
        setNumber(w, "x", jsRound(c.x));
        setNumber(w, "y", jsRound(c.y));
        std::vector<Point> pts;
        for (const Point& q : drawn.points)
            pts.push_back({q[0] - mx, q[1] - my});
        setPoints(w, pts);
        if (drawn.closed)
            w.json["closed"] = true;
        std::string uid = w.uid();
        doc.widgets.push_back(std::move(w));
        return uid;
    }
    const Place c = containerAt(doc, drawn.box.x, drawn.box.y);
    SceneWidget w = makeWidget(drawn.kind, jsRound(c.x), jsRound(c.y), doc, c.parent, c.tab);
    setNumber(w, "w", std::max(2.0, jsRound(drawn.box.w)));
    setNumber(w, "h", std::max(2.0, jsRound(drawn.box.h)));
    std::string uid = w.uid();
    doc.widgets.push_back(std::move(w));
    return uid;
}

Point snap45(Point a, Point b)
{
    const double dx = b[0] - a[0];
    const double dy = b[1] - a[1];
    const double step = std::numbers::pi / 4;
    const double angle = jsRound(std::atan2(dy, dx) / step) * step;
    const double length = std::hypot(dx, dy);
    return {jsRound(a[0] + std::cos(angle) * length), jsRound(a[1] + std::sin(angle) * length)};
}

Box boxOf(Point a, Point b, bool square)
{
    double w = std::abs(b[0] - a[0]);
    double h = std::abs(b[1] - a[1]);
    if (square)
        w = h = std::max(w, h);
    return {b[0] < a[0] ? a[0] - w : a[0], b[1] < a[1] ? a[1] - h : a[1], std::max(1.0, w), std::max(1.0, h)};
}

double dragAngle(double a0, Vec pivot, double dx, double dy, double frame, double w, double h, double scale, const RotateSnap& snap)
{
    const double vx = pivot.x + dx;
    const double vy = pivot.y + dy;
    const double turned = (std::atan2(vy, vx) - std::atan2(pivot.y, pivot.x)) * 180 / std::numbers::pi;
    const double raw = a0 + turned;
    // The pointer's distance from the widget's edge, in its own frame, in screen pixels.
    const Vec local = rotateVec(vx, vy, -(frame + raw));
    const double dist = distToBox(local.x, local.y, w, h) * scale;
    const double step = std::max(1.0, dist > snap.distance ? snap.far : snap.near);
    return normAngle(jsRound(raw / step) * step);
}

// ── Clipboard ────────────────────────────────────────────────────────────────────────────────

namespace
{

constexpr std::string_view kClipFormat = "b2op-scene-widgets";

} // namespace

std::string copyWidgets(const SceneDoc& doc, const std::set<std::string>& uids)
{
    std::set<std::string> all;
    for (const std::string& uid : outermost(doc, uids))
        all.merge(subtree(doc, uid));
    Json widgets = Json::array();
    for (const SceneWidget& w : doc.widgets)
        if (all.contains(w.uid()))
            widgets.push_back(w.json);
    Json out = Json::object();
    out["format"] = kClipFormat;
    out["version"] = kVersion;
    out["widgets"] = std::move(widgets);
    return out.dump();
}

std::optional<std::vector<SceneWidget>> parseWidgets(std::string_view text)
{
    const Json j = Json::parse(text, nullptr, false);
    if (!j.is_object() || j.value("format", "") != kClipFormat || !j.contains("widgets") || !j["widgets"].is_array())
        return std::nullopt;
    std::vector<SceneWidget> out;
    for (const Json& w : j["widgets"])
        if (w.is_object() && w.contains("kind") && w["kind"].is_string() && w.contains("name") && w["name"].is_string() &&
            w.contains("uid") && w["uid"].is_string())
            out.push_back(SceneWidget{w});
    if (out.empty())
        return std::nullopt;
    return out;
}

std::vector<std::string> pasteWidgets(SceneDoc& doc, const std::vector<SceneWidget>& widgets, const Place& target, double offset)
{
    std::map<std::string, std::string> uids;
    for (const SceneWidget& w : widgets)
        uids[w.uid()] = project::newId();
    const SceneWidget* targetW = target.parent ? doc.find(*target.parent) : nullptr;
    const bool tabview = targetW && targetW->kind() == "tabview";
    std::vector<std::string> top;
    for (const SceneWidget& original : widgets)
    {
        SceneWidget w = original;
        w.json["uid"] = uids[original.uid()];
        const auto p = original.parent();
        const bool inner = p && uids.contains(*p);
        if (inner)
            w.json["parent"] = uids[*p];
        else
        {
            if (targetW)
                w.json["parent"] = targetW->uid();
            else
                w.json.erase("parent");
            if (tabview)
                w.json["tab"] = target.tab.value_or(0);
            else
                w.json.erase("tab");
        }
        if (!nameProblem(w.name(), doc, w.uid(), w.kind()).empty())
            w.json["name"] = uniqueName(w.kind(), doc);
        if (!inner)
        {
            // Not exactly on a widget of the same kind (the original, a copy pasted before).
            for (int i = 0; i < 50; ++i)
            {
                const auto siblings = childrenOf(doc, w.parent(), tabview ? target.tab : std::nullopt);
                const bool taken = std::ranges::any_of(siblings, [&](const SceneWidget* s) {
                    return s->kind() == w.kind() && s->x() == w.x() && s->y() == w.y();
                });
                if (!taken)
                    break;
                setNumber(w, "x", w.x() + offset);
                setNumber(w, "y", w.y() + offset);
            }
            const Vec c = clampedPos(doc, w);
            setNumber(w, "x", c.x);
            setNumber(w, "y", c.y);
            top.push_back(w.uid());
        }
        doc.widgets.push_back(std::move(w));
    }
    return top;
}

// ── Screen ───────────────────────────────────────────────────────────────────────────────────

Vec toScreen(const SceneDoc& doc, const SceneWidget& w, Vec local)
{
    const std::vector<const SceneWidget*> c = chain(doc, w);
    Vec p = local;
    for (auto it = c.rbegin(); it != c.rend(); ++it)
    {
        const SceneWidget& n = **it;
        const Vec s = drawnSize(n);
        p = rotateAbout(p, {s.x / 2, s.y / 2}, widgetAngle(n));
        const Vec pos = boxPos(n);
        p = {p.x + pos.x, p.y + pos.y};
        if (it + 1 != c.rend())
        {
            const Vec off = contentOffset(**(it + 1));
            p = {p.x + off.x, p.y + off.y};
        }
    }
    return p;
}

Vec toWidget(const SceneDoc& doc, const SceneWidget& w, Vec screen)
{
    const std::vector<const SceneWidget*> c = chain(doc, w);
    Vec p = screen;
    for (std::size_t i = 0; i < c.size(); ++i)
    {
        const SceneWidget& n = *c[i];
        const Vec pos = boxPos(n);
        p = {p.x - pos.x, p.y - pos.y};
        const Vec s = drawnSize(n);
        p = rotateAbout(p, {s.x / 2, s.y / 2}, -widgetAngle(n));
        if (i + 1 < c.size())
        {
            const Vec off = contentOffset(n);
            p = {p.x - off.x, p.y - off.y};
        }
    }
    return p;
}

std::array<Vec, 4> screenCorners(const SceneDoc& doc, const SceneWidget& w)
{
    const Vec s = drawnSize(w);
    return {toScreen(doc, w, {0, 0}), toScreen(doc, w, {s.x, 0}), toScreen(doc, w, {s.x, s.y}), toScreen(doc, w, {0, s.y})};
}

std::vector<const SceneWidget*> paintOrder(const SceneDoc& doc, const ShownTab& shownTab)
{
    std::vector<const SceneWidget*> out;
    std::set<std::string> visited;
    const std::function<void(const std::optional<std::string>&, std::optional<int>)> visit = [&](const std::optional<std::string>& parent,
                                                                                                std::optional<int> tab) {
        if (parent && !visited.insert(*parent).second)
            return;
        for (const SceneWidget* w : childrenOf(doc, parent, tab))
        {
            out.push_back(w);
            if (isContainer(w->kind()))
                visit(w->uid(), w->kind() == "tabview" ? std::optional(shownTab ? shownTab(*w) : tabValue(w->at("value"))) : std::nullopt);
        }
    };
    visit(std::nullopt, std::nullopt);
    return out;
}

const SceneWidget* widgetAt(const SceneDoc& doc, Vec screen, const ShownTab& shownTab, const std::function<bool(const SceneWidget&)>& pickable)
{
    const std::vector<const SceneWidget*> order = paintOrder(doc, shownTab);
    for (auto it = order.rbegin(); it != order.rend(); ++it)
    {
        const SceneWidget& w = **it;
        if (pickable && !pickable(w))
            continue;
        const Vec local = toWidget(doc, w, screen);
        const Vec s = drawnSize(w);
        if (local.x < 0 || local.y < 0 || local.x >= s.x || local.y >= s.y)
            continue;
        // Containers clip what is inside them.
        const std::vector<const SceneWidget*> c = chain(doc, w);
        const bool clipped = std::any_of(c.begin(), c.end() - 1, [&](const SceneWidget* a) {
            const Vec off = contentOffset(*a);
            const Vec l = toWidget(doc, *a, screen);
            return l.x < 0 || l.y < off.y || l.x >= a->w() || l.y >= a->h();
        });
        if (!clipped)
            return &w;
    }
    return nullptr;
}

std::string usageFor(const SceneWidget& w, std::string_view moduleName)
{
    const std::string module(moduleName);
    const std::string v = module + "." + w.name();
    const std::string kind = w.kind();
    std::string ev;
    if (isEventKind(kind))
    {
        std::string args;
        for (const std::string& a : eventArgs(kind))
            args += (args.empty() ? "" : ", ") + a;
        ev = "\n" + module + ".on(\"" + w.name() + "\", lambda " + args + ": ...)";
    }
    if (kind == "label" || kind == "checkbox" || kind == "textarea")
        return v + ".set_text(\"Hello\")" + ev;
    if (kind == "button")
        return v + "_label.set_text(\"Go\")" + ev;
    if (kind == "bar" || kind == "slider")
        return v + ".set_value(42, False)\n" + v + ".get_value()" + ev;
    if (kind == "arc")
        return v + ".set_value(42)";
    if (kind == "arcline")
        return v + ".set_bg_angles(180, 270)\n" + v + ".set_style_arc_color(lv.color_hex(0xFF0000), 0)";
    if (kind == "rect" || kind == "ellipse" || kind == "panel")
        return v + ".set_style_bg_color(lv.color_hex(0xFF0000), 0)\n" + v + ".add_flag(lv.obj.FLAG.HIDDEN)";
    if (kind == "line")
        return v + ".set_style_line_color(lv.color_hex(0xFF0000), 0)";
    if (kind == "qrcode")
        return module + ".set_qr(\"" + w.name() + "\", \"https://example.com\")";
    if (kind == "led")
        return v + ".on()\n" + v + ".off()";
    if (kind == "list" || kind == "roller" || kind == "dropdown")
        return module + ".set_items(\"" + w.name() + "\", [\"A\", \"B\"])\n" + module + ".selected_text(\"" + w.name() + "\")" + ev;
    if (kind == "chart")
        return v + ".set_next_value(" + v + "_series, 42)\n" + v + ".set_point_count(20)";
    if (kind == "tabview")
        return v + ".set_active(1, False)" + ev;
    if (kind == "switch")
        return v + ".add_state(lv.STATE.CHECKED)" + ev;
    return v + ".add_flag(lv.obj.FLAG.HIDDEN)";
}

} // namespace b2op::scene
