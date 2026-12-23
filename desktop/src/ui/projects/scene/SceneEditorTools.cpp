// The scene editor's handles (resize, rotate, line points, crop edges), the drawing tools
// (ports of the web app's SceneCanvas handles, rotateDrag.ts and DrawOverlay.tsx) and the arc
// angle dial (AngleDial.tsx).

#include "SceneEditor.h"

#include "projects/ProjectUi.h"

#include "base/JsValue.h"
#include "i18n/Translations.h"
#include "scene/Geometry.h"
#include "settings/Schema.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/Widgets.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace b2op::ui
{

using base::Json;
using i18n::tr;
using scene::Point;
using scene::SceneDoc;
using scene::SceneWidget;
using scene::Vec;

namespace
{

constexpr std::array<std::array<double, 2>, 8> kResize = {{{0, 0}, {0.5, 0}, {1, 0}, {1, 0.5}, {1, 1}, {0.5, 1}, {0, 1}, {0, 0.5}}};
/// Drags shorter than this (LCD pixels) are clicks: a shape of the default size.
constexpr double kClick = 3;

double snapTo(double v, double step)
{
    return std::round(v / step) * step;
}

double lineOffset(const SceneWidget& w)
{
    return w.kind() == "line" ? w.numberOr("width", 2) / 2 : 0;
}

/// A line's point in its box (the box starts half a stroke up-left of the points).
Vec pointInBox(const SceneWidget& w, Point p)
{
    const double off = lineOffset(w);
    return {p[0] + off, p[1] + off};
}

float distance(ImVec2 a, ImVec2 b)
{
    return std::hypot(a.x - b.x, a.y - b.y);
}

/// Where the rotate handle is: off the top-right corner, away from the middle.
ImVec2 rotateHandle(const SceneView::Stage& stage, const SceneDoc& doc, const SceneWidget& w)
{
    const Vec s = scene::drawnSize(w);
    const ImVec2 corner = stage.toScreen(scene::toScreen(doc, w, {s.x, 0}));
    const ImVec2 middle = stage.toScreen(scene::toScreen(doc, w, {s.x / 2, s.y / 2}));
    const float length = std::max(1.0f, distance(corner, middle));
    const float out = px(w.kind() == "line" ? 20 : 14);
    return {corner.x + (corner.x - middle.x) / length * out, corner.y + (corner.y - middle.y) / length * out};
}

/// Middles of the crop window's edges: left, top, right, bottom.
std::array<Vec, 4> cropEdges(const SceneWidget& w)
{
    const scene::Box c = scene::effectiveCrop(w).value_or(scene::Box{0, 0, w.w(), w.h()});
    return {Vec{c.x, c.y + c.h / 2}, Vec{c.x + c.w / 2, c.y}, Vec{c.x + c.w, c.y + c.h / 2}, Vec{c.x + c.w / 2, c.y + c.h}};
}

bool croppable(const SceneWidget& w)
{
    return (w.kind() == "arc" || w.kind() == "arcline") && w.has("crop") && !w.at("crop").is_null();
}

void dashedLine(ImDrawList& draw, ImVec2 a, ImVec2 b, ImU32 colour, float thickness, float dash)
{
    const float length = distance(a, b);
    for (float t = 0; t < length; t += 2 * dash)
    {
        const float u = std::min(length, t + dash);
        draw.AddLine({a.x + (b.x - a.x) * t / length, a.y + (b.y - a.y) * t / length}, {a.x + (b.x - a.x) * u / length, a.y + (b.y - a.y) * u / length},
                     colour, thickness);
    }
}

} // namespace

// ── Handles ──────────────────────────────────────────────────────────────────────────────────

SceneEditor::Grab SceneEditor::grabAt(const SceneView::Stage& stage, const SceneDoc& doc, const SceneWidget& w, ImVec2 mouse) const
{
    const float reach = px(7);
    if (distance(mouse, rotateHandle(stage, doc, w)) <= reach + px(2))
        return {Grab::Kind::Rotate, 0};
    if (w.kind() == "line")
    {
        const std::vector<Point> pts = scene::points(w);
        for (std::size_t i = 0; i < pts.size(); ++i)
            if (distance(mouse, stage.toScreen(scene::toScreen(doc, w, pointInBox(w, pts[i])))) <= reach)
                return {Grab::Kind::Point, static_cast<int>(i)};
        for (std::size_t i = 0; i + 1 < pts.size(); ++i)
        {
            const Point mid{(pts[i][0] + pts[i + 1][0]) / 2, (pts[i][1] + pts[i + 1][1]) / 2};
            if (distance(mouse, stage.toScreen(scene::toScreen(doc, w, pointInBox(w, mid)))) <= reach)
                return {Grab::Kind::Mid, static_cast<int>(i)};
        }
        return {};
    }
    if (croppable(w))
    {
        const auto edges = cropEdges(w);
        for (std::size_t i = 0; i < edges.size(); ++i)
            if (distance(mouse, stage.toScreen(scene::toScreen(doc, w, edges[i]))) <= reach)
                return {Grab::Kind::Crop, static_cast<int>(i)};
    }
    const Vec s = scene::drawnSize(w);
    for (std::size_t i = 0; i < kResize.size(); ++i)
    {
        const ImVec2 h = stage.toScreen(scene::toScreen(doc, w, {kResize[i][0] * s.x, kResize[i][1] * s.y}));
        if (std::abs(mouse.x - h.x) <= reach && std::abs(mouse.y - h.y) <= reach)
            return {Grab::Kind::Resize, static_cast<int>(i)};
    }
    return {};
}

void SceneEditor::drawHandles(const SceneView::Stage& stage, const SceneDoc& doc, const SceneWidget& w)
{
    ImDrawList& draw = *stage.draw;
    const ImU32 accent = palette().accent;
    const ImU32 white = IM_COL32_WHITE;
    if (w.kind() == "line")
    {
        const std::vector<Point> pts = scene::points(w);
        for (std::size_t i = 0; i + 1 < pts.size(); ++i)
        {
            const Point mid{(pts[i][0] + pts[i + 1][0]) / 2, (pts[i][1] + pts[i + 1][1]) / 2};
            const ImVec2 at = stage.toScreen(scene::toScreen(doc, w, pointInBox(w, mid)));
            draw.AddCircleFilled(at, px(3.5f), palette().panelBg);
            draw.AddCircle(at, px(3.5f), accent, 0, px(1));
        }
        for (const Point& p : pts)
        {
            const ImVec2 at = stage.toScreen(scene::toScreen(doc, w, pointInBox(w, p)));
            draw.AddCircleFilled(at, px(5), accent);
            draw.AddCircle(at, px(5), white, 0, px(1.5f));
        }
    }
    else
    {
        if (croppable(w))
        {
            const scene::Box c = scene::effectiveCrop(w).value_or(scene::Box{0, 0, w.w(), w.h()});
            const std::array<ImVec2, 4> frame = {stage.toScreen(scene::toScreen(doc, w, {c.x, c.y})), stage.toScreen(scene::toScreen(doc, w, {c.x + c.w, c.y})),
                                                 stage.toScreen(scene::toScreen(doc, w, {c.x + c.w, c.y + c.h})),
                                                 stage.toScreen(scene::toScreen(doc, w, {c.x, c.y + c.h}))};
            for (std::size_t i = 0; i < 4; ++i)
                dashedLine(draw, frame[i], frame[(i + 1) % 4], accent, px(1), px(4));
            for (const Vec& e : cropEdges(w))
            {
                const ImVec2 at = stage.toScreen(scene::toScreen(doc, w, e));
                const float r = px(4.5f);
                draw.AddRectFilled({at.x - r, at.y - r}, {at.x + r, at.y + r}, accent, px(2));
                draw.AddRect({at.x - r, at.y - r}, {at.x + r, at.y + r}, white, px(2), px(1));
            }
        }
        const Vec s = scene::drawnSize(w);
        for (const auto& [hx, hy] : kResize)
        {
            const ImVec2 h = stage.toScreen(scene::toScreen(doc, w, {hx * s.x, hy * s.y}));
            const float r = px(4);
            draw.AddRectFilled({h.x - r, h.y - r}, {h.x + r, h.y + r}, accent, px(1));
            draw.AddRect({h.x - r, h.y - r}, {h.x + r, h.y + r}, white, px(1), px(1));
        }
    }
    // The rotate handle, with the angle while it turns.
    const ImVec2 r = rotateHandle(stage, doc, w);
    draw.AddCircleFilled(r, px(8), accent);
    const ImVec2 iconSize = ImGui::CalcTextSize(icons::kRotateCw);
    draw.AddText({r.x - iconSize.x / 2, r.y - iconSize.y / 2}, white, icons::kRotateCw);
    if (m_rotateLabel)
    {
        const std::string label = base::jsNumberToString(*m_rotateLabel) + "°";
        const ImVec2 size = ImGui::CalcTextSize(label.c_str());
        const ImVec2 at{r.x + px(12), r.y - px(10) - size.y};
        draw.AddRectFilled({at.x - px(4), at.y - px(2)}, {at.x + size.x + px(4), at.y + size.y + px(2)}, accent, px(3));
        draw.AddText(at, white, label.c_str());
    }
}

void SceneEditor::dragHandle(const SceneView::Stage& stage, double dx, double dy)
{
    const SceneWidget* from = m_dragFrom.find(m_pressed);
    if (!from)
        return;
    const SceneWidget o = *from;
    SceneDoc next = m_dragFrom;
    SceneWidget& n = *next.find(m_pressed);
    const ImGuiIO& io = ImGui::GetIO();
    const double step = io.KeyShift ? 4 : 1;
    const double frame = scene::ancestorAngle(m_dragFrom, o);
    const Vec own = scene::rotateVec(dx, dy, -(frame + scene::widgetAngle(o)));
    if (m_drag == Drag::Rotate)
    {
        const Vec size = scene::drawnSize(o);
        const settings::Settings& s = m_ui.settings();
        const scene::RotateSnap snap{s.get(settings::kRotateNear), s.get(settings::kRotateFar), s.get(settings::kRotateDistance)};
        const double a = scene::dragAngle(scene::widgetAngle(o), m_pivot, dx, dy, frame, size.x, size.y, stage.zoom, snap);
        // Lines turn their points: they have no angle of their own.
        if (o.kind() == "line")
        {
            n = scene::rotateLine(o, a);
            m_rotateLabel = a > 180 ? a - 360 : a;
        }
        else
        {
            if (a != 0)
                scene::setNumber(n, "angle", a);
            else
                n.json.erase("angle");
            m_rotateLabel = a;
        }
    }
    else if (m_drag == Drag::Crop)
    {
        const scene::Box c = scene::dragCropEdge(o, m_handle, snapTo(own.x, step), snapTo(own.y, step));
        n.json["crop"] = {{"x", base::jsonNumber(c.x)}, {"y", base::jsonNumber(c.y)}, {"w", base::jsonNumber(c.w)}, {"h", base::jsonNumber(c.h)}};
    }
    else if (m_drag == Drag::Point)
    {
        std::vector<Point> pts = scene::points(o);
        if (m_handle < 0 || m_handle >= static_cast<int>(pts.size()))
            return;
        Point& q = pts[static_cast<std::size_t>(m_handle)];
        q = {snapTo(q[0] + own.x, step), snapTo(q[1] + own.y, step)};
        scene::setPoints(n, pts);
        n = scene::normalizeLine(n);
    }
    m_dragDoc = std::move(next);
}

// ── Drawing tools ────────────────────────────────────────────────────────────────────────────

void SceneEditor::setTool(std::string tool)
{
    m_tool = tool == m_tool ? std::string() : std::move(tool);
    m_drawPoints.clear();
    m_drawStart.reset();
    m_penDown = false;
    if (!m_tool.empty())
        m_selection.clear();
}

void SceneEditor::finishPolyline(bool closed)
{
    std::vector<Point> clean;
    for (const Point& q : m_drawPoints)
        if (clean.empty() || clean.back() != q)
            clean.push_back(q);
    m_drawPoints.clear();
    if (clean.size() < 2 || !m_doc)
        return;
    SceneDoc next = *m_doc;
    const std::string uid = scene::addShape(next, {"line", clean, closed && clean.size() >= 3, {}});
    commit(std::move(next));
    m_selection = {uid};
    m_tool.clear();
}

void SceneEditor::drawTool(const SceneView::Stage& stage)
{
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList& draw = *stage.draw;
    const bool hovered = ImGui::IsItemHovered();
    const Vec exact = stage.toScene(io.MousePos);
    const Point q{std::round(exact.x), std::round(exact.y)};
    const auto commitShape = [&](const scene::DrawResult& r) {
        SceneDoc next = *m_doc;
        const std::string uid = scene::addShape(next, r);
        commit(std::move(next));
        m_selection = {uid};
        m_tool.clear();
    };

    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !m_readOnly)
    {
        if (m_tool == "polyline")
        {
            // Clicking the first point again closes the loop.
            if (m_drawPoints.size() >= 3 &&
                distance(io.MousePos, stage.toScreen({m_drawPoints[0][0], m_drawPoints[0][1]})) <= px(7))
            {
                finishPolyline(true);
                return;
            }
            const Point next = !m_drawPoints.empty() && io.KeyShift ? scene::snap45(m_drawPoints.back(), q) : q;
            if (m_drawPoints.empty() || m_drawPoints.back() != next)
                m_drawPoints.push_back(next);
        }
        else if (m_tool == "pen")
        {
            m_drawPoints = {{exact.x, exact.y}};
            m_penDown = true;
        }
        else
            m_drawStart = q;
    }
    if (m_tool == "pen" && m_penDown && ImGui::IsItemActive())
    {
        const Point last = m_drawPoints.back();
        if (std::hypot(exact.x - last[0], exact.y - last[1]) >= 0.5)
            m_drawPoints.push_back({exact.x, exact.y});
    }
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
    {
        if (m_tool == "pen" && m_penDown)
        {
            m_penDown = false;
            const std::vector<Point> simple = scene::simplifyPoints(m_drawPoints, 0.8);
            m_drawPoints.clear();
            if (simple.size() >= 2)
                commitShape({"line", simple, false, {}});
            return;
        }
        if (m_drawStart)
        {
            const Point start = *m_drawStart;
            m_drawStart.reset();
            const bool click = std::hypot(q[0] - start[0], q[1] - start[1]) < kClick;
            if (m_tool == "line")
                commitShape({"line", {start, click ? Point{start[0] + 40, start[1]} : io.KeyShift ? scene::snap45(start, q) : q}, false, {}});
            else
            {
                const Json d = scene::defaultsFor(m_tool);
                commitShape({m_tool, {}, false,
                             click ? scene::Box{start[0], start[1], d.value("w", 32.0), d.value("h", 32.0)} : scene::boxOf(start, q, io.KeyShift)});
            }
            return;
        }
    }
    if (m_tool == "polyline" && hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
    {
        finishPolyline(false);
        return;
    }
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && m_tool == "polyline" && !m_drawPoints.empty())
        ImGui::OpenPopup("drawmenu");
    if (ImGui::BeginPopup("drawmenu"))
    {
        if (ImGui::MenuItem(tr("sceneEditor.finish").c_str(), "Enter"))
            finishPolyline(false);
        if (ImGui::MenuItem(tr("sceneEditor.closeLoop").c_str(), tr("sceneEditor.closeLoopHint").c_str(), false, m_drawPoints.size() >= 3))
            finishPolyline(true);
        ImGui::Separator();
        if (ImGui::MenuItem(tr("sceneEditor.undoPoint").c_str(), "Backspace") && !m_drawPoints.empty())
            m_drawPoints.pop_back();
        if (ImGui::MenuItem(tr("common.cancel").c_str(), "Esc"))
            m_drawPoints.clear();
        ImGui::EndPopup();
    }

    // The shape so far.
    const ImU32 stroke = palette().accent;
    const float width = 2 * stage.zoom;
    const auto at = [&](Point p) { return stage.toScreen({p[0], p[1]}); };
    if (m_tool == "polyline" && !m_drawPoints.empty())
    {
        std::vector<ImVec2> line;
        for (const Point& p : m_drawPoints)
            line.push_back(at(p));
        line.push_back(at(io.KeyShift ? scene::snap45(m_drawPoints.back(), q) : q));
        draw.AddPolyline(line.data(), static_cast<int>(line.size()), stroke, width, ImDrawFlags_None);
        for (const Point& p : m_drawPoints)
            draw.AddCircleFilled(at(p), px(4), stroke);
    }
    else if (m_tool == "pen" && !m_drawPoints.empty())
    {
        std::vector<ImVec2> line;
        for (const Point& p : m_drawPoints)
            line.push_back(at(p));
        draw.AddPolyline(line.data(), static_cast<int>(line.size()), stroke, width, ImDrawFlags_None);
    }
    else if (m_drawStart && ImGui::IsItemActive())
    {
        const Point start = *m_drawStart;
        if (m_tool == "line")
            draw.AddLine(at(start), at(io.KeyShift ? scene::snap45(start, q) : q), stroke, width);
        else
        {
            const scene::Box b = scene::boxOf(start, q, io.KeyShift);
            const ImVec2 a = at({b.x, b.y});
            const ImVec2 c = at({b.x + b.w, b.y + b.h});
            const ImU32 fill = withAlpha(stroke, 0.33f);
            if (m_tool == "rect")
            {
                draw.AddRectFilled(a, c, fill);
                draw.AddRect(a, c, stroke, 0, px(1));
            }
            else if (m_tool == "ellipse")
            {
                const float r = static_cast<float>(std::min(b.w, b.h) / 2) * stage.zoom;
                draw.AddRectFilled(a, c, fill, r);
                draw.AddRect(a, c, stroke, r, px(1));
            }
            else
            {
                dashedLine(draw, a, {c.x, a.y}, stroke, px(1), px(4));
                dashedLine(draw, {c.x, a.y}, c, stroke, px(1), px(4));
                dashedLine(draw, c, {a.x, c.y}, stroke, px(1), px(4));
                dashedLine(draw, {a.x, c.y}, a, stroke, px(1), px(4));
                const float r = static_cast<float>(std::max(0.0, std::min(b.w, b.h) / 2 - 1.5)) * stage.zoom;
                draw.PathArcTo({(a.x + c.x) / 2, (a.y + c.y) / 2}, r, std::numbers::pi_v<float>, 2 * std::numbers::pi_v<float>);
                draw.PathStroke(stroke, 3 * stage.zoom, ImDrawFlags_None);
            }
        }
    }
    if (hovered)
        tooltip(tr("sceneEditor.drawHint", {{"hint", tr("scene.draw." + m_tool + "Hint")}}));
}

