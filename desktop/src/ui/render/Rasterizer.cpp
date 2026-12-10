#include "ui/render/Rasterizer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <type_traits>

namespace b2op::ui
{

namespace
{

// ── Colours ──────────────────────────────────────────────────────────────────────────────

/// ImGui's 0xAABBGGRR to 0xAARRGGBB.
std::uint32_t convert(ImU32 colour)
{
    return (colour & 0xFF00FF00u) | ((colour >> 16) & 0xFFu) | ((colour & 0xFFu) << 16);
}

std::uint32_t alphaOf(std::uint32_t colour)
{
    return colour >> 24;
}

/// a * b / 255, rounded, for values up to 255.
std::uint32_t multiply(std::uint32_t a, std::uint32_t b)
{
    const std::uint32_t t = a * b + 128;
    return (t + (t >> 8)) >> 8;
}

/// `colour` over `below`. Red and blue are computed together in one register.
std::uint32_t blend(std::uint32_t below, std::uint32_t colour, std::uint32_t alpha)
{
    const std::uint32_t rest = 255 - alpha;
    std::uint32_t rb = (colour & 0xFF00FFu) * alpha + (below & 0xFF00FFu) * rest + 0x800080u;
    rb = ((rb + ((rb >> 8) & 0xFF00FFu)) >> 8) & 0xFF00FFu;
    std::uint32_t g = ((colour >> 8) & 0xFFu) * alpha + ((below >> 8) & 0xFFu) * rest + 0x80u;
    g = (g + (g >> 8)) & 0xFF00u;
    return 0xFF000000u | rb | g;
}

/// Colour of a texel multiplied by a colour, alpha included. ImGui's pixels are R, G, B, A.
std::uint32_t tint(const unsigned char* texel, std::uint32_t colour)
{
    return multiply(texel[3], colour >> 24) << 24 | multiply(texel[0], (colour >> 16) & 0xFF) << 16 |
           multiply(texel[1], (colour >> 8) & 0xFF) << 8 | multiply(texel[2], colour & 0xFF);
}

void fillSpan(std::uint32_t* pixels, int count, std::uint32_t colour)
{
    const std::uint32_t alpha = alphaOf(colour);
    if (alpha == 255)
    {
        std::fill_n(pixels, count, colour);
        return;
    }
    // blend() with everything that is the same for all pixels taken out of the loop.
    const std::uint32_t rest = 255 - alpha;
    const std::uint32_t rb = (colour & 0xFF00FFu) * alpha + 0x800080u;
    const std::uint32_t g = ((colour >> 8) & 0xFFu) * alpha + 0x80u;
    for (int i = 0; i < count; ++i)
    {
        std::uint32_t newRb = (pixels[i] & 0xFF00FFu) * rest + rb;
        newRb = ((newRb + ((newRb >> 8) & 0xFF00FFu)) >> 8) & 0xFF00FFu;
        std::uint32_t newG = ((pixels[i] >> 8) & 0xFFu) * rest + g;
        newG = (newG + (newG >> 8)) & 0xFF00u;
        pixels[i] = 0xFF000000u | newRb | newG;
    }
}

// ── Geometry ─────────────────────────────────────────────────────────────────────────────

/// First pixel whose centre is at or behind the position. The same rule as on a graphics
/// card, so shapes that share an edge neither overlap nor leave a gap.
int firstPixel(float position)
{
    // std::ceil() would be a function call for every line of every triangle: the processors
    // we compile for need not have an instruction for it.
    const float edge = std::clamp(position, -1e6f, 1e6f) - 0.5f;
    const int whole = static_cast<int>(edge);
    return whole + (edge > static_cast<float>(whole) ? 1 : 0);
}

PixelRect intersect(const PixelRect& a, const PixelRect& b)
{
    return {std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right), std::min(a.bottom, b.bottom)};
}

bool contains(const PixelRect& outer, const PixelRect& inner)
{
    return outer.left <= inner.left && outer.top <= inner.top && outer.right >= inner.right &&
           outer.bottom >= inner.bottom;
}

bool samePoint(const ImVec2& a, const ImVec2& b)
{
    return a.x == b.x && a.y == b.y;
}

/// A value given at the corners of a triangle, for any point in it.
struct Plane
{
    float atOrigin;
    float perX;
    float perY;

