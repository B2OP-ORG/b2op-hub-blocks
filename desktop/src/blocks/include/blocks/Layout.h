#pragma once

#include "blocks/Model.h"

#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Sizes and outlines of blocks as Blockly's zelos renderer computes them (renderers/zelos/ and
// renderers/common/ in Blockly 12, Apache-2.0, Copyright Google LLC). Workspace units; no
// drawing. BlockPainter in ui/ draws the result.
namespace b2op::blocks
{

/// Width of text in the font blocks use, in workspace units.
class TextMeasurer
{
  public:
    virtual ~TextMeasurer() = default;
    virtual double width(std::string_view text) const = 0;
    /// Blockly's FIELD_TEXT_HEIGHT and FIELD_TEXT_BASELINE (measureFontMetrics("Hg")).
    virtual double height() const = 0;
    virtual double baseline() const = 0;
};

/// One piece of an SVG path, as Blockly's svgPaths write them. Lower-case ops are relative.
struct PathCommand
{
    enum class Op
    {
        MoveBy,  // m dx dy
        MoveTo,  // M x y
        LineBy,  // l dx dy
        H,       // H x
        V,       // V y
        HBy,     // h dx
        VBy,     // v dy
        CurveBy, // c x1 y1 x2 y2 x y
        ArcBy,   // a r r 0 0 sweep dx dy
        Close,   // z
    };
    Op op;
    double a = 0, b = 0, c = 0, d = 0, e = 0, f = 0;
    /// Arcs: 1 for clockwise.
    int sweep = 0;
};
using Path = std::vector<PathCommand>;

/// How a field looks; decides colours and decorations.
enum class FieldLook
{
    /// White text on the block.
    Label,
    /// Dark text on a white rounded box (text and number fields).
    TextBox,
    /// The block itself is the white box (a lone text or number field of a reporter).
    FullBlock,
    /// White text with an arrow in an outlined box (dropdowns, variables, pins, …).
    Dropdown,
    /// The same without the box, in a shadow block.
    ShadowDropdown,
    Image,
    Checkbox,
};

struct FieldBox
{
    const Field* field = nullptr;
    FieldLook look = FieldLook::Label;
    /// Top left in the block, and size.
    double x = 0;
    double y = 0;
    double width = 0;
    double height = 0;
    /// What is shown, shortened as Blockly does.
    std::string text;
    /// Text start and baseline, from the box's top left.
    double textX = 0;
    double textY = 0;
    /// Dropdown arrow's top left from the box's top left; size is kDropdownArrowSize.
    double arrowX = 0;
    double arrowY = 0;
};

/// An empty value input drawn into the block (zelos draws it in the tertiary colour).
struct InputHole
{
    const Input* input = nullptr;
    Path path;
};

/// An icon at the start of the first row (Blockly's mutator, warning and comment icons).
struct IconBox
{
    enum class Kind
    {
        /// The block's shape can be changed (Blockly's gear; plus and minus here).
        Mutator,
        Warning,
        Comment,
    };
    Kind kind = Kind::Comment;
    Point position;
    double size = 17;
};

/// Where a connection is, from the block's top left.
struct ConnectionPoint
{
    const Connection* connection = nullptr;
    Point offset;
};

struct BlockLayout
{
    double width = 0;
    double height = 0;
    /// Width including blocks in its inputs (Blockly's widthWithChildren).
    double widthWithChildren = 0;
    Path outline;
    std::vector<InputHole> holes;
    std::vector<FieldBox> fields;
    std::vector<ConnectionPoint> connections;
    /// Shape of the output (1 hexagon, 2 round, 3 square), 0 without one.
    int outputShape = 0;
    /// A text or number field fills the block (Blockly makes the block white).
    bool fullBlockField = false;
    std::vector<IconBox> icons;

    const ConnectionPoint* find(const Connection* connection) const;
};

/// Blockly's zelos ConstantProvider with GRID_UNIT 4, and the theme's font.
struct Constants
{
    double gridUnit = 4;
    double noPadding = 0;
    double smallPadding = 4;
    double mediumPadding = 8;
    double mediumLargePadding = 12;
    double largePadding = 16;
    double cornerRadius = 4;
    double notchWidth = 36;
    double notchHeight = 8;
    double notchOffsetLeft = 12;
    double statementInputNotchOffset = 16;
    double minBlockWidth = 8;
    double minBlockHeight = 48;
    double emptyStatementInputHeight = 24;
    double topRowMinHeight = 4;
    double topRowPrecedesStatementMinHeight = 16;
    double bottomRowMinHeight = 4;
    double bottomRowAfterStatementMinHeight = 24;
    double statementBottomSpacer = -8;
    double statementInputSpacerMinWidth = 160;
    double statementInputPaddingLeft = 16;
    double emptyInlineInputPadding = 16;
    double emptyInlineInputHeight = 32;
    double dummyInputMinHeight = 32;
    double dummyInputShadowMinHeight = 24;
    double emptyBlockSpacerHeight = 16;
    double spacerDefaultHeight = 15;
    double externalValueInputPadding = 2;
    double tabOffsetFromTop = 5;
    double fieldBorderRectRadius = 4;
    double fieldBorderRectXPadding = 8;
    double fieldBorderRectYPadding = 6.5;
    double fieldDropdownSvgArrowPadding = 8;
    double fieldDropdownSvgArrowSize = 12;
    double maxDynamicConnectionShapeWidth = 48;
    double startHatHeight = 22;
    double startHatWidth = 96;
    double insideCornerSize = 4;
    bool addStartHats = false;
    /// Font size in points (CSS: 13pt).
    double fontSizePt = 13;
    double fieldTextHeight = 0;
    double fieldTextBaseline = 0;
    double fieldBorderRectHeight = 0;
    double commentIconSize = 17;

    /// From the theme and the measurer's font metrics.
    static Constants make(const Theme& theme, const TextMeasurer& text);
    /// Font size in workspace units (pixels at 100 %).
    double fontSize() const { return fontSizePt * 4.0 / 3.0; }
};

/// Layouts of blocks, kept until a block changes. Blocks are laid out after the blocks in their
/// inputs and below them, as Blockly renders them.
class LayoutCache
{
  public:
    LayoutCache(Constants constants, std::shared_ptr<const TextMeasurer> text);

    /// The layout of a block, made now if needed (with everything below it).
    const BlockLayout& layout(Block& block);
    /// Blockly's getHeightWidth(): the block and the blocks below it.
    Point stackSize(Block& block);
    /// Forgets the layouts of the block and of every block above it.
    void invalidate(const Block& block);
    void clear();
    /// Positions of every block of a stack in workspace units, from its first block's position.
    void positions(Block& top, std::unordered_map<const Block*, Point>& out);

    const Constants& constants() const { return m_constants; }
    const TextMeasurer& text() const { return *m_text; }

  private:
    BlockLayout compute(Block& block);

    Constants m_constants;
    std::shared_ptr<const TextMeasurer> m_text;
    std::unordered_map<const Block*, BlockLayout> m_layouts;
};

/// Whether the block shows Blockly's mutator icon (its shape can be edited).
bool hasMutatorIcon(const Block& block);

/// Blockly's Block.toString(): the block as one line, for collapsed blocks.
std::string blockToString(const Block& block, std::size_t maxLength = 30);

} // namespace b2op::blocks
