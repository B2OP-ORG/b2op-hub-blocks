#pragma once

#include "blocks/Layout.h"
#include "blocks/Model.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <cstdint>
#include <memory>
#include <optional>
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
    /// Blockly's selection glow, also the keyboard cursor's colour.
    ImU32 selection;
    /// Lines of the disabled pattern.
    ImU32 disabledLines;
    // Flyouts: background, labels, buttons (Blockly's .blocklyFlyoutButton).
    ImU32 flyoutBackground;
    ImU32 flyoutText;
    ImU32 button;
    ImU32 buttonHover;
    ImU32 buttonBorder;
    ImU32 buttonText;
    // The toolbox's column of category chips (the web app's blockly-theme.css).
    ImU32 toolboxBackground;
    ImU32 toolboxBorder;
    ImU32 toolboxText;
    ImU32 chipHover;
    ImU32 chipSelected;
    ImU32 chipSelectedBorder;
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

/// What the editor wants drawn differently.
struct PaintState
{
    /// First block of the stack being dragged: drawn above everything, moved by `dragOffset`.
    const blocks::Block* dragged = nullptr;
    blocks::Point dragOffset;
    const blocks::Block* selected = nullptr;
    /// A block a drop would replace (Blockly fades it).
    const blocks::Block* replaced = nullptr;
};

/// A field under the mouse.
struct FieldHit
{
    blocks::Block* block = nullptr;
    const blocks::Input* input = nullptr;
    const blocks::Field* field = nullptr;
    /// The field's box on screen.
    ImRect rect;
};

/// Draws blocks with ImGui. Outlines are flattened and triangulated once per block and
/// zoom level; a frame only moves the points.
class BlockPainter
{
  public:
    /// Draws every stack that is (partly) inside `clip`, in screen pixels.
    void draw(ImDrawList& draw, blocks::Workspace& workspace, blocks::LayoutCache& layouts, const BlockView& view,
              const ImRect& clip, const BlockAreaColours& colours, const PaintState& state = {});
    /// The block drawn at a point in the last frame (the topmost one), or null.
    blocks::Block* hit(ImVec2 screen) const;
    /// The field drawn at a point, if any.
    std::optional<FieldHit> hitField(ImVec2 screen, blocks::LayoutCache& layouts) const;
    /// Where blocks were drawn in the last frame, in workspace units (the dragged stack where it
    /// was before the drag).
    const std::unordered_map<const blocks::Block*, blocks::Point>& positions() const { return m_positions; }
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
        std::uint64_t generation = 0;
        int detail = -1;
        std::vector<Polygon> outline;
        std::vector<Polygon> holes;
    };

    const Shape& shapeOf(const blocks::Block& block, const blocks::BlockLayout& layout, float scale);
    void drawBlock(ImDrawList& draw, blocks::Block& block, blocks::LayoutCache& layouts, const BlockView& view, blocks::Point at,
                   blocks::Point offset, const BlockAreaColours& colours, const PaintState& state);
    struct Drawn
    {
        blocks::Block* block;
        ImVec2 origin;
        float scale;
    };

    std::unordered_map<const blocks::Block*, Shape> m_shapes;
    std::unordered_map<const blocks::Block*, blocks::Point> m_positions;
    std::vector<Drawn> m_order;
    int m_drawn = 0;
};

/// Points of a path in its own units; straight pieces of curves are at most `tolerance` units
/// away from the curve.
std::vector<std::vector<ImVec2>> flattenPath(const blocks::Path& path, float tolerance);
/// Triangles (indices into `points`) of a simple polygon, by ear clipping.
std::vector<unsigned> triangulate(const std::vector<ImVec2>& points);

} // namespace b2op::ui