    Plane(const ImVec2 (&p)[3], float a, float b, float c)
    {
        const ImVec2 ab(p[1].x - p[0].x, p[1].y - p[0].y);
        const ImVec2 ac(p[2].x - p[0].x, p[2].y - p[0].y);
        const float area = ab.x * ac.y - ac.x * ab.y;
        perX = ((b - a) * ac.y - (c - a) * ab.y) / area;
        perY = ((c - a) * ab.x - (b - a) * ac.x) / area;
        atOrigin = a - perX * p[0].x - perY * p[0].y;
    }
    /// At the centre of a pixel.
    float at(int x, int y) const
    {
        return atOrigin + perX * (static_cast<float>(x) + 0.5f) + perY * (static_cast<float>(y) + 0.5f);
    }
};

/// Which pixels of a line are inside a triangle.
class Edges
{
  public:
    explicit Edges(const ImVec2 (&p)[3])
    {
        // From top to bottom. The neighbour on the other side of an edge sorts its corners the
        // same way and computes exactly the same positions on it.
        const ImVec2* top = &p[0];
        const ImVec2* middle = &p[1];
        const ImVec2* bottom = &p[2];
        if (middle->y < top->y)
            std::swap(top, middle);
        if (bottom->y < middle->y)
            std::swap(middle, bottom);
        if (middle->y < top->y)
            std::swap(top, middle);
        m_middle = middle->y;
        m_top = top->y;
        m_bottom = bottom->y;
        m_long = Edge(*top, *bottom);
        m_upper = Edge(*top, *middle);
        m_lower = Edge(*middle, *bottom);
    }

    bool span(int y, int& left, int& right) const
    {
        const float centre = static_cast<float>(y) + 0.5f;
        if (centre < m_top || centre >= m_bottom)
            return false;
        const float a = m_long.at(centre);
        const float b = centre < m_middle ? m_upper.at(centre) : m_lower.at(centre);
        left = firstPixel(std::min(a, b));
        right = firstPixel(std::max(a, b));
        return left < right;
    }

  private:
    struct Edge
    {
        Edge() = default;
        Edge(const ImVec2& from, const ImVec2& to)
            : x(from.x), y(from.y), slope(from.y == to.y ? 0 : (to.x - from.x) / (to.y - from.y))
        {
        }
        float at(float centre) const { return x + (centre - y) * slope; }

