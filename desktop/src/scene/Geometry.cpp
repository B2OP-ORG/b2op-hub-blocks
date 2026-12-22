#include "scene/Geometry.h"

#include "base/JsValue.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace b2op::scene
{

namespace
{

constexpr double kRad = 3.14159265358979323846 / 180;

double crossOf(const Point& a, const Point& b, const Point& c)
{
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
}

} // namespace

// ── Rotation ─────────────────────────────────────────────────────────────────────────────────

double normAngle(double angle)
{
    return std::fmod(std::fmod(jsRound(angle), 360) + 360, 360);
}

Vec rotateVec(double x, double y, double deg)
{
    if (deg == 0)
        return {x, y};
    const double c = std::cos(deg * kRad);
    const double s = std::sin(deg * kRad);
    return {x * c - y * s, x * s + y * c};
}

Box rotatedBounds(const Box& b, double angle)
{
    if (angle == 0 || std::isnan(angle))
        return b;
    const double c = std::abs(std::cos(angle * kRad));
    const double s = std::abs(std::sin(angle * kRad));
    const double w = b.w * c + b.h * s;
    const double h = b.w * s + b.h * c;
    return {b.x + b.w / 2 - w / 2, b.y + b.h / 2 - h / 2, w, h};
}

Vec keepTopLeft(double x, double y, double w0, double h0, double w1, double h1, double angle)
{
    if (angle == 0)
        return {x, y};
    const Vec r = rotateVec((w1 - w0) / 2, (h1 - h0) / 2, angle);
    return {x + r.x - (w1 - w0) / 2, y + r.y - (h1 - h0) / 2};
}

double distToBox(double px, double py, double w, double h)
{
    return std::hypot(std::max(0.0, std::abs(px) - w / 2), std::max(0.0, std::abs(py) - h / 2));
}

// ── Scene ────────────────────────────────────────────────────────────────────────────────────

Vec contentOffset(const SceneWidget& w)
{
    return w.kind() == "tabview" ? Vec{0, w.numberOr("barSize", 20)} : Vec{0, 0};
}

Vec absolutePos(const SceneDoc& doc, const SceneWidget& w)
{
    double x = w.x();
    double y = w.y();
    std::set<std::string> seen;
    const auto parentOf = [&](const SceneWidget& o) -> const SceneWidget* {
        const auto p = o.parent();
        return p ? doc.find(*p) : nullptr;
    };
    for (const SceneWidget* p = parentOf(w); p && seen.insert(p->uid()).second; p = parentOf(*p))
    {
        const Vec off = contentOffset(*p);
        x += p->x() + off.x;
        y += p->y() + off.y;
    }
    return {x, y};
}

std::vector<Point> points(const SceneWidget& w)
{
    std::vector<Point> out;
    const Json& pts = w.at("points");
    if (pts.is_array())
        for (const Json& p : pts)
            if (p.is_array() && p.size() >= 2 && p[0].is_number() && p[1].is_number())
                out.push_back({p[0].get<double>(), p[1].get<double>()});
    return out;
}

void setPoints(SceneWidget& w, const std::vector<Point>& pts)
{
    Json arr = Json::array();
    for (const Point& p : pts)
        arr.push_back(Json::array({base::jsonNumber(p[0]), base::jsonNumber(p[1])}));
    w.json["points"] = arr;
}

Vec lineSize(const SceneWidget& w)
{
    const std::vector<Point> pts = points(w);
    const double lw = w.numberOr("width", 2);
    double mx = 1;
    double my = 1;
    for (const Point& p : pts)
    {
        mx = std::max(mx, p[0]);
        my = std::max(my, p[1]);
    }
    return {mx + lw, my + lw};
}

const std::array<int, 40> kQrCapacityM = {
    14,  26,  42,  62,  84,  106, 122, 152, 180, 213, 251, 287, 331, 362, 412, 450, 504, 560, 624, 666,
    711, 779, 857, 911, 997, 1059, 1125, 1190, 1264, 1370, 1452, 1538, 1628, 1722, 1809, 1911, 1989, 2099, 2213, 2331,
};

QrLayout qrLayout(std::string_view text, double size)
{
    const std::size_t len = text.size();
    int v = 1;
    while (v < 40 && static_cast<std::size_t>(kQrCapacityM[static_cast<std::size_t>(v - 1)]) < len)
        ++v;
    const int scale = std::max(1, static_cast<int>(std::floor(size / (17 + 4 * v))));
    // LVGL then picks the largest version that still fits at that scale.
    while (v < 40 && (21 + 4 * v) * scale <= size)
        ++v;
    const int modules = 17 + 4 * v;
    return {modules, scale, modules * scale};
}

Vec drawnSize(const SceneWidget& w)
{
    if (w.kind() == "line")
        return lineSize(w);
    if (w.kind() == "qrcode")
    {
        const int s = qrLayout(w.text("text"), std::min(w.w(), w.h())).px;
        return {static_cast<double>(s), static_cast<double>(s)};
    }
    return {w.w(), w.h()};
}

Vec parentArea(const SceneDoc& doc, const SceneWidget& w)
{
    const auto parent = w.parent();
    const SceneWidget* p = parent ? doc.find(*parent) : nullptr;
    if (!p)
        return {kScreenWidth, kScreenHeight};
    const Vec off = contentOffset(*p);
    return {p->w() - off.x, p->h() - off.y};
}

double widgetAngle(const SceneWidget& w)
{
    if (w.kind() == "line")
        return 0;
    const Json& a = w.at("angle");
    if (a.is_null())
        return 0;
    return normAngle(a.is_number() ? a.get<double>() : NAN);
}

double ancestorAngle(const SceneDoc& doc, const SceneWidget& w)
{
    double a = 0;
    std::set<std::string> seen;
    auto parent = w.parent();
    for (const SceneWidget* p = parent ? doc.find(*parent) : nullptr; p && seen.insert(p->uid()).second;)
    {
        a += widgetAngle(*p);
        const auto next = p->parent();
        p = next ? doc.find(*next) : nullptr;
    }
    return a;
}

Box coveredBox(const SceneWidget& w)
{
    const Vec s = drawnSize(w);
    return rotatedBounds({w.x(), w.y(), s.x, s.y}, widgetAngle(w));
}

bool isOutside(const SceneDoc& doc, const SceneWidget& w)
{
    const Vec a = parentArea(doc, w);
    const Box b = coveredBox(w);
    return b.x >= a.x || b.y >= a.y || b.x + b.w <= 0 || b.y + b.h <= 0;
}

Vec clampedPos(const SceneDoc& doc, const SceneWidget& w)
{
    const Vec a = parentArea(doc, w);
    const Box b = coveredBox(w);
    return {jsRound(w.x() + std::min(std::max(0.0, b.x), std::max(0.0, a.x - b.w)) - b.x),
            jsRound(w.y() + std::min(std::max(0.0, b.y), std::max(0.0, a.y - b.h)) - b.y)};
}

SceneWidget rotateLine(SceneWidget w, double deg)
{
    const std::vector<Point> pts = points(w);
    if (pts.empty() || deg == 0)
        return w;
    double minX = std::numeric_limits<double>::infinity(), maxX = -minX, minY = minX, maxY = -minX;
    for (const Point& p : pts)
    {
        minX = std::min(minX, p[0]);
        maxX = std::max(maxX, p[0]);
        minY = std::min(minY, p[1]);
        maxY = std::max(maxY, p[1]);
    }
    const double cx = (minX + maxX) / 2;
    const double cy = (minY + maxY) / 2;
    std::vector<Point> turned;
    for (const Point& p : pts)
    {
        const Vec r = rotateVec(p[0] - cx, p[1] - cy, deg);
        turned.push_back({jsRound(cx + r.x), jsRound(cy + r.y)});
    }
    setPoints(w, turned);
    return normalizeLine(std::move(w));
}

SceneWidget normalizeLine(SceneWidget w)
{
    std::vector<Point> pts = points(w);
    if (pts.empty())
        return w;
    double mx = std::numeric_limits<double>::infinity(), my = mx;
    for (const Point& p : pts)
    {
        mx = std::min(mx, p[0]);
        my = std::min(my, p[1]);
    }
    if (mx == 0 && my == 0)
        return w;
    w.json["x"] = base::jsonNumber(w.x() + mx);
    w.json["y"] = base::jsonNumber(w.y() + my);
    for (Point& p : pts)
        p = {p[0] - mx, p[1] - my};
    setPoints(w, pts);
    return w;
}

namespace
{

double segDist(const Point& p, const Point& a, const Point& b)
{
    const double dx = b[0] - a[0];
    const double dy = b[1] - a[1];
    const double len2 = dx * dx + dy * dy;
    const double t = len2 != 0 ? std::max(0.0, std::min(1.0, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / len2)) : 0;
    return std::hypot(p[0] - (a[0] + t * dx), p[1] - (a[1] + t * dy));
}

std::vector<Point> dedupe(const std::vector<Point>& pts)
{
    std::vector<Point> out;
    for (std::size_t i = 0; i < pts.size(); ++i)
        if (i == 0 || pts[i] != pts[i - 1])
            out.push_back(pts[i]);
    return out;
}

} // namespace

std::vector<Point> simplifyPoints(const std::vector<Point>& pts, double eps)
{
    const auto rounded = [](std::vector<Point> v) {
        for (Point& p : v)
            p = {jsRound(p[0]), jsRound(p[1])};
        return dedupe(v);
    };
    if (pts.size() < 3)
        return rounded(pts);
    std::vector<Point> out{pts[0]};
    const std::function<void(std::size_t, std::size_t)> rdp = [&](std::size_t a, std::size_t b) {
        std::ptrdiff_t far = -1;
        double dist = eps;
        for (std::size_t i = a + 1; i < b; ++i)
        {
            const double d = segDist(pts[i], pts[a], pts[b]);
            if (d > dist)
            {
                dist = d;
                far = static_cast<std::ptrdiff_t>(i);
            }
        }
        if (far < 0)
        {
            out.push_back(pts[b]);
            return;
        }
        rdp(a, static_cast<std::size_t>(far));
        rdp(static_cast<std::size_t>(far), b);
    };
    rdp(0, pts.size() - 1);
    return rounded(out);
}

double sweepOf(double a0, double a1)
{
    if (a1 - a0 == 360)
        return 360;
    return std::fmod(std::fmod(a1 - a0, 360) + 360, 360);
}

Circle lvArcCircle(double w, double h)
{
    const double r = std::floor(std::min(w, h) / 2);
    return {r, r, r};
}

std::optional<Stretch> arcStretch(const SceneWidget& w)
{
    const std::string kind = w.kind();
    if (kind != "arcline" && !(kind == "arc" && w.truthy("stretch")))
        return std::nullopt;
    const double s = std::max(1.0, std::min(w.w(), w.h()));
    return Stretch{s, jsRound((w.w() * 256) / s), jsRound((w.h() * 256) / s)};
}

std::vector<Point> linePoints(const SceneWidget& w)
{
    std::vector<Point> pts = points(w);
    if (w.truthy("closed") && pts.size() > 2)
        pts.push_back(pts[0]);
    return pts;
}

std::vector<double> triangulate(const std::vector<Point>& input)
{
    std::vector<Point> pts;
    for (std::size_t i = 0; i < input.size(); ++i)
        if (i == 0 || input[i] != input[i - 1])
            pts.push_back(input[i]);
    if (pts.size() > 1 && pts.front() == pts.back())
        pts.pop_back();
    if (pts.size() < 3)
        return {};
    double area = 0;
    for (std::size_t i = 0; i < pts.size(); ++i)
    {
        const Point& a = pts[i];
        const Point& b = pts[(i + 1) % pts.size()];
        area += a[0] * b[1] - b[0] * a[1];
    }
    std::vector<std::size_t> idx(pts.size());
    for (std::size_t i = 0; i < idx.size(); ++i)
        idx[i] = i;
    if (area < 0)
        std::reverse(idx.begin(), idx.end());
    const auto inside = [](const Point& p, const Point& a, const Point& b, const Point& c) {
        return crossOf(a, b, p) >= 0 && crossOf(b, c, p) >= 0 && crossOf(c, a, p) >= 0;
    };
    std::vector<double> out;
    const auto emit = [&](const Point& p) {
        out.push_back(p[0]);
        out.push_back(p[1]);
    };
    long guard = static_cast<long>(idx.size() * idx.size());
    while (idx.size() > 3 && guard-- > 0)
    {
        bool cut = false;
        for (std::size_t i = 0; i < idx.size(); ++i)
        {
            const std::size_t ia = idx[(i + idx.size() - 1) % idx.size()], ib = idx[i], ic = idx[(i + 1) % idx.size()];
            const Point &a = pts[ia], &b = pts[ib], &c = pts[ic];
            if (crossOf(a, b, c) <= 0)
                continue; // reflex or flat corner
            bool blocked = false;
            for (std::size_t j : idx)
                if (j != ia && j != ib && j != ic && inside(pts[j], a, b, c))
                    blocked = true;
            if (blocked)
                continue;
            emit(a);
            emit(b);
            emit(c);
            idx.erase(idx.begin() + static_cast<std::ptrdiff_t>(i));
            cut = true;
            break;
        }
        if (!cut)
            break;
    }
    for (std::size_t i = 1; i + 1 < idx.size(); ++i)
    {
        emit(pts[idx[0]]);
        emit(pts[idx[i]]);
        emit(pts[idx[i + 1]]);
    }
    return out;
}

std::optional<Box> effectiveCrop(const SceneWidget& w)
{
    const std::string kind = w.kind();
    const Json& crop = w.at("crop");
    if (!crop.is_object() || (kind != "arc" && kind != "arcline"))
        return std::nullopt;
    const auto part = [&](const char* key) { return crop.contains(key) && crop[key].is_number() ? crop[key].get<double>() : NAN; };
    const double x = std::max(0.0, std::min(w.w() - 1, jsRound(part("x"))));
    const double y = std::max(0.0, std::min(w.h() - 1, jsRound(part("y"))));
    const double cw = std::max(1.0, std::min(w.w() - x, jsRound(part("w"))));
    const double ch = std::max(1.0, std::min(w.h() - y, jsRound(part("h"))));
    if (x == 0 && y == 0 && cw == w.w() && ch == w.h())
        return std::nullopt;
    return Box{x, y, cw, ch};
}

Box dragCropEdge(const SceneWidget& w, int edge, double dx, double dy)
{
    const Box c = effectiveCrop(w).value_or(Box{0, 0, w.w(), w.h()});
    double l = c.x, t = c.y, r = c.x + c.w, b = c.y + c.h;
    if (edge == 0)
        l = std::max(0.0, std::min(r - 1, jsRound(l + dx)));
    if (edge == 1)
        t = std::max(0.0, std::min(b - 1, jsRound(t + dy)));
    if (edge == 2)
        r = std::min(w.w(), std::max(l + 1, jsRound(r + dx)));
    if (edge == 3)
        b = std::min(w.h(), std::max(t + 1, jsRound(b + dy)));
    return {l, t, r - l, b - t};
}

} // namespace b2op::scene
