#pragma once

#include <imgui.h>

#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace b2op::ui
{

/// Pixels from left/top up to, not including, right/bottom.
struct PixelRect
{
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    bool empty() const { return left >= right || top >= bottom; }
    int width() const { return right - left; }
    int height() const { return bottom - top; }
    friend bool operator==(const PixelRect&, const PixelRect&) = default;
};

/// Draws ImGui's output into memory, for computers without a working graphics card.
///
/// ImGui's triangles are mostly rectangles in disguise: backgrounds and glyphs. Those are
/// recognised and filled or copied line by line, the rest is drawn as triangles. The picture
/// is divided into tiles, and only tiles where something changed since the last frame are
/// drawn again.
class Rasterizer
{
  public:
    /// Width and height of a tile in pixels.
    static constexpr int kTileSize = 64;

    /// Draws a frame over an opaque background colour. Returns the changed areas, valid
    /// until the next call; pixels() has the picture.
    std::span<const PixelRect> render(const ImDrawData& data, ImU32 background);

    /// 0xFFRRGGBB, width() in a row.
    const std::uint32_t* pixels() const { return m_pixels.data(); }
    int width() const { return m_width; }
    int height() const { return m_height; }

    /// Draws everything again in the next frame.
    void invalidate() { m_valid = false; }

    /// Creates, updates and destroys textures as ImGui asks for it. Part of render().
    void updateTextures(ImVector<ImTextureData*>& textures);
    /// Forgets all textures; ImGui asks for them again. Before ImGui's context goes away or
    /// another renderer takes over.
    void releaseTextures();

    /// How much work the last frame was.
    struct Statistics
    {
        int primitives = 0;
        int tiles = 0;
        int drawnTiles = 0;
    };
    const Statistics& statistics() const { return m_statistics; }

  private:
    struct Texture
    {
        const ImTextureData* data = nullptr;
        /// Changes with the content, so that pictures of it are drawn again.
        std::uint32_t version = 0;
    };

    enum class Kind : std::uint32_t
    {
        Fill,             ///< rectangle in one colour
        Glyph,            ///< rectangle copied 1:1 from a texture that has only alpha
        Image,            ///< any other rectangle with a texture
        Triangle,         ///< one colour or a colour per corner
        TexturedTriangle, ///< rotated pictures
    };

    struct Primitive
    {
        Kind kind;
        /// 0xAARRGGBB; of the first corner, if they differ
        std::uint32_t colour;
        /// Visible part, inside the clipping rectangle.
        PixelRect box;
        const Texture* texture;
        std::uint32_t textureVersion;
        bool uniform;
        /// Glyph: texture position of the box's corner, whole numbers.
        /// Image: texture position of the pixel (0, 0) and the step per pixel.
        float u, v, du, dv;
        /// Triangle: corners, their colours and texture positions.
        ImVec2 corners[3];
        std::uint32_t colours[3];
        ImVec2 uvs[3];
    };

    void resize(int width, int height);
    void collect(const ImDrawData& data);
    void collectCommand(const ImDrawList& list, const ImDrawCmd& command, const ImDrawData& data);
    void addRectangle(const ImDrawVert& topLeft, const ImDrawVert& bottomRight, const Texture* texture,
                      const PixelRect& clip);
    void addTriangle(const ImDrawVert* (&corners)[3], const Texture* texture, const PixelRect& clip);
    void addToTiles(const Primitive& primitive);
    ImVec2 toPixels(const ImVec2& position) const;

    void drawTile(int index, const PixelRect& area, std::uint32_t background);
    void drawFill(const Primitive& p, const PixelRect& area);
    void drawGlyph(const Primitive& p, const PixelRect& area);
    void drawImage(const Primitive& p, const PixelRect& area);
    void drawTriangle(const Primitive& p, const PixelRect& area);
    std::uint32_t* line(int y) { return m_pixels.data() + static_cast<std::size_t>(y) * m_width; }

    int m_width = 0;
    int m_height = 0;
    std::vector<std::uint32_t> m_pixels;

    struct Tile
    {
        std::vector<std::uint32_t> primitives;
        std::uint64_t hash = 0;
        std::uint64_t drawnHash = 0;
    };
    int m_columns = 0;
    int m_rows = 0;
    std::vector<Tile> m_tiles;
    bool m_valid = false;

    std::vector<Primitive> m_primitives;
    std::vector<PixelRect> m_changed;
    Statistics m_statistics;

    ImVec2 m_offset;
    ImVec2 m_scale{1, 1};
    /// Keys are the ids ImGui knows the textures by.
    std::unordered_map<ImTextureID, Texture> m_textures;
    ImTextureID m_nextTexture = 1;
};

} // namespace b2op::ui