        float x = 0;
        float y = 0;
        float slope = 0;
    };
    Edge m_long;
    Edge m_upper;
    Edge m_lower;
    float m_top = 0;
    float m_middle = 0;
    float m_bottom = 0;
};

/// Nearest texel would do for whole factors; pictures are shown in any size.
std::uint32_t sample(const ImTextureData& texture, float u, float v, std::uint32_t colour)
{
    u = std::clamp(u - 0.5f, 0.0f, static_cast<float>(texture.Width - 1));
    v = std::clamp(v - 0.5f, 0.0f, static_cast<float>(texture.Height - 1));
    const int x = static_cast<int>(u);
    const int y = static_cast<int>(v);
    const std::uint32_t fx = static_cast<std::uint32_t>((u - static_cast<float>(x)) * 256);
    const std::uint32_t fy = static_cast<std::uint32_t>((v - static_cast<float>(y)) * 256);
    const std::size_t right = x + 1 < texture.Width ? 4 : 0;
    const std::size_t below = y + 1 < texture.Height ? static_cast<std::size_t>(texture.Width) * 4 : 0;
    const unsigned char* p = texture.Pixels + (static_cast<std::size_t>(y) * texture.Width + x) * 4;
    unsigned char mixed[4];
    for (int c = 0; c < 4; ++c)
    {
        const std::uint32_t top = p[c] * (256 - fx) + p[right + c] * fx;
        const std::uint32_t bottom = p[below + c] * (256 - fx) + p[below + right + c] * fx;
        mixed[c] = static_cast<unsigned char>((top * (256 - fy) + bottom * fy + 0x8000) >> 16);
    }
    return tint(mixed, colour);
}

// ── Hash ─────────────────────────────────────────────────────────────────────────────────

std::uint64_t mix(std::uint64_t hash, std::uint64_t value)
{
    hash = (hash ^ value) * 0x9E3779B97F4A7C15u;
    return hash ^ (hash >> 32);
}

template <class T>
std::uint64_t mixObject(std::uint64_t hash, const T& object)
{
    static_assert(std::is_trivially_copyable_v<T> && sizeof(T) % 8 == 0);
    std::uint64_t words[sizeof(T) / 8];
    std::memcpy(words, &object, sizeof(T));
    for (const std::uint64_t word : words)
        hash = mix(hash, word);
    return hash;
}

constexpr std::uint64_t kHashStart = 0xB2092026u;

} // namespace

// ── Textures ─────────────────────────────────────────────────────────────────────────────

void Rasterizer::updateTextures(ImVector<ImTextureData*>& textures)
{
    for (ImTextureData* texture : textures)
    {
        switch (texture->Status)
        {
        case ImTextureStatus_WantCreate:
            texture->SetTexID(m_nextTexture);
            m_textures[m_nextTexture++] = {texture, 1};
            texture->SetStatus(ImTextureStatus_OK);
            break;
        case ImTextureStatus_WantUpdates:
            // Nothing to copy: we read ImGui's own pixels.
            ++m_textures[texture->TexID].version;
            texture->SetStatus(ImTextureStatus_OK);
            break;
        case ImTextureStatus_WantDestroy:
            if (texture->UnusedFrames > 0)
            {
                m_textures.erase(texture->TexID);
                texture->SetTexID(ImTextureID_Invalid);
                texture->SetStatus(ImTextureStatus_Destroyed);
            }
            break;
        default:
            break;
        }
    }
}

void Rasterizer::releaseTextures()
{
    for (ImTextureData* texture : ImGui::GetPlatformIO().Textures)
    {
        if (m_textures.erase(texture->TexID) == 0)
            continue;
        texture->SetTexID(ImTextureID_Invalid);
        texture->SetStatus(ImTextureStatus_Destroyed);
    }
    m_textures.clear();
    m_valid = false;
}

// ── From draw commands to primitives ─────────────────────────────────────────────────────

void Rasterizer::resize(int width, int height)
{
    if (width == m_width && height == m_height)
        return;
    m_width = width;
    m_height = height;
    m_pixels.assign(static_cast<std::size_t>(width) * height, 0xFF000000u);
    m_columns = (width + kTileSize - 1) / kTileSize;
    m_rows = (height + kTileSize - 1) / kTileSize;
    m_tiles.resize(static_cast<std::size_t>(m_columns) * m_rows);
    m_valid = false;
}

ImVec2 Rasterizer::toPixels(const ImVec2& position) const
{
    return {(position.x - m_offset.x) * m_scale.x, (position.y - m_offset.y) * m_scale.y};
}