// ── The arc's angle dial ─────────────────────────────────────────────────────────────────────

void SceneEditor::drawAngleDial(const SceneWidget& w)
{
    const double start0 = w.numberOr("startAngle", w.kind() == "arc" ? 135 : 180);
    const double end0 = w.numberOr("endAngle", w.kind() == "arc" ? 45 : 0);
    const double rotation = w.numberOr("rotation", 0);
    const float size = px(112);
    const float radius = px(40);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (ImGui::GetContentRegionAvail().x - size) / 2));
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("dial", {size, size});
    const ImVec2 c{origin.x + size / 2, origin.y + size / 2};
    const auto norm = [](double a) { return std::fmod(std::fmod(std::round(a), 360) + 360, 360); };
    const auto point = [&](double a, float r) {
        const double rad = a * std::numbers::pi / 180;
        return ImVec2{c.x + r * static_cast<float>(std::cos(rad)), c.y + r * static_cast<float>(std::sin(rad))};
    };
    const ImGuiIO& io = ImGui::GetIO();
    const double start = m_dialHandle == 0 ? m_dialAngle : start0;
    const double end = m_dialHandle == 1 ? m_dialAngle : end0;
    if (ImGui::IsItemActivated())
    {
        const float toStart = distance(io.MousePos, point(start0 + rotation, radius));
        const float toEnd = distance(io.MousePos, point(end0 + rotation, radius));
        if (std::min(toStart, toEnd) <= px(12))
        {
            m_dialHandle = toStart < toEnd ? 0 : 1;
            m_dialAngle = m_dialHandle == 0 ? start0 : end0;
        }
    }
    if (ImGui::IsItemActive() && m_dialHandle >= 0)
    {
        const double deg = std::atan2(io.MousePos.y - c.y, io.MousePos.x - c.x) * 180 / std::numbers::pi - rotation;
        const double step = io.KeyShift ? 1 : 5;
        m_dialAngle = norm(std::round(deg / step) * step);
    }
    if (ImGui::IsItemDeactivated() && m_dialHandle >= 0)
    {
        // Equal angles draw nothing in LVGL: the end goes a step on.
        const int which = m_dialHandle;
        double a = m_dialAngle;
        if (which == 1 && a == start0)
            a = norm(start0 + 5);
        else if (which == 0 && a == end0)
            a = norm(end0 - 5);
        if (which == 1 && a == 0 && start0 == 0)
            a = 360;
        m_dialHandle = -1;
        updateSelected([&](const SceneWidget&) { return Json{{which == 0 ? "startAngle" : "endAngle", base::jsonNumber(a)}}; }, "dial");
    }
    if (ImGui::IsItemHovered() && m_dialHandle < 0)
        tooltip(tr("sceneEditor.angleStart", {{"angle", base::jsNumberToString(start0)}}) + "\n" +
                tr("sceneEditor.angleEnd", {{"angle", base::jsNumberToString(end0)}}));

    ImDrawList& draw = *ImGui::GetWindowDrawList();
    draw.AddCircle(c, radius, palette().border, 0, px(8));
    for (const double a : {0.0, 90.0, 180.0, 270.0})
        draw.AddLine(point(a, radius + px(7)), point(a, radius + px(11)), palette().dimText, px(1.5f));
    const double span = scene::sweepOf(start, end);
    if (span > 0)
    {
        const float a0 = static_cast<float>((start + rotation) * std::numbers::pi / 180);
        draw.PathArcTo(c, radius, a0, a0 + static_cast<float>(span * std::numbers::pi / 180));
        draw.PathStroke(withAlpha(palette().accent, 0.85f), px(8), ImDrawFlags_None);
    }
    const std::string label = base::jsNumberToString(span) + "°";
    const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
    draw.AddText({c.x - ts.x / 2, c.y - ts.y / 2}, palette().text, label.c_str());
    draw.AddCircleFilled(point(end + rotation, radius), px(7), palette().panelBg);
    draw.AddCircle(point(end + rotation, radius), px(7), palette().accent, 0, px(2.5f));
    draw.AddCircleFilled(point(start + rotation, radius), px(7), palette().accent);
    draw.AddCircle(point(start + rotation, radius), px(7), palette().accent, 0, px(2.5f));
}

} // namespace b2op::ui
