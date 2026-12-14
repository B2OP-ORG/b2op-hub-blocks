#pragma once

#include "blocks/Layout.h"
#include "blocks/Model.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace b2op::ui
{

/// Text of blocks in the app's semibold font at Blockly's 13 pt.
class BlockTextMeasurer final : public blocks::TextMeasurer
{
  public:
    explicit BlockTextMeasurer(double sizePt);
    double width(std::string_view text) const override;
    double height() const override { return m_height; }
    double baseline() const override { return m_baseline; }
    /// Font size in workspace units.
    float size() const { return m_size; }

  private:
    float m_size;
    double m_height = 0;
    double m_baseline = 0;
};

/// Colours of the area behind the blocks. Blocks keep their own colours in both.
struct BlockAreaColours
{
    ImU32 background;
    ImU32 grid;
    ImU32 fieldText;
    ImU32 fieldBox;
    ImU32 placeholder;
    ImU32 placeholderText;
    ImU32 disabled;
};
/// The web app's light area, or a dark one from the app's palette.
BlockAreaColours blockAreaColours(const blocks::Theme& theme, bool dark);

/// Where the canvas is on screen: workspace units → pixels.
struct BlockView
{
    ImVec2 origin;
    /// Pixels per workspace unit.
    float scale = 1;
    ImVec2 toScreen(blocks::Point p) const { return {origin.x + static_cast<float>(p.x) * scale, origin.y + static_cast<float>(p.y) * scale}; }
};

/// Draws blocks with ImGui. Outlines are flattened and triangulated once per block and
/// zoom level; a frame only moves the points.
class BlockPainter
{
  public:
    /// Draws every stack that is (partly) inside `clip`, in screen pixels.
    void draw(ImDrawList& draw, blocks::Workspace& workspace, blocks::LayoutCache& layouts, const BlockView& view,
              const ImRect& clip, const BlockAreaColours& colours);
    /// The grid of the theme behind it.
    static void drawGrid(ImDrawList& draw, const blocks::Theme& theme, const BlockView& view, const ImRect& clip, ImU32 colour);
    /// Forgets cached shapes (after a change of the layouts).
    void clear() { m_shapes.clear(); }
    /// Statistics of the last frame.
    int drawnBlocks() const { return m_drawn; }

  private:
    struct Polygon
    {
        std::vector<ImVec2> points;
        std::vector<unsigned> triangles;
    };
    struct Shape
    {
        const blocks::BlockLayout* layout = nullptr;
        int detail = -1;
        std::vector<Polygon> outline;
        std::vector<Polygon> holes;
    };

    const Shape& shapeOf(const blocks::Block& block, const blocks::BlockLayout& layout, float scale);
    void drawBlock(ImDrawList& draw, blocks::Block& block, blocks::LayoutCache& layouts, const BlockView& view, blocks::Point at,
                   const std::unordered_map<const blocks::Block*, blocks::Point>& positions, const BlockAreaColours& colours);

    std::unordered_map<const blocks::Block*, Shape> m_shapes;
    std::unordered_map<const blocks::Block*, blocks::Point> m_positions;
    int m_drawn = 0;
};

/// Points of a path in its own units; `tolerance` is the largest step of curves, in units.
std::vector<std::vector<ImVec2>> flattenPath(const blocks::Path& path, float tolerance);
/// Triangles (indices into `points`) of a simple polygon, by ear clipping.
std::vector<unsigned> triangulate(const std::vector<ImVec2>& points);

} // namespace b2op::ui