std::span<const PixelRect> Rasterizer::render(const ImDrawData& data, ImU32 backgroundColour)
{
    m_changed.clear();
    if (data.Textures)
        updateTextures(*data.Textures);
    const int width = static_cast<int>(std::lround(data.DisplaySize.x * data.FramebufferScale.x));
    const int height = static_cast<int>(std::lround(data.DisplaySize.y * data.FramebufferScale.y));
    if (width <= 0 || height <= 0)
        return {};
    resize(width, height);

    const std::uint32_t background = convert(backgroundColour) | 0xFF000000u;
    for (Tile& tile : m_tiles)
    {
        tile.primitives.clear();
        tile.hash = mix(kHashStart, background);
    }
    collect(data);

    m_statistics = {static_cast<int>(m_primitives.size()), static_cast<int>(m_tiles.size()), 0};
    for (int row = 0; row < m_rows; ++row)
    {
        bool extendsPrevious = false;
        for (int column = 0; column < m_columns; ++column)
        {
            const int index = row * m_columns + column;
            Tile& tile = m_tiles[static_cast<std::size_t>(index)];
            if (m_valid && tile.hash == tile.drawnHash)
            {
                extendsPrevious = false;
                continue;
            }
            const PixelRect area{column * kTileSize, row * kTileSize, std::min((column + 1) * kTileSize, m_width),
                                 std::min((row + 1) * kTileSize, m_height)};
            drawTile(index, area, background);
            tile.drawnHash = tile.hash;
            ++m_statistics.drawnTiles;
            if (extendsPrevious)
                m_changed.back().right = area.right;
            else
                m_changed.push_back(area);
            extendsPrevious = true;
        }
    }
    m_valid = true;
    return m_changed;
}

void Rasterizer::collect(const ImDrawData& data)
{
    m_primitives.clear();
    m_offset = data.DisplayPos;
    m_scale = data.FramebufferScale;
    for (const ImDrawList* list : data.CmdLists)
    {
        for (const ImDrawCmd& command : list->CmdBuffer)
        {
            if (command.UserCallback)
            {
                // Only for graphics cards: there is no state that a callback could change.
                continue;
            }
            collectCommand(*list, command, data);
        }
    }
}

void Rasterizer::collectCommand(const ImDrawList& list, const ImDrawCmd& command, const ImDrawData&)
{
    const ImVec2 clipMin = toPixels({command.ClipRect.x, command.ClipRect.y});
    const ImVec2 clipMax = toPixels({command.ClipRect.z, command.ClipRect.w});
    // Cut to whole pixels like the graphics card's scissor rectangle.
    const PixelRect clip = intersect({static_cast<int>(clipMin.x), static_cast<int>(clipMin.y),
                                      static_cast<int>(clipMax.x), static_cast<int>(clipMax.y)},
                                     {0, 0, m_width, m_height});
    if (clip.empty())
        return;
    const auto entry = m_textures.find(command.GetTexID());
    const Texture* texture = entry == m_textures.end() ? nullptr : &entry->second;

    const ImDrawVert* vertices = list.VtxBuffer.Data + command.VtxOffset;
    const ImDrawIdx* index = list.IdxBuffer.Data + command.IdxOffset;
    const ImDrawIdx* const end = index + command.ElemCount;
    while (index + 3 <= end)
    {
        // Rectangles come as a b c, a c d with a = top left and c = bottom right.
        if (index + 6 <= end && index[3] == index[0] && index[4] == index[2])
        {
            const ImDrawVert& a = vertices[index[0]];
            const ImDrawVert& b = vertices[index[1]];
            const ImDrawVert& c = vertices[index[2]];
            const ImDrawVert& d = vertices[index[5]];
            const bool rectangle = a.pos.y == b.pos.y && b.pos.x == c.pos.x && c.pos.y == d.pos.y &&
                                   d.pos.x == a.pos.x && a.pos.x <= c.pos.x && a.pos.y <= c.pos.y;
            const bool oneColour = a.col == b.col && a.col == c.col && a.col == d.col;
            const bool straight = a.uv.y == b.uv.y && b.uv.x == c.uv.x && c.uv.y == d.uv.y && d.uv.x == a.uv.x;
            if (rectangle && oneColour && straight)
            {
                addRectangle(a, c, texture, clip);
                index += 6;
                continue;
            }
        }
        const ImDrawVert* corners[3] = {&vertices[index[0]], &vertices[index[1]], &vertices[index[2]]};
        addTriangle(corners, texture, clip);
        index += 3;
    }
}

