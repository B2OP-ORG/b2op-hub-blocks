#include "BlockPainter.h"

#include "ui/Icons.h"
#include "ui/Look.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <numbers>

namespace b2op::ui
{

using blocks::Block;
using blocks::BlockLayout;
using blocks::FieldBox;
using blocks::FieldLook;
using blocks::Path;
using blocks::PathCommand;
using blocks::Point;

namespace
{

ImU32 colourOf(const blocks::Colour& c)
{
    return IM_COL32(c.r, c.g, c.b, c.a);
}

ImU32 componentOr(const blocks::Theme& theme, const char* name, ImU32 fallback)
{
    const auto it = theme.components.find(name);
    return it != theme.components.end() ? colourOf(it->second) : fallback;
}

/// Blockly's text colour of fields on white (zelos CSS).
constexpr ImU32 kFieldText = IM_COL32(0x57, 0x5E, 0x75, 0xFF);
constexpr ImU32 kWhite = IM_COL32(0xFF, 0xFF, 0xFF, 0xFF);

} // namespace

namespace
{

/// Without direction marks (Blockly's options for < and >): a browser draws them with no width,
/// our font would draw a box.
std::string_view visible(std::string_view text, std::string& buffer)
{
    if (text.find("\xe2\x80") == std::string_view::npos)
        return text;
    buffer.assign(text);
    for (std::string_view mark : {"\u200e", "\u200f", "\u200b"})
        for (std::size_t at; (at = buffer.find(mark)) != std::string::npos;)
            buffer.erase(at, mark.size());
    return buffer;
}

} // namespace

// ── Text ─────────────────────────────────────────────────────────────────────────────────────

BlockTextMeasurer::BlockTextMeasurer(double sizePt) : m_size(static_cast<float>(sizePt * 4.0 / 3.0))
{
    // Blockly measures "Hg" in a box: whole pixels for the line and the baseline.
    ImFontBaked* baked = fonts().bold->GetFontBaked(m_size);
    m_height = std::round(baked->Ascent - baked->Descent);
    m_baseline = std::round(baked->Ascent);
}

double BlockTextMeasurer::width(std::string_view text) const
{
    std::string buffer;
    text = visible(text, buffer);
    if (text.empty())
        return 0;
    return fonts().bold->CalcTextSizeA(m_size, FLT_MAX, 0, text.data(), text.data() + text.size()).x;
}

BlockAreaColours blockAreaColours(const blocks::Theme& theme, bool dark)
{
    BlockAreaColours c{};
    if (!dark)
    {
        c.background = componentOr(theme, "workspaceBackgroundColour", IM_COL32(0xFB, 0xF7, 0xEE, 0xFF));
        c.grid = colourOf(theme.gridColour);
    }
    else
    {
        c.background = palette().appBg;
        c.grid = withAlpha(palette().border, 0.9f);
    }
    c.fieldText = kFieldText;
    c.fieldBox = kWhite;
    c.placeholder = IM_COL32(0x9E, 0x9E, 0x9E, 0xFF);
    c.placeholderText = kWhite;
    c.disabled = IM_COL32(0xAA, 0xAA, 0xAA, 0xFF);
    return c;
}

// ── Geometry ─────────────────────────────────────────────────────────────────────────────────

std::vector<std::vector<ImVec2>> flattenPath(const Path& path, float tolerance)
{
    using Op = PathCommand::Op;
    std::vector<std::vector<ImVec2>> out;
    std::vector<ImVec2> current;
    ImVec2 at{0, 0};
    const auto finish = [&] {
        if (current.size() > 2)
            out.push_back(std::move(current));
        current.clear();
    };
    const auto lineTo = [&](ImVec2 p) {
        if (current.empty())
            current.push_back(at);
        at = p;
        current.push_back(p);
    };
    for (const PathCommand& c : path)
    {
        const float a = static_cast<float>(c.a), b = static_cast<float>(c.b);
        switch (c.op)
        {
        case Op::MoveBy:
        case Op::MoveTo:
            if (current.size() > 1)
                finish();
            current.clear();
            at = c.op == Op::MoveBy ? ImVec2{at.x + a, at.y + b} : ImVec2{a, b};
            break;
        case Op::LineBy:
            lineTo({at.x + a, at.y + b});
            break;
        case Op::H:
            lineTo({a, at.y});
            break;
        case Op::V:
            lineTo({at.x, a});
            break;
        case Op::HBy:
            lineTo({at.x + a, at.y});
            break;
        case Op::VBy:
            lineTo({at.x, at.y + a});
            break;
        case Op::CurveBy:
        {
            const ImVec2 p0 = at;
            const ImVec2 p1{at.x + a, at.y + b};
            const ImVec2 p2{at.x + static_cast<float>(c.c), at.y + static_cast<float>(c.d)};
            const ImVec2 p3{at.x + static_cast<float>(c.e), at.y + static_cast<float>(c.f)};
            const auto len = [](ImVec2 u, ImVec2 v) { return std::hypot(v.x - u.x, v.y - u.y); };
            const float length = len(p0, p1) + len(p1, p2) + len(p2, p3);
            const int steps = std::clamp(static_cast<int>(std::ceil(length / tolerance)), 1, 16);
            for (int i = 1; i <= steps; ++i)
            {
                const float t = static_cast<float>(i) / static_cast<float>(steps);
                const float u = 1 - t;
                lineTo({u * u * u * p0.x + 3 * u * u * t * p1.x + 3 * u * t * t * p2.x + t * t * t * p3.x,
                        u * u * u * p0.y + 3 * u * u * t * p1.y + 3 * u * t * t * p2.y + t * t * t * p3.y});
            }
            break;
        }
        case Op::ArcBy:
        {
            // SVG arc with rx = ry = r, no rotation, the small arc, `sweep` as in SVG.
            float r = std::abs(a);
            const ImVec2 p0 = at;
            const ImVec2 p1{at.x + b, at.y + static_cast<float>(c.c)};
            const float x1 = (p0.x - p1.x) / 2, y1 = (p0.y - p1.y) / 2;
            const float d2 = x1 * x1 + y1 * y1;
            if (d2 == 0)
                break;
            if (r * r < d2)
                r = std::sqrt(d2);
            const float sign = c.sweep == 1 ? 1.0f : -1.0f; // SVG: + when the large-arc flag (0) differs from sweep
            const float k = sign * std::sqrt(std::max(0.0f, (r * r - d2) / d2));
            const float cx = k * y1, cy = -k * x1;
            const ImVec2 centre{cx + (p0.x + p1.x) / 2, cy + (p0.y + p1.y) / 2};
            const float start = std::atan2((y1 - cy) / r, (x1 - cx) / r);
            const float end = std::atan2((-y1 - cy) / r, (-x1 - cx) / r);
            float delta = end - start;
            constexpr float pi = std::numbers::pi_v<float>;
            if (c.sweep == 0 && delta > 0)
                delta -= 2 * pi;
            else if (c.sweep == 1 && delta < 0)
                delta += 2 * pi;
            const int steps = std::clamp(static_cast<int>(std::ceil(std::abs(delta) * r / tolerance)), 1, 32);
            for (int i = 1; i < steps; ++i)
            {
                const float angle = start + delta * static_cast<float>(i) / static_cast<float>(steps);
                lineTo({centre.x + r * std::cos(angle), centre.y + r * std::sin(angle)});
            }
            lineTo(p1);
            break;
        }
        case Op::Close:
            finish();
            break;
        }
    }
    finish();
    return out;
}

namespace
{

float cross(ImVec2 o, ImVec2 a, ImVec2 b)
{
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

bool inside(ImVec2 p, ImVec2 a, ImVec2 b, ImVec2 c, float orientation)
{
    return cross(a, b, p) * orientation >= 0 && cross(b, c, p) * orientation >= 0 && cross(c, a, p) * orientation >= 0;
}

} // namespace

std::vector<unsigned> triangulate(const std::vector<ImVec2>& points)
{
    std::vector<unsigned> out;
    std::vector<unsigned> remaining;
    // Without repeated and collinear points, which have no ears.
    for (unsigned i = 0; i < points.size(); ++i)
    {
        if (!remaining.empty())
        {
            const ImVec2 last = points[remaining.back()];
            if (std::abs(last.x - points[i].x) < 1e-4f && std::abs(last.y - points[i].y) < 1e-4f)
                continue;
        }
        remaining.push_back(i);
    }
    while (remaining.size() > 1 && std::abs(points[remaining.front()].x - points[remaining.back()].x) < 1e-4f &&
           std::abs(points[remaining.front()].y - points[remaining.back()].y) < 1e-4f)
        remaining.pop_back();
    float area = 0;
    for (std::size_t i = 0; i < remaining.size(); ++i)
    {
        const ImVec2 p = points[remaining[i]], q = points[remaining[(i + 1) % remaining.size()]];
        area += p.x * q.y - q.x * p.y;
    }
    const float orientation = area >= 0 ? 1.0f : -1.0f;
    int guard = 0;
    while (remaining.size() > 3 && guard < 100000)
    {
        ++guard;
        bool clipped = false;
        const std::size_t n = remaining.size();
        for (std::size_t i = 0; i < n; ++i)
        {
            const unsigned ia = remaining[(i + n - 1) % n], ib = remaining[i], ic = remaining[(i + 1) % n];
            const ImVec2 a = points[ia], b = points[ib], c = points[ic];
            const float turn = cross(a, b, c) * orientation;
            if (std::abs(cross(a, b, c)) < 1e-6f)
            {
                // Collinear: no triangle, just drop the middle point.
                remaining.erase(remaining.begin() + static_cast<std::ptrdiff_t>(i));
                clipped = true;
                break;
            }
            if (turn < 0)
                continue;
            bool ear = true;
            for (std::size_t j = 0; j < n && ear; ++j)
            {
                const unsigned ip = remaining[j];
                if (ip == ia || ip == ib || ip == ic)
                    continue;
                const ImVec2 p = points[ip];
                if ((p.x == a.x && p.y == a.y) || (p.x == b.x && p.y == b.y) || (p.x == c.x && p.y == c.y))
                    continue;
                ear = !inside(p, a, b, c, orientation);
            }
            if (!ear)
                continue;
            out.insert(out.end(), {ia, ib, ic});
            remaining.erase(remaining.begin() + static_cast<std::ptrdiff_t>(i));
            clipped = true;
            break;
        }
        if (!clipped)
        {
            // Not a simple polygon after all: a fan is the best left.
            for (std::size_t i = 1; i + 1 < remaining.size(); ++i)
                out.insert(out.end(), {remaining[0], remaining[i], remaining[i + 1]});
            return out;
        }
    }
    if (remaining.size() == 3)
        out.insert(out.end(), {remaining[0], remaining[1], remaining[2]});
    return out;
}

// ── Painter ──────────────────────────────────────────────────────────────────────────────────

const BlockPainter::Shape& BlockPainter::shapeOf(const Block& block, const BlockLayout& layout, float scale)
{
    // Detail in half steps of zoom: finer curves when larger.
    const int detail = static_cast<int>(std::round(std::log2(std::max(scale, 0.01f)) * 2));
    Shape& shape = m_shapes[&block];
    if (shape.layout == &layout && shape.detail == detail)
        return shape;
    shape.layout = &layout;
    shape.detail = detail;
    const float tolerance = 1.5f / std::pow(2.0f, static_cast<float>(detail) / 2);
    const auto polygons = [&](const Path& path) {
        std::vector<Polygon> out;
        for (auto& points : flattenPath(path, tolerance))
        {
            Polygon polygon;
            polygon.triangles = triangulate(points);
            polygon.points = std::move(points);
            out.push_back(std::move(polygon));
        }
        return out;
    };
    shape.outline = polygons(layout.outline);
    shape.holes.clear();
    for (const blocks::InputHole& hole : layout.holes)
    {
        auto more = polygons(hole.path);
        shape.holes.insert(shape.holes.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
    }
    return shape;
}

namespace
{

void fillPolygon(ImDrawList& draw, const std::vector<ImVec2>& points, const std::vector<unsigned>& triangles, ImVec2 origin, float scale, ImU32 colour)
{
    if (triangles.empty() || points.size() < 3)
        return;
    draw.PrimReserve(static_cast<int>(triangles.size()), static_cast<int>(points.size()));
    const ImVec2 uv = draw._Data->TexUvWhitePixel;
    const unsigned base = draw._VtxCurrentIdx;
    for (const ImVec2& p : points)
        draw.PrimWriteVtx({origin.x + p.x * scale, origin.y + p.y * scale}, uv, colour);
    for (unsigned index : triangles)
        draw.PrimWriteIdx(static_cast<ImDrawIdx>(base + index));
}

void strokePolygon(ImDrawList& draw, const std::vector<ImVec2>& points, ImVec2 origin, float scale, ImU32 colour, float thickness)
{
    static std::vector<ImVec2> screen;
    screen.resize(points.size());
    for (std::size_t i = 0; i < points.size(); ++i)
        screen[i] = {origin.x + points[i].x * scale, origin.y + points[i].y * scale};
    draw.AddPolyline(screen.data(), static_cast<int>(screen.size()), colour, thickness, ImDrawFlags_Closed);
}

/// Blockly's dropdown arrow (a white caret) in a square of `size` pixels.
void drawArrow(ImDrawList& draw, ImVec2 at, float size, ImU32 colour)
{
    const float s = size / 12;
    draw.PathLineTo({at.x + 2.5f * s, at.y + 4.5f * s});
    draw.PathLineTo({at.x + 6.0f * s, at.y + 8.0f * s});
    draw.PathLineTo({at.x + 9.5f * s, at.y + 4.5f * s});
    draw.PathStroke(colour, 1.6f * s);
}

} // namespace

void BlockPainter::drawGrid(ImDrawList& draw, const blocks::Theme& theme, const BlockView& view, const ImRect& clip, ImU32 colour)
{
    const float spacing = theme.gridSpacing * view.scale;
    if (spacing < 6)
        return;
    const float half = theme.gridLength * view.scale / 2;
    const float startX = view.origin.x + std::ceil((clip.Min.x - view.origin.x) / spacing) * spacing;
    const float startY = view.origin.y + std::ceil((clip.Min.y - view.origin.y) / spacing) * spacing;
    const float thickness = std::max(1.0f, view.scale);
    for (float y = startY; y < clip.Max.y; y += spacing)
        for (float x = startX; x < clip.Max.x; x += spacing)
        {
            draw.AddRectFilled({x - half, y - thickness / 2}, {x + half, y + thickness / 2}, colour);
            draw.AddRectFilled({x - thickness / 2, y - half}, {x + thickness / 2, y + half}, colour);
        }
}

void BlockPainter::draw(ImDrawList& draw, blocks::Workspace& workspace, blocks::LayoutCache& layouts, const BlockView& view,
                        const ImRect& clip, const BlockAreaColours& colours)
{
    m_drawn = 0;
    m_positions.clear();
    for (Block* top : workspace.topBlocks())
        layouts.positions(*top, m_positions);
    // Forget shapes of blocks that are gone or changed.
    std::erase_if(m_shapes, [&](const auto& entry) { return !m_positions.contains(entry.first); });
    for (Block* top : workspace.topBlocks())
    {
        const Point at = m_positions[top];
        const Point size = layouts.stackSize(*top);
        const ImVec2 min = view.toScreen(at);
        const ImVec2 max = view.toScreen({at.x + size.x, at.y + size.y});
        if (max.x < clip.Min.x || max.y < clip.Min.y || min.x > clip.Max.x || min.y > clip.Max.y)
            continue;
        drawBlock(draw, *top, layouts, view, at, m_positions, colours);
    }
}

void BlockPainter::drawBlock(ImDrawList& draw, Block& block, blocks::LayoutCache& layouts, const BlockView& view, Point at,
                             const std::unordered_map<const Block*, Point>& positions, const BlockAreaColours& colours)
{
    ++m_drawn;
    const BlockLayout& layout = layouts.layout(block);
    const blocks::Theme& theme = block.workspace().library().theme();
    const blocks::BlockStyle& style = theme.style(block.styleName());
    const float scale = view.scale;
    const ImVec2 origin = view.toScreen(at);

    ImU32 fill = colourOf(style.primary);
    ImU32 stroke = colourOf(style.tertiary);
    if (block.isShadow())
    {
        fill = colourOf(style.secondary);
        const Block* parent = block.parent();
        stroke = parent ? colourOf(theme.style(parent->styleName()).tertiary) : 0;
    }
    if (layout.fullBlockField)
        fill = colours.fieldBox;
    if (block.isPlaceholder())
    {
        fill = colours.placeholder;
        stroke = IM_COL32(0x70, 0x70, 0x70, 0xFF);
    }
    else if (!block.isEnabled())
        fill = colours.disabled;

    const Shape& shape = shapeOf(block, layout, scale);
    for (const Polygon& polygon : shape.outline)
        fillPolygon(draw, polygon.points, polygon.triangles, origin, scale, fill);
    if (stroke)
        for (const Polygon& polygon : shape.outline)
            strokePolygon(draw, polygon.points, origin, scale, stroke, std::max(1.0f, scale));
    for (const Polygon& hole : shape.holes)
        fillPolygon(draw, hole.points, hole.triangles, origin, scale, colourOf(style.tertiary));

    // Fields and icons.
    const float fontSize = std::round(static_cast<float>(layouts.constants().fontSize()) * scale);
    const bool details = scale >= 0.5f;
    ImFont* font = fonts().bold;
    const float ascent = fontSize >= 4 ? font->GetFontBaked(fontSize)->Ascent : 0;
    const auto text = [&](const FieldBox& box, ImU32 colour) {
        if (fontSize < 4 || box.text.empty())
            return;
        const ImVec2 baseline = view.toScreen({at.x + box.x + box.textX, at.y + box.y + box.textY});
        std::string buffer;
        const std::string_view shown = visible(box.text, buffer);
        draw.AddText(font, fontSize, {std::round(baseline.x), std::round(baseline.y - ascent)}, colour, shown.data(),
                     shown.data() + shown.size());
    };
    for (const FieldBox& box : layout.fields)
    {
        const ImVec2 min = view.toScreen({at.x + box.x, at.y + box.y});
        const ImVec2 max = view.toScreen({at.x + box.x + box.width, at.y + box.y + box.height});
        const float rounding = static_cast<float>(layouts.constants().fieldBorderRectRadius) * scale;
        switch (box.look)
        {
        case FieldLook::Label:
            text(box, block.isPlaceholder() ? colours.placeholderText : kWhite);
            break;
        case FieldLook::TextBox:
            draw.AddRectFilled(min, max, colours.fieldBox, rounding);
            draw.AddRect(min, max, colourOf(style.tertiary), rounding, std::max(1.0f, scale));
            text(box, colours.fieldText);
            break;
        case FieldLook::FullBlock:
            text(box, colours.fieldText);
            break;
        case FieldLook::Dropdown:
            draw.AddRect(min, max, colourOf(style.tertiary), rounding, std::max(1.0f, scale));
            [[fallthrough]];
        case FieldLook::ShadowDropdown:
            text(box, kWhite);
            if (details)
                drawArrow(draw, view.toScreen({at.x + box.x + box.arrowX, at.y + box.y + box.arrowY}),
                          static_cast<float>(layouts.constants().fieldDropdownSvgArrowSize) * scale, kWhite);
            break;
        case FieldLook::Image:
            if (fontSize >= 4)
            {
                // Quote marks of text blocks.
                const ImVec2 size = font->CalcTextSizeA(fontSize, FLT_MAX, 0, box.text.c_str());
                draw.AddText(font, fontSize, {std::round((min.x + max.x - size.x) / 2), std::round((min.y + max.y - size.y) / 2)}, kWhite,
                             box.text.c_str());
            }
            break;
        case FieldLook::Checkbox:
            draw.AddRectFilled(min, max, colours.fieldBox, rounding);
            text(box, colours.fieldText);
            break;
        }
    }
    if (details)
    {
        for (const blocks::IconBox& icon : layout.icons)
        {
            const char* glyph = icon.kind == blocks::IconBox::Kind::Mutator ? icons::kSettings
                                : icon.kind == blocks::IconBox::Kind::Warning ? icons::kTriangleAlert
                                                                              : icons::kMessageSquare;
            const float size = std::round(static_cast<float>(icon.size) * scale);
            const ImVec2 min = view.toScreen({at.x + icon.position.x, at.y + icon.position.y});
            draw.AddText(fonts().regular, size, {std::round(min.x), std::round(min.y)}, kWhite, glyph);
        }
    }

    if (block.isCollapsed())
    {
        // Blocks below the collapsed one still show.
        if (Block* next = block.nextBlock())
            drawBlock(draw, *next, layouts, view, positions.at(next), positions, colours);
        return;
    }
    for (Block* child : block.children())
        drawBlock(draw, *child, layouts, view, positions.at(child), positions, colours);
}

} // namespace b2op::ui