void Rasterizer::addRectangle(const ImDrawVert& topLeft, const ImDrawVert& bottomRight, const Texture* texture,
                              const PixelRect& clip)
{
    if ((topLeft.col & IM_COL32_A_MASK) == 0)
        return;
    const ImVec2 from = toPixels(topLeft.pos);
    const ImVec2 to = toPixels(bottomRight.pos);

    Primitive p{};
    p.colour = convert(topLeft.col);
    p.uniform = true;
    PixelRect whole{firstPixel(from.x), firstPixel(from.y), firstPixel(to.x), firstPixel(to.y)};
    if (samePoint(topLeft.uv, bottomRight.uv) || !texture)
    {
        // ImGui points at a white texel for everything without a picture.
        p.kind = Kind::Fill;
    }
    else
    {
        const ImTextureData& data = *texture->data;
        const ImVec2 uvFrom(topLeft.uv.x * static_cast<float>(data.Width),
                            topLeft.uv.y * static_cast<float>(data.Height));
        const ImVec2 uvTo(bottomRight.uv.x * static_cast<float>(data.Width),
                          bottomRight.uv.y * static_cast<float>(data.Height));
        const ImVec2 size(to.x - from.x, to.y - from.y);
        const ImVec2 texels(uvTo.x - uvFrom.x, uvTo.y - uvFrom.y);
        constexpr float tolerance = 0.02f;
        p.texture = texture;
        p.textureVersion = texture->version;
        if (!data.UseColors && std::abs(size.x - texels.x) < tolerance && std::abs(size.y - texels.y) < tolerance)
        {
            // With a fractional display scale glyphs may start between two pixels. Moved to
            // the nearest one they stay sharp.
            p.kind = Kind::Glyph;
            const int left = static_cast<int>(std::lround(from.x));
            const int top = static_cast<int>(std::lround(from.y));
            whole = {left, top, left + static_cast<int>(std::lround(texels.x)),
                     top + static_cast<int>(std::lround(texels.y))};
            p.u = std::round(uvFrom.x) - static_cast<float>(left);
            p.v = std::round(uvFrom.y) - static_cast<float>(top);
        }
        else
        {
            p.kind = Kind::Image;
            p.du = texels.x / size.x;
            p.dv = texels.y / size.y;
            p.u = uvFrom.x + (0.5f - from.x) * p.du;
            p.v = uvFrom.y + (0.5f - from.y) * p.dv;
        }
    }
    p.box = intersect(whole, clip);
    if (!p.box.empty())
        addToTiles(p);
}

void Rasterizer::addTriangle(const ImDrawVert* (&corners)[3], const Texture* texture, const PixelRect& clip)
{
    if (((corners[0]->col | corners[1]->col | corners[2]->col) & IM_COL32_A_MASK) == 0)
        return;
    Primitive p{};
    p.kind = Kind::Triangle;
    for (int i = 0; i < 3; ++i)
    {
        p.corners[i] = toPixels(corners[i]->pos);
        p.colours[i] = convert(corners[i]->col);
    }
    p.colour = p.colours[0];
    p.uniform = p.colours[0] == p.colours[1] && p.colours[0] == p.colours[2];
    if (texture && !(samePoint(corners[0]->uv, corners[1]->uv) && samePoint(corners[0]->uv, corners[2]->uv)))
    {
        p.kind = Kind::TexturedTriangle;
        p.texture = texture;
        p.textureVersion = texture->version;
        for (int i = 0; i < 3; ++i)
        {
            p.uvs[i] = {corners[i]->uv.x * static_cast<float>(texture->data->Width),
                        corners[i]->uv.y * static_cast<float>(texture->data->Height)};
        }
    }
    const auto [left, right] = std::minmax({p.corners[0].x, p.corners[1].x, p.corners[2].x});
    const auto [top, bottom] = std::minmax({p.corners[0].y, p.corners[1].y, p.corners[2].y});
    p.box = intersect({firstPixel(left), firstPixel(top), firstPixel(right), firstPixel(bottom)}, clip);
    if (!p.box.empty())
        addToTiles(p);
}

void Rasterizer::addToTiles(const Primitive& p)
{
    std::uint64_t hash = mix(kHashStart, static_cast<std::uint64_t>(p.kind) << 32 | p.colour);
    hash = mixObject(hash, p.box);
    switch (p.kind)
    {
    case Kind::Fill:
        break;
    case Kind::Glyph:
    case Kind::Image: {
        const float position[4] = {p.u, p.v, p.du, p.dv};
        hash = mixObject(hash, position);
        break;
    }
    case Kind::TexturedTriangle:
        hash = mixObject(hash, p.uvs);
        [[fallthrough]];
    case Kind::Triangle:
        hash = mixObject(hash, p.corners);
        hash = mix(hash, static_cast<std::uint64_t>(p.colours[1]) << 32 | p.colours[2]);
        break;
    }
    if (p.texture)
        hash = mix(hash, reinterpret_cast<std::uintptr_t>(p.texture->data) ^ p.textureVersion);

    const auto number = static_cast<std::uint32_t>(m_primitives.size());
    m_primitives.push_back(p);
    const bool opaque = p.kind == Kind::Fill && alphaOf(p.colour) == 255;
    const int lastColumn = (p.box.right - 1) / kTileSize;
    const int lastRow = (p.box.bottom - 1) / kTileSize;
    for (int row = p.box.top / kTileSize; row <= lastRow; ++row)
    {
        for (int column = p.box.left / kTileSize; column <= lastColumn; ++column)
        {
            Tile& tile = m_tiles[static_cast<std::size_t>(row) * m_columns + column];
            if (opaque &&
                contains(p.box, {column * kTileSize, row * kTileSize, std::min((column + 1) * kTileSize, m_width),
                                 std::min((row + 1) * kTileSize, m_height)}))
            {
                // Covers all that was there, whatever it was.
                tile.primitives.clear();
                tile.hash = kHashStart;
            }
            tile.primitives.push_back(number);
            tile.hash = mix(tile.hash, hash);
        }
    }
}

// ── Drawing ──────────────────────────────────────────────────────────────────────────────

void Rasterizer::drawTile(int index, const PixelRect& area, std::uint32_t background)
{
    for (int y = area.top; y < area.bottom; ++y)
        std::fill_n(line(y) + area.left, area.width(), background);
    for (const std::uint32_t number : m_tiles[static_cast<std::size_t>(index)].primitives)
    {
        const Primitive& p = m_primitives[number];
        const PixelRect visible = intersect(p.box, area);
        switch (p.kind)
        {
        case Kind::Fill:
            drawFill(p, visible);
            break;
        case Kind::Glyph:
            drawGlyph(p, visible);
            break;
        case Kind::Image:
            drawImage(p, visible);
            break;
        case Kind::Triangle:
        case Kind::TexturedTriangle:
            drawTriangle(p, visible);
            break;
        }
    }
}

void Rasterizer::drawFill(const Primitive& p, const PixelRect& area)
{
    for (int y = area.top; y < area.bottom; ++y)
        fillSpan(line(y) + area.left, area.width(), p.colour);
}

void Rasterizer::drawGlyph(const Primitive& p, const PixelRect& area)
{
    const ImTextureData& texture = *p.texture->data;
    const int u = static_cast<int>(p.u) + area.left;
    const std::uint32_t alpha = alphaOf(p.colour);
    for (int y = area.top; y < area.bottom; ++y)
    {
        const int v = static_cast<int>(p.v) + y;
        const unsigned char* texel =
            texture.Pixels + (static_cast<std::size_t>(v) * texture.Width + u) * 4 + 3; // only alpha matters
        std::uint32_t* pixel = line(y) + area.left;
        for (int x = area.left; x < area.right; ++x, ++pixel, texel += 4)
        {
            if (*texel == 0)
                continue;
            const std::uint32_t coverage = alpha == 255 ? *texel : multiply(*texel, alpha);
            *pixel = coverage == 255 ? p.colour : blend(*pixel, p.colour, coverage);
        }
    }
}

void Rasterizer::drawImage(const Primitive& p, const PixelRect& area)
{
    const ImTextureData& texture = *p.texture->data;
    for (int y = area.top; y < area.bottom; ++y)
    {
        const float v = p.v + static_cast<float>(y) * p.dv;
        std::uint32_t* pixel = line(y) + area.left;
        for (int x = area.left; x < area.right; ++x, ++pixel)
        {
            const std::uint32_t colour = sample(texture, p.u + static_cast<float>(x) * p.du, v, p.colour);
            *pixel = blend(*pixel, colour, alphaOf(colour));
        }
    }
}

void Rasterizer::drawTriangle(const Primitive& p, const PixelRect& area)
{
    const Edges edges(p.corners);
    const bool textured = p.kind == Kind::TexturedTriangle;
    const auto forEachSpan = [&](auto&& draw) {
        for (int y = area.top; y < area.bottom; ++y)
        {
            int left = 0;
            int right = 0;
            if (!edges.span(y, left, right))
                continue;
            left = std::max(left, area.left);
            right = std::min(right, area.right);
            if (left < right)
                draw(line(y) + left, left, right, y);
        }
    };
    if (p.uniform && !textured)
    {
        forEachSpan([&](std::uint32_t* pixel, int left, int right, int) { fillSpan(pixel, right - left, p.colour); });
        return;
    }

    const auto channel = [&](int shift) {
        const auto value = [&](int i) { return static_cast<float>((p.colours[i] >> shift) & 0xFF); };
        return Plane(p.corners, value(0), value(1), value(2));
    };
    const auto toByte = [](float value) { return static_cast<std::uint32_t>(std::clamp(value + 0.5f, 0.0f, 255.0f)); };
    const Plane a = channel(24);

    // Edges are smoothed with triangles whose colour fades out: one colour, different alpha.
    const bool sameColour =
        ((p.colours[0] ^ p.colours[1]) & 0xFFFFFFu) == 0 && ((p.colours[0] ^ p.colours[2]) & 0xFFFFFFu) == 0;
    if (sameColour && !textured)
    {
        forEachSpan([&](std::uint32_t* pixel, int left, int right, int y) {
            float alpha = a.at(left, y);
            for (int x = left; x < right; ++x, ++pixel, alpha += a.perX)
                *pixel = blend(*pixel, p.colour, toByte(alpha));
        });
        return;
    }

    const Plane r = channel(16);
    const Plane g = channel(8);
    const Plane b = channel(0);
    const Plane u(p.corners, p.uvs[0].x, p.uvs[1].x, p.uvs[2].x);
    const Plane v(p.corners, p.uvs[0].y, p.uvs[1].y, p.uvs[2].y);
    forEachSpan([&](std::uint32_t* pixel, int left, int right, int y) {
        for (int x = left; x < right; ++x, ++pixel)
        {
            std::uint32_t colour =
                toByte(a.at(x, y)) << 24 | toByte(r.at(x, y)) << 16 | toByte(g.at(x, y)) << 8 | toByte(b.at(x, y));
            if (textured)
                colour = sample(*p.texture->data, u.at(x, y), v.at(x, y), colour);
            *pixel = blend(*pixel, colour, alphaOf(colour));
        }
    });
}

} // namespace b2op::ui
