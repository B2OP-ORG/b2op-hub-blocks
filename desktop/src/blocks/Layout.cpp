// Port of Blockly 12's zelos renderer: renderers/common/info.ts, renderers/zelos/info.ts,
// renderers/common/drawer.ts, renderers/zelos/drawer.ts, renderers/zelos/constants.ts and the
// measurables. Copyright 2019 Google LLC, Apache-2.0 (see third_party/licenses/Blockly.txt).
// The structure follows Blockly's so that both can be compared line by line.

#include "blocks/Layout.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace b2op::blocks
{

namespace
{

using Op = PathCommand::Op;

// ── svgPaths ─────────────────────────────────────────────────────────────────────────────────

void moveBy(Path& p, double dx, double dy) { p.push_back({Op::MoveBy, dx, dy}); }
void moveTo(Path& p, double x, double y) { p.push_back({Op::MoveTo, x, y}); }
void lineBy(Path& p, double dx, double dy) { p.push_back({Op::LineBy, dx, dy}); }
void H(Path& p, double x) { p.push_back({Op::H, x}); }
void V(Path& p, double y) { p.push_back({Op::V, y}); }
void h(Path& p, double dx) { p.push_back({Op::HBy, dx}); }
void v(Path& p, double dy) { p.push_back({Op::VBy, dy}); }
void curveBy(Path& p, double x1, double y1, double x2, double y2, double x, double y) { p.push_back({Op::CurveBy, x1, y1, x2, y2, x, y}); }
void arcBy(Path& p, int sweep, double radius, double dx, double dy) { p.push_back({Op::ArcBy, radius, dx, dy, 0, 0, 0, sweep}); }
void close(Path& p) { p.push_back({Op::Close}); }
void append(Path& p, const Path& more) { p.insert(p.end(), more.begin(), more.end()); }

// ── Shapes (zelos ConstantProvider) ──────────────────────────────────────────────────────────

enum ShapeType
{
    kHexagonal = 1,
    kRound = 2,
    kSquare = 3,
    kNotch = 5,
};

struct Shape
{
    int type = kRound;
    const Constants* c = nullptr;

    bool dynamic() const { return type != kNotch; }
    double width(double height) const
    {
        if (type == kNotch)
            return c->notchWidth;
        if (type == kSquare)
            return c->cornerRadius;
        const double half = height / 2;
        return half > c->maxDynamicConnectionShapeWidth ? c->maxDynamicConnectionShapeWidth : half;
    }
    double height(double height) const { return type == kNotch ? c->notchHeight : height; }
    double connectionOffsetY(double connectionHeight) const { return connectionHeight / 2; }
    double connectionOffsetX(double connectionWidth) const { return -connectionWidth; }

    void main(Path& p, double height, bool up, bool right) const
    {
        const int sweep = right == up ? 0 : 1;
        if (type == kHexagonal)
        {
            const double half = height / 2;
            const double width = half > c->maxDynamicConnectionShapeWidth ? c->maxDynamicConnectionShapeWidth : half;
            const double forward = up ? -1 : 1;
            const double direction = right ? -1 : 1;
            const double dy = forward * height / 2;
            lineBy(p, -direction * width, dy);
            lineBy(p, direction * width, dy);
        }
        else if (type == kRound)
        {
            const double maxHeight = c->maxDynamicConnectionShapeWidth * 2;
            const double remaining = height > maxHeight ? height - maxHeight : 0;
            const double used = height > maxHeight ? maxHeight : height;
            const double radius = used / 2;
            arcBy(p, sweep, radius, (right ? 1 : -1) * radius, (up ? -1 : 1) * radius);
            v(p, (up ? -1 : 1) * remaining);
            arcBy(p, sweep, radius, (right ? -1 : 1) * radius, (up ? -1 : 1) * radius);
        }
        else if (type == kSquare)
        {
            const double radius = c->cornerRadius;
            const double inner = height - radius * 2;
            arcBy(p, sweep, radius, (right ? 1 : -1) * radius, (up ? -1 : 1) * radius);
            v(p, (up ? -1 : 1) * inner);
            arcBy(p, sweep, radius, (right ? -1 : 1) * radius, (up ? -1 : 1) * radius);
        }
    }
    void pathDown(Path& p, double height) const { main(p, height, false, false); }
    void pathUp(Path& p, double height) const { main(p, height, true, false); }
    void pathRightDown(Path& p, double height) const { main(p, height, false, true); }

    /// The notch (makeNotch): left to right with dir 1, right to left with -1.
    void notch(Path& p, double dir) const
    {
        const double innerWidth = c->notchWidth / 3;
        const double curveWidth = innerWidth / 3;
        const double halfHeight = c->notchHeight / 2;
        const double quarterHeight = halfHeight / 2;
        curveBy(p, dir * curveWidth / 2, 0, dir * curveWidth * 3 / 4, quarterHeight / 2, dir * curveWidth, quarterHeight);
        lineBy(p, dir * curveWidth, halfHeight);
        curveBy(p, dir * curveWidth / 4, quarterHeight / 2, dir * curveWidth / 2, quarterHeight, dir * curveWidth, quarterHeight);
        h(p, dir * innerWidth);
        curveBy(p, dir * curveWidth / 2, 0, dir * curveWidth * 3 / 4, -(quarterHeight / 2), dir * curveWidth, -quarterHeight);
        lineBy(p, dir * curveWidth, -halfHeight);
        curveBy(p, dir * curveWidth / 4, -(quarterHeight / 2), dir * curveWidth / 2, -quarterHeight, dir * curveWidth, -quarterHeight);
    }
    void pathLeft(Path& p) const { notch(p, 1); }
    void pathRight(Path& p) const { notch(p, -1); }
};

/// SHAPE_IN_SHAPE_PADDING[outer][inner] (inner 0: a field).
double shapeInShapePadding(const Constants& c, int outer, int inner)
{
    const double g = c.gridUnit;
    if (outer == kHexagonal)
        return inner == kHexagonal ? 2 * g : 5 * g;
    if (outer == kRound)
        return inner == 0 || inner == kHexagonal ? 3 * g : inner == kRound ? 1 * g : 2 * g;
    return 2 * g;
}

// ── Measurables ──────────────────────────────────────────────────────────────────────────────

enum Kind : unsigned
{
    kField = 1u << 0,
    kHat = 1u << 1,
    kIcon = 1u << 2,
    kInRowSpacer = 1u << 3,
    kInput = 1u << 4,
    kInlineInput = 1u << 5,
    kStatementInput = 1u << 6,
    kPrevious = 1u << 7,
    kNext = 1u << 8,
    kLeftRound = 1u << 9,
    kLeftSquare = 1u << 10,
    kRightRound = 1u << 11,
    kRightSquare = 1u << 12,
    kJagged = 1u << 13,
};

struct Elem
{
    unsigned kind = 0;
    IconBox::Kind icon = IconBox::Kind::Comment;
    double width = 0;
    double height = 0;
    double xPos = 0;
    double centerline = 0;
    double notchOffset = 0;
    // Connections and inputs
    Shape shape;
    const Connection* connection = nullptr;
    const Input* input = nullptr;
    Block* connectedBlock = nullptr;
    double connectedBlockWidth = 0;
    double connectedBlockHeight = 0;
    double connectionWidth = 0;
    double connectionHeight = 0;
    double connectionOffsetX = 0;
    double connectionOffsetY = 0;
    bool connectedBottomNextConnection = false;
    // Fields
    const Field* field = nullptr;
    FieldBox box;
    bool labelOrImage = false;
    bool textInput = false;
    // Hat
    double ascenderHeight = 0;

    bool isSpacer() const { return kind & kInRowSpacer; }
};

enum class RowKind
{
    Top,
    Bottom,
    Input,
    Spacer,
};

struct Row
{
    RowKind kind = RowKind::Input;
    std::vector<Elem> elements;
    double height = 0;
    double width = 0;
    double minHeight = 0;
    double minWidth = 0;
    double widthWithConnectedBlocks = 0;
    double yPos = 0;
    double xPos = 0;
    bool hasExternalInput = false;
    bool hasStatement = false;
    bool hasInlineInput = false;
    bool hasDummyInput = false;
    bool hasJaggedEdge = false;
    double statementEdge = 0;
    std::optional<Align> align;
    double connectedBlockWidths = 0;
    double notchOffset = 0;
    // Top
    double capline = 0;
    double ascenderHeight = 0;
    bool hasPreviousConnection = false;
    // Bottom
    bool hasNextConnection = false;
    double descenderHeight = 0;
    double baseline = 0;
    // Spacer
    bool followsStatement = false;
    bool precedesStatement = false;
    /// A right-aligned dummy input after a left-aligned one in the same row.
    const Input* rightAlignedDummy = nullptr;

    Elem* lastInput()
    {
        for (auto it = elements.rbegin(); it != elements.rend(); ++it)
            if (it->kind & kInput)
                return &*it;
        return nullptr;
    }
    Elem* firstSpacer()
    {
        for (Elem& e : elements)
            if (e.isSpacer())
                return &e;
        return nullptr;
    }
    Elem* lastSpacer()
    {
        for (auto it = elements.rbegin(); it != elements.rend(); ++it)
            if (it->isSpacer())
                return &*it;
        return nullptr;
    }
    bool startsWithElemSpacer() const { return kind == RowKind::Input || kind == RowKind::Spacer; }
    bool endsWithElemSpacer() const
    {
        if (kind == RowKind::Input)
            return !hasExternalInput && !hasStatement;
        return kind == RowKind::Spacer;
    }
    bool isTopOrBottom() const { return kind == RowKind::Top || kind == RowKind::Bottom; }

    void measure()
    {
        switch (kind)
        {
        case RowKind::Input:
        {
            width = minWidth;
            height = minHeight;
            double connected = 0;
            for (const Elem& e : elements)
            {
                width += e.width;
                if (e.kind & kInput)
                {
                    if (e.kind & kStatementInput)
                        connected += e.connectedBlockWidth;
                }
                if (!e.isSpacer())
                    height = std::max(height, e.height);
            }
            connectedBlockWidths = connected;
            widthWithConnectedBlocks = width + connected;
            break;
        }
        case RowKind::Top:
        {
            double h = 0, w = 0, ascender = 0;
            for (const Elem& e : elements)
            {
                w += e.width;
                if (!e.isSpacer())
                {
                    if (e.kind & kHat)
                        ascender = std::max(ascender, e.ascenderHeight);
                    else
                        h = std::max(h, e.height);
                }
            }
            width = std::max(minWidth, w);
            height = std::max(minHeight, h) + ascender;
            ascenderHeight = ascender;
            capline = ascender;
            widthWithConnectedBlocks = width;
            break;
        }
        case RowKind::Bottom:
        {
            double h = 0, w = 0, descender = 0;
            for (const Elem& e : elements)
            {
                w += e.width;
                if (!e.isSpacer())
                {
                    if (e.kind & kNext)
                        descender = std::max(descender, e.height);
                    else
                        h = std::max(h, e.height);
                }
            }
            width = std::max(minWidth, w);
            height = std::max(minHeight, h) + descender;
            descenderHeight = descender;
            widthWithConnectedBlocks = width;
            break;
        }
        case RowKind::Spacer:
            break;
        }
    }
};

// ── Fields ───────────────────────────────────────────────────────────────────────────────────

/// Field.getDisplayText_(): shortened to maxDisplayLength, white space as no-break spaces
/// (same width in our font, so kept as they are).
std::string displayText(std::string text, std::size_t maxLength)
{

    // Count characters, not bytes.
    std::size_t chars = 0;
    for (unsigned char c : text)
        chars += (c & 0xC0) != 0x80;
    if (chars <= maxLength)
        return text;
    const std::size_t keep = maxLength - 2;
    std::size_t bytes = 0;
    for (std::size_t n = 0; bytes < text.size() && n < keep; ++n)
    {
        ++bytes;
        while (bytes < text.size() && (static_cast<unsigned char>(text[bytes]) & 0xC0) == 0x80)
            ++bytes;
    }
    return text.substr(0, bytes) + "…";
}

bool isSimpleReporter(const Block& block)
{
    if (!block.output())
        return false;
    for (const auto& input : block.inputs())
        if (input->connection() || input->fields().size() > 1)
            return false;
    return true;
}

FieldBox measureField(const Block& block, const Field& field, const Constants& c, const TextMeasurer& text)
{
    FieldBox box;
    box.field = &field;
    const double textHeight = c.fieldTextHeight;
    const auto place = [&](double xOffset) {
        box.textX = xOffset;
        box.textY = box.height / 2 - textHeight / 2 + c.fieldTextBaseline;
    };
    switch (field.kind())
    {
    case FieldKind::Label:
    case FieldKind::LabelSerializable:
    {
        box.look = FieldLook::Label;
        box.text = displayText(block.fieldText(field), static_cast<std::size_t>(-1));
        box.width = text.width(box.text);
        box.height = textHeight;
        place(0);
        break;
    }
    case FieldKind::Text:
    case FieldKind::Number:
    {
        const bool full = isSimpleReporter(block);
        box.look = full ? FieldLook::FullBlock : FieldLook::TextBox;
        box.text = displayText(block.fieldText(field), 50);
        const double xOffset = full ? 0 : c.fieldBorderRectXPadding;
        // FieldInput's MINIMUM_WIDTH.
        box.width = std::max(14.0, xOffset * 2 + text.width(box.text));
        box.height = full ? textHeight : std::max(textHeight, c.fieldBorderRectHeight);
        place(xOffset);
        break;
    }
    case FieldKind::Image:
        box.look = FieldLook::Image;
        box.text = field.value();
        box.width = field.width();
        box.height = field.height();
        break;
    case FieldKind::Checkbox:
        box.look = FieldLook::Checkbox;
        box.text = field.value() == "TRUE" ? "✓" : "";
        box.width = c.fieldBorderRectXPadding * 2 + text.width("✓");
        box.height = std::max(textHeight, c.fieldBorderRectHeight);
        place(c.fieldBorderRectXPadding);
        break;
    default:
    {
        // Dropdowns (also variables, pins, remote names, scenes, hubs). A variable getter is
        // drawn without the box too (FieldVariable.shouldAddBorderRect_).
        const bool border = !block.isShadow() && !(field.kind() == FieldKind::Variable && block.type() == "variables_get");
        box.look = border ? FieldLook::Dropdown : FieldLook::ShadowDropdown;
        box.text = displayText(block.fieldText(field), 50);
        const double height = std::max(border ? c.fieldBorderRectHeight : 0.0, textHeight);
        const double textWidth = text.width(box.text);
        const double xPadding = border ? c.fieldBorderRectXPadding : 0;
        const double arrowWidth = c.fieldDropdownSvgArrowSize + c.fieldDropdownSvgArrowPadding;
        box.arrowX = textWidth + xPadding + c.fieldDropdownSvgArrowPadding;
        box.arrowY = height / 2 - c.fieldDropdownSvgArrowSize / 2;
        box.width = textWidth + arrowWidth + xPadding * 2;
        box.height = height;
        place(xPadding);
        break;
    }
    }
    return box;
}

// ── RenderInfo ───────────────────────────────────────────────────────────────────────────────

class Info
{
  public:
    Info(Block& block, const Constants& c, const TextMeasurer& text, LayoutCache& cache) : m_block(block), m_c(c), m_text(text), m_cache(cache)
    {
        if (block.output())
        {
            m_output = Elem{};
            m_output->connection = block.output();
            m_output->shape = shapeFor(*block.output());
            // Dynamic shapes get their size in finalizeOutputConnection_.
        }
        m_isCollapsed = block.isCollapsed();
        m_isMultiRow = !block.inputsInline() || m_isCollapsed;
        for (const auto& input : block.inputs())
            m_statementInputCount += input->type() == InputType::Statement;
        m_hasStatementInput = m_statementInputCount > 0;
        if (m_output)
            m_rightSide = Elem{};
    }

    BlockLayout measureAndDraw()
    {
        createRows();
        addElemSpacing();
        addRowSpacing();
        adjustXPosition();
        computeBounds();
        alignRowElements();
        finalize();
        BlockLayout layout;
        draw(layout);
        return layout;
    }

  private:
    Shape shapeFor(const Connection& connection) const
    {
        Shape s;
        s.c = &m_c;
        if (connection.type() == ConnectionType::Previous || connection.type() == ConnectionType::Next)
        {
            s.type = kNotch;
            return s;
        }
        Check checks = connection.check();
        if (!checks)
            if (const Connection* target = connection.targetConnection())
                checks = target->check();
        if (const auto outputShape = connection.owner().outputShape())
        {
            if (*outputShape == kHexagonal || *outputShape == kRound || *outputShape == kSquare)
            {
                s.type = *outputShape;
                return s;
            }
        }
        s.type = checks && std::ranges::find(*checks, "Boolean") != checks->end() ? kHexagonal : kRound;
        return s;
    }

    bool hasHat() const
    {
        const std::string& hat = m_block.definition() ? m_block.definition()->hat : std::string();
        return (!hat.empty() ? hat == "cap" : m_c.addStartHats) && !m_block.output() && !m_block.previous();
    }

    Elem corner(unsigned kind) const
    {
        Elem e;
        e.kind = kind;
        e.notchOffset = m_c.notchOffsetLeft;
        if (kind & (kLeftRound | kRightRound))
        {
            e.width = m_c.cornerRadius;
            e.height = m_c.cornerRadius / 2;
        }
        return e;
    }

    Elem notchElem(unsigned kind, const Connection* connection) const
    {
        Elem e;
        e.kind = kind;
        e.connection = connection;
        e.shape = shapeFor(*connection);
        e.width = m_c.notchWidth;
        e.height = m_c.notchHeight;
        e.notchOffset = m_c.notchOffsetLeft;
        return e;
    }

    Row newRow(RowKind kind) const
    {
        Row row;
        row.kind = kind;
        row.notchOffset = m_c.notchOffsetLeft;
        return row;
    }

    const Input* firstInput() const { return m_block.inputs().empty() ? nullptr : m_block.inputs().front().get(); }
    const Input* lastInput() const { return m_block.inputs().empty() ? nullptr : m_block.inputs().back().get(); }

    void populateTopRow(Row& top)
    {
        const bool hasPrevious = m_block.previous() != nullptr;
        const bool hat = hasHat();
        top.elements.push_back(corner(m_block.output() || hat ? kLeftSquare : kLeftRound));
        if (hat)
        {
            Elem e;
            e.kind = kHat;
            e.height = m_c.startHatHeight * 0.75;
            e.width = m_c.startHatWidth;
            e.ascenderHeight = e.height;
            e.notchOffset = m_c.notchOffsetLeft;
            top.elements.push_back(e);
        }
        else if (hasPrevious)
        {
            top.hasPreviousConnection = true;
            top.elements.push_back(notchElem(kPrevious, m_block.previous()));
        }
        const Input* first = firstInput();
        const bool precedesStatement = first && first->type() == InputType::Statement;
        top.minHeight = precedesStatement && !m_isCollapsed ? m_c.topRowPrecedesStatementMinHeight : m_c.topRowMinHeight;
        const bool rightSquare = m_block.output() && !m_statementInputCount && !m_block.next();
        top.elements.push_back(corner(rightSquare ? kRightSquare : kRightRound));
    }

    void populateBottomRow(Row& bottom)
    {
        bottom.hasNextConnection = m_block.next() != nullptr;
        const Input* last = lastInput();
        const bool followsStatement = !m_isCollapsed && last && last->type() == InputType::Statement;
        bottom.minHeight = followsStatement ? m_c.bottomRowAfterStatementMinHeight : m_c.bottomRowMinHeight;
        bottom.elements.push_back(corner(m_block.output() ? kLeftSquare : kLeftRound));
        if (bottom.hasNextConnection)
            bottom.elements.push_back(notchElem(kNext, m_block.next()));
        const bool rightSquare = m_block.output() && !m_statementInputCount && !m_block.next();
        bottom.elements.push_back(corner(rightSquare ? kRightSquare : kRightRound));
    }

    bool shouldStartNewRow(const Input& current, const Input* previous) const
    {
        if (!previous)
            return false;
        if (previous->type() == InputType::EndRow)
            return true;
        if (current.type() == InputType::Statement || previous->type() == InputType::Statement)
            return true;
        if (current.type() == InputType::Value || current.type() == InputType::Dummy || current.type() == InputType::EndRow)
            return m_isMultiRow; // !isInline (always inline in zelos) || isMultiRow
        return false;
    }

    Elem inputElem(const Input& input)
    {
        Elem e;
        e.input = &input;
        e.connection = input.connection();
        e.shape = shapeFor(*input.connection());
        e.notchOffset = m_c.notchOffsetLeft;
        e.connectedBlock = input.connection()->target();
        if (e.connectedBlock)
        {
            const Point size = m_cache.stackSize(*e.connectedBlock);
            e.connectedBlockWidth = size.x;
            e.connectedBlockHeight = size.y;
        }
        return e;
    }

    void addInput(const Input& input, Row& row)
    {
        const bool dummy = input.type() == InputType::Dummy || input.type() == InputType::EndRow;
        if (dummy && row.hasDummyInput && row.align == Align::Left && input.align() == Align::Right)
        {
            row.rightAlignedDummy = &input;
            return;
        }
        if (input.type() == InputType::Statement)
        {
            Elem e = inputElem(input);
            e.kind = kInput | kStatementInput;
            e.height = e.connectedBlock ? e.connectedBlockHeight + m_c.statementBottomSpacer : m_c.emptyStatementInputHeight;
            e.width = m_c.statementInputNotchOffset + m_c.notchWidth;
            e.shape.type = kNotch;
            if (e.connectedBlock)
            {
                Block* last = e.connectedBlock;
                while (Block* next = last->nextBlock())
                    last = next;
                if (!last->next())
                {
                    e.height = e.connectedBlockHeight;
                    e.connectedBottomNextConnection = true;
                }
            }
            row.elements.push_back(e);
            row.hasStatement = true;
            if (!row.align)
                row.align = input.align();
            return;
        }
        if (input.type() == InputType::Value)
        {
            Elem e = inputElem(input);
            e.kind = kInput | kInlineInput;
            if (!e.connectedBlock)
            {
                e.height = m_c.emptyInlineInputHeight;
                e.width = m_c.emptyInlineInputPadding;
            }
            else
            {
                e.width = e.connectedBlockWidth;
                e.height = e.connectedBlockHeight;
            }
            e.connectionHeight = e.shape.height(e.height);
            e.connectionWidth = e.shape.width(e.height);
            if (!e.connectedBlock)
                e.width += e.connectionWidth * 2;
            e.connectionOffsetY = e.shape.connectionOffsetY(e.connectionHeight);
            e.connectionOffsetX = e.shape.connectionOffsetX(e.connectionWidth);
            row.elements.push_back(e);
            row.hasInlineInput = true;
        }
        else if (dummy)
        {
            row.minHeight = std::max(row.minHeight, m_block.isShadow() ? m_c.dummyInputShadowMinHeight : m_c.dummyInputMinHeight);
            row.hasDummyInput = true;
        }
        if (!row.align)
            row.align = input.align();
    }

    Elem fieldElem(const Field& field, const Input& input)
    {
        Elem e;
        e.kind = kField;
        e.field = &field;
        e.input = &input;
        e.notchOffset = m_c.notchOffsetLeft;
        e.box = measureField(m_block, field, m_c, m_text);
        e.width = e.box.width;
        e.height = e.box.height;
        e.labelOrImage = field.kind() == FieldKind::Label || field.kind() == FieldKind::LabelSerializable || field.kind() == FieldKind::Image;
        // FieldTextInput, not FieldNumber (both are FieldInputs).
        e.textInput = field.kind() == FieldKind::Text;
        return e;
    }

    void createRows()
    {
        Row top = newRow(RowKind::Top);
        populateTopRow(top);
        m_rows.push_back(std::move(top));
        Row active = newRow(RowKind::Input);
        // Icons by Blockly's weight: mutator, warning, comment.
        const auto addIcon = [&](IconBox::Kind kind) {
            Elem icon;
            icon.kind = kIcon;
            icon.icon = kind;
            icon.width = icon.height = m_c.commentIconSize;
            icon.notchOffset = m_c.notchOffsetLeft;
            active.elements.push_back(icon);
        };
        if (hasMutatorIcon(m_block))
            addIcon(IconBox::Kind::Mutator);
        if (m_block.comment())
            addIcon(IconBox::Kind::Comment);
        const Input* previous = nullptr;
        if (m_isCollapsed)
        {
            // Blockly hides the inputs and adds a dummy input with the block as text.
            m_collapsedInput = std::make_unique<Input>(InputType::Dummy, "_TEMP_COLLAPSED_INPUT");
            m_collapsedField = Field::label("_TEMP_COLLAPSED_FIELD", blockToString(m_block));
            m_collapsedInput->appendField(std::move(m_collapsedField));
            const Input& input = *m_collapsedInput;
            for (const auto& field : input.fields())
                active.elements.push_back(fieldElem(*field, input));
            addInput(input, active);
            active.hasJaggedEdge = true;
            Elem jagged;
            jagged.kind = kJagged;
            jagged.notchOffset = m_c.notchOffsetLeft;
            active.elements.push_back(jagged);
        }
        else
        {
            for (const auto& input : m_block.inputs())
            {
                if (!input->isVisible())
                    continue;
                if (shouldStartNewRow(*input, previous))
                {
                    m_rows.push_back(std::move(active));
                    active = newRow(RowKind::Input);
                }
                for (const auto& field : input->fields())
                    active.elements.push_back(fieldElem(*field, *input));
                addInput(*input, active);
                previous = input.get();
            }
        }
        if (!active.elements.empty() || active.hasDummyInput)
            m_rows.push_back(std::move(active));
        Row bottom = newRow(RowKind::Bottom);
        populateBottomRow(bottom);
        m_rows.push_back(std::move(bottom));
        m_inputRowCount = 0;
        for (const Row& row : m_rows)
            m_inputRowCount += row.kind == RowKind::Input;
    }

    Row& topRow() { return m_rows.front(); }
    Row& bottomRow() { return m_rows.back(); }

    double inRowSpacing(const Elem* prev, const Elem* next)
    {
        if (!prev || !next)
        {
            if (m_output && m_output->shape.dynamic() && !m_hasStatementInput && !bottomRow().hasNextConnection)
                return m_c.noPadding;
        }
        if (!prev && next && (next->kind & kStatementInput))
            return m_c.statementInputPaddingLeft;
        if (prev && (prev->kind & kLeftRound) && next && (next->kind & (kPrevious | kNext)))
            return next->notchOffset - m_c.cornerRadius;
        if (prev && (prev->kind & kLeftSquare) && next && (next->kind & kHat))
            return m_c.noPadding;
        if (prev && (prev->kind & kField) && prev->width == 0)
            return m_c.noPadding;
        return m_c.mediumPadding;
    }

    Elem spacer(double width) const
    {
        Elem e;
        e.kind = kInRowSpacer;
        e.width = width;
        e.height = m_c.spacerDefaultHeight;
        e.notchOffset = m_c.notchOffsetLeft;
        return e;
    }

    void addElemSpacing()
    {
        for (Row& row : m_rows)
        {
            std::vector<Elem> old = std::move(row.elements);
            row.elements.clear();
            if (row.startsWithElemSpacer())
                row.elements.push_back(spacer(inRowSpacing(nullptr, old.empty() ? nullptr : &old.front())));
            if (old.empty())
                continue;
            for (std::size_t e = 0; e + 1 < old.size(); ++e)
            {
                row.elements.push_back(old[e]);
                row.elements.push_back(spacer(inRowSpacing(&old[e], &old[e + 1])));
            }
            row.elements.push_back(old.back());
            if (row.endsWithElemSpacer())
                row.elements.push_back(spacer(inRowSpacing(&old.back(), nullptr)));
        }
    }

    double spacerRowHeight(const Row& prev, const Row& next)
    {
        if (prev.kind == RowKind::Top && next.kind == RowKind::Bottom)
            return m_c.emptyBlockSpacerHeight;
        const bool followsStatement = prev.kind == RowKind::Input && prev.hasStatement;
        const bool precedesStatement = next.kind == RowKind::Input && next.hasStatement;
        if (precedesStatement || followsStatement)
        {
            const double height = std::max(m_c.notchHeight, m_c.insideCornerSize);
            return precedesStatement && followsStatement ? std::max(height, m_c.dummyInputMinHeight) : height;
        }
        if (prev.kind == RowKind::Top)
        {
            if (!prev.hasPreviousConnection && (!m_output || m_hasStatementInput))
                return std::abs(m_c.notchHeight - m_c.cornerRadius);
            return m_c.noPadding;
        }
        if (next.kind == RowKind::Bottom)
        {
            if (!m_output)
                return std::max(topRow().minHeight, std::max(m_c.notchHeight, m_c.cornerRadius)) - m_c.cornerRadius;
            if (!next.hasNextConnection && m_hasStatementInput)
                return std::abs(m_c.notchHeight - m_c.cornerRadius);
            return m_c.noPadding;
        }
        return m_c.mediumPadding;
    }

    double spacerRowWidth(const Row& prev, const Row& next) const
    {
        const double width = m_width - m_startX;
        if ((prev.kind == RowKind::Input && prev.hasStatement) || (next.kind == RowKind::Input && next.hasStatement))
            return std::max(width, m_c.statementInputSpacerMinWidth);
        return width;
    }

    void addRowSpacing()
    {
        std::vector<Row> old = std::move(m_rows);
        m_rows.clear();
        for (std::size_t r = 0; r < old.size(); ++r)
        {
            m_rows.push_back(old[r]);
            if (r + 1 != old.size())
            {
                Row s = newRow(RowKind::Spacer);
                s.height = spacerRowHeight(old[r], old[r + 1]);
                s.width = spacerRowWidth(old[r], old[r + 1]);
                s.elements.push_back(spacer(s.width));
                s.followsStatement = old[r].hasStatement;
                s.precedesStatement = old[r + 1].hasStatement;
                m_rows.push_back(std::move(s));
            }
        }
    }

    void adjustXPosition()
    {
        const double notchTotalWidth = m_c.notchOffsetLeft + m_c.notchWidth;
        double minXPos = notchTotalWidth;
        for (std::size_t i = 2; i + 1 < m_rows.size(); i += 2)
        {
            const Row& prevSpacer = m_rows[i - 1];
            Row& row = m_rows[i];
            const Row& nextSpacer = m_rows[i + 1];
            const bool hasPrevNotch = i == 2 ? topRow().hasPreviousConnection : prevSpacer.followsStatement;
            const bool hasNextNotch = i + 2 >= m_rows.size() - 1 ? bottomRow().hasNextConnection : nextSpacer.precedesStatement;
            if (row.kind == RowKind::Input && row.hasStatement)
            {
                row.measure();
                const Elem* last = row.lastInput();
                minXPos = row.width - (last ? last->width : 0) + notchTotalWidth;
            }
            else if (hasPrevNotch && (i == 2 || hasNextNotch) && row.kind == RowKind::Input && !row.hasStatement)
            {
                double xCursor = row.xPos;
                Elem* prevInRowSpacer = nullptr;
                for (Elem& elem : row.elements)
                {
                    if (elem.isSpacer())
                        prevInRowSpacer = &elem;
                    if (prevInRowSpacer && (elem.kind & (kField | kInput)))
                    {
                        if (xCursor < minXPos && !((elem.kind & kField) && elem.labelOrImage))
                            prevInRowSpacer->width += minXPos - xCursor;
                    }
                    xCursor += elem.width;
                }
            }
        }
    }

    void computeBounds()
    {
        double widestStatementRowFields = 0;
        double blockWidth = 0;
        double widestRowWithConnectedBlocks = 0;
        for (Row& row : m_rows)
        {
            row.measure();
            blockWidth = std::max(blockWidth, row.width);
            if (row.hasStatement)
            {
                const Elem* statement = row.lastInput();
                widestStatementRowFields = std::max(widestStatementRowFields, row.width - (statement ? statement->width : 0));
            }
            widestRowWithConnectedBlocks = std::max(widestRowWithConnectedBlocks, row.widthWithConnectedBlocks);
        }
        m_statementEdge = widestStatementRowFields;
        m_width = blockWidth;
        for (Row& row : m_rows)
            if (row.hasStatement)
                row.statementEdge = m_statementEdge;
        m_widthWithChildren = std::max(blockWidth, widestRowWithConnectedBlocks);
        if (m_output)
        {
            m_startX = m_output->width;
            m_width += m_output->width;
            m_widthWithChildren += m_output->width;
        }
    }

    double desiredRowWidth(const Row& row) const
    {
        if (row.hasStatement)
            return m_width - m_startX - m_c.insideCornerSize;
        return m_width - m_startX;
    }

    void addAlignmentPadding(Row& row, double missing)
    {
        if (row.rightAlignedDummy)
        {
            Elem* divider = nullptr;
            for (Elem& elem : row.elements)
            {
                if (elem.isSpacer())
                    divider = &elem;
                if ((elem.kind & kField) && elem.input == row.rightAlignedDummy)
                    break;
            }
            if (divider)
            {
                divider->width += missing;
                row.width += missing;
                return;
            }
        }
        Elem* first = row.firstSpacer();
        Elem* last = row.lastSpacer();
        if (row.hasExternalInput || row.hasStatement)
            row.widthWithConnectedBlocks += missing;
        const Align align = row.align.value_or(Align::Left);
        if (row.align && align == Align::Left && last)
            last->width += missing;
        else if (row.align && align == Align::Centre && first && last)
        {
            first->width += missing / 2;
            last->width += missing / 2;
        }
        else if (row.align && align == Align::Right && first)
            first->width += missing;
        else if (last)
            last->width += missing;
        else
            return;
        row.width += missing;
    }

    void alignStatementRow(Row& row)
    {
        Elem* statement = row.lastInput();
        if (!statement)
            return;
        double current = row.width - statement->width;
        double desired = m_statementEdge;
        if (desired - current > 0)
            addAlignmentPadding(row, desired - current);
        statement = row.lastInput();
        current = row.width;
        desired = desiredRowWidth(row);
        statement->width += desired - current;
        statement->height = std::max(statement->height, row.height);
        row.width += desired - current;
        row.widthWithConnectedBlocks = std::max(row.width, m_statementEdge + row.connectedBlockWidths);
    }

    void alignRowElements()
    {
        for (Row& row : m_rows)
        {
            if (row.hasStatement)
                alignStatementRow(row);
            else
            {
                const double missing = desiredRowWidth(row) - row.width;
                if (missing > 0)
                    addAlignmentPadding(row, missing);
                if (row.isTopOrBottom())
                    row.widthWithConnectedBlocks = row.width;
            }
        }
    }

    void finalizeOutputConnection()
    {
        if (!m_output || !m_output->shape.dynamic())
            return;
        double yCursor = 0;
        for (Row& row : m_rows)
        {
            row.yPos = yCursor;
            yCursor += row.height;
        }
        m_height = yCursor;
        const double blockHeight = bottomRow().hasNextConnection ? m_height - bottomRow().descenderHeight : m_height;
        const double connectionHeight = m_output->shape.height(blockHeight);
        const double connectionWidth = m_output->shape.width(blockHeight);
        m_output->height = connectionHeight;
        m_output->width = connectionWidth;
        m_output->connectionOffsetY = m_output->shape.connectionOffsetY(connectionHeight);
        m_output->connectionOffsetX = m_output->shape.connectionOffsetX(connectionWidth);
        double rightConnectionWidth = 0;
        if (!m_hasStatementInput && !bottomRow().hasNextConnection)
        {
            rightConnectionWidth = connectionWidth;
            m_rightSide->height = connectionHeight;
            m_rightSide->width = rightConnectionWidth;
            m_rightSide->centerline = connectionHeight / 2;
            m_rightSide->xPos = m_width + rightConnectionWidth;
        }
        m_startX = connectionWidth;
        m_width += connectionWidth + rightConnectionWidth;
        m_widthWithChildren += connectionWidth + rightConnectionWidth;
    }

    /// Output shape of a block as drawn (its own layout), for shape-in-shape padding.
    int outputShapeOf(Block& block)
    {
        return m_cache.layout(block).outputShape;
    }

    double negativeSpacing(const Elem* elem)
    {
        if (!elem || !m_output)
            return 0;
        const double connectionWidth = m_output->width;
        const int outer = m_output->shape.type;
        if (m_inputRowCount > 1)
        {
            if (outer == kRound)
            {
                const double maxWidth = m_c.maxDynamicConnectionShapeWidth;
                const double width = m_height / 2 > maxWidth ? maxWidth : m_height / 2;
                const double topPadding = m_c.smallPadding;
                const double roundPadding = width * (1 - std::sin(std::acos((width - topPadding) / width)));
                return connectionWidth - roundPadding;
            }
            return 0;
        }
        if (elem->kind & kInlineInput)
        {
            Block* connected = elem->connectedBlock;
            const int inner = connected ? outputShapeOf(*connected) : elem->shape.type;
            if (connected && connected->output())
            {
                int statements = 0;
                for (const auto& input : connected->inputs())
                    statements += input->type() == InputType::Statement;
                if (statements || connected->next())
                    return 0;
            }
            if (outer == kHexagonal && outer != inner)
                return 0;
            return connectionWidth - shapeInShapePadding(m_c, outer, inner);
        }
        if (elem->kind & kField)
        {
            if (outer == kRound && elem->textInput)
                return connectionWidth - 2.75 * m_c.gridUnit;
            return connectionWidth - shapeInShapePadding(m_c, outer, 0);
        }
        if (elem->kind & kIcon)
            return m_c.smallPadding;
        return 0;
    }

    void finalizeHorizontalAlignment()
    {
        if (!m_output || m_hasStatementInput || bottomRow().hasNextConnection)
            return;
        double totalNegativeSpacing = 0;
        for (Row& row : m_rows)
        {
            if (row.kind != RowKind::Input)
                continue;
            const Elem* firstElem = row.elements.size() > 1 ? &row.elements[1] : nullptr;
            const Elem* lastElem = row.elements.size() >= 2 ? &row.elements[row.elements.size() - 2] : nullptr;
            double left = negativeSpacing(firstElem);
            double right = negativeSpacing(lastElem);
            totalNegativeSpacing = left + right;
            const double minBlockWidth = m_c.minBlockWidth + m_output->width * 2;
            if (m_width - totalNegativeSpacing < minBlockWidth)
            {
                totalNegativeSpacing = m_width - minBlockWidth;
                left = totalNegativeSpacing / 2;
                right = totalNegativeSpacing / 2;
            }
            row.elements.insert(row.elements.begin(), spacer(-left));
            row.elements.push_back(spacer(-right));
        }
        if (totalNegativeSpacing)
        {
            m_width -= totalNegativeSpacing;
            m_widthWithChildren -= totalNegativeSpacing;
            m_rightSide->xPos -= totalNegativeSpacing;
            for (Row& row : m_rows)
            {
                if (row.isTopOrBottom())
                    row.elements[1].width -= totalNegativeSpacing;
                row.width -= totalNegativeSpacing;
                row.widthWithConnectedBlocks -= totalNegativeSpacing;
            }
        }
    }

    void finalizeVerticalAlignment()
    {
        if (m_output)
            return;
        for (std::size_t i = 2; i + 1 < m_rows.size(); i += 2)
        {
            Row& prevSpacer = m_rows[i - 1];
            Row& row = m_rows[i];
            Row& nextSpacer = m_rows[i + 1];
            const bool firstRow = i == 2;
            const bool hasPrevNotch = firstRow ? topRow().hasPreviousConnection : prevSpacer.followsStatement;
            const bool hasNextNotch = i + 2 >= m_rows.size() - 1 ? bottomRow().hasNextConnection : nextSpacer.precedesStatement;
            if (!hasPrevNotch)
                continue;
            const bool singleTextOrImage = row.elements.size() == 3 && (row.elements[1].kind & kField) && row.elements[1].labelOrImage;
            if (!firstRow && singleTextOrImage)
            {
                prevSpacer.height -= m_c.smallPadding;
                nextSpacer.height -= m_c.smallPadding;
                row.height -= m_c.mediumPadding;
            }
            else if (!firstRow && !hasNextNotch)
                prevSpacer.height += m_c.smallPadding;
            else if (hasNextNotch)
            {
                bool tall = false;
                for (const Elem& elem : row.elements)
                    if ((elem.kind & kInlineInput) && elem.connectedBlock && !elem.connectedBlock->isShadow() &&
                        m_cache.stackSize(*elem.connectedBlock).y >= 40)
                    {
                        tall = true;
                        break;
                    }
                if (tall)
                {
                    prevSpacer.height -= m_c.smallPadding;
                    nextSpacer.height -= m_c.smallPadding;
                }
            }
        }
    }

    double elemCenterline(const Row& row, const Elem& elem)
    {
        if (row.hasStatement && !elem.isSpacer() && !(elem.kind & kStatementInput))
            return row.yPos + m_c.emptyStatementInputHeight / 2;
        if ((elem.kind & kInlineInput) && elem.connectedBlock && elem.connectedBlock->output() && elem.connectedBlock->next())
            return row.yPos + m_cache.layout(*elem.connectedBlock).height / 2;
        if (elem.isSpacer())
            return row.yPos + elem.height / 2;
        if (row.kind == RowKind::Bottom)
        {
            const double baseline = row.yPos + row.height - row.descenderHeight;
            if (elem.kind & kNext)
                return baseline + elem.height / 2;
            return baseline - elem.height / 2;
        }
        if (row.kind == RowKind::Top)
        {
            if (elem.kind & kHat)
                return row.capline - elem.height / 2;
            return row.capline + elem.height / 2;
        }
        return row.yPos + row.height / 2;
    }

    void finalize()
    {
        finalizeOutputConnection();
        finalizeHorizontalAlignment();
        finalizeVerticalAlignment();
        // Common finalize_().
        double widest = 0;
        double yCursor = 0;
        for (Row& row : m_rows)
        {
            row.yPos = yCursor;
            row.xPos = m_startX;
            yCursor += row.height;
            widest = std::max(widest, row.widthWithConnectedBlocks);
            double xCursor = row.xPos;
            for (Elem& elem : row.elements)
            {
                if (elem.isSpacer())
                    elem.height = row.height;
                elem.xPos = xCursor;
                elem.centerline = elemCenterline(row, elem);
                xCursor += elem.width;
            }
        }
        if (m_output && m_block.next())
            if (Block* target = m_block.nextBlock())
                widest = std::max(widest, m_cache.stackSize(*target).x);
        m_widthWithChildren = widest + m_startX;
        m_height = yCursor;
        m_startY = topRow().capline;
        bottomRow().baseline = yCursor - bottomRow().descenderHeight;
        if (m_rightSide)
            m_widthWithChildren += m_rightSide->width;
    }

    // ── Drawer ──

    void drawTop(Path& p)
    {
        Row& top = topRow();
        moveBy(p, top.xPos, m_startY);
        for (const Elem& elem : top.elements)
        {
            if (elem.kind & kLeftRound)
            {
                moveBy(p, 0, m_c.cornerRadius);
                arcBy(p, 1, m_c.cornerRadius, m_c.cornerRadius, -m_c.cornerRadius);
            }
            else if (elem.kind & kRightRound)
                arcBy(p, 1, m_c.cornerRadius, m_c.cornerRadius, m_c.cornerRadius);
            else if (elem.kind & kPrevious)
                elem.shape.pathLeft(p);
            else if (elem.kind & kHat)
                curveBy(p, 25, -m_c.startHatHeight, 71, -m_c.startHatHeight, m_c.startHatWidth, 0);
            else if (elem.isSpacer())
                h(p, elem.width);
        }
        v(p, top.height - top.ascenderHeight);
    }

    void drawStatementInput(Path& p, Row& row)
    {
        const Elem* input = row.lastInput();
        const double r = m_c.insideCornerSize;
        const double x = input->xPos + input->notchOffset + m_c.notchWidth;
        H(p, x);
        input->shape.pathRight(p);
        h(p, -(input->notchOffset - r));
        arcBy(p, 0, r, -r, r); // pathTop
        v(p, row.height - 2 * r);
        arcBy(p, 0, r, r, r); // pathBottom
        h(p, input->notchOffset - r);
        if (!input->connectedBottomNextConnection)
            input->shape.pathLeft(p);
        H(p, row.xPos + row.width);
    }

    void drawRightSideRow(Path& p, const Row& row)
    {
        if (row.height <= 0)
            return;
        if (row.kind == RowKind::Spacer && (row.precedesStatement || row.followsStatement))
        {
            const double r = m_c.insideCornerSize;
            const double remaining = row.height - (row.precedesStatement ? r : 0);
            if (row.followsStatement)
                arcBy(p, 1, r, r, r); // pathBottomRight
            if (remaining > 0)
                V(p, row.yPos + remaining);
            if (row.precedesStatement)
                arcBy(p, 1, r, -r, r); // pathTopRight
            return;
        }
        V(p, row.yPos + row.height);
    }

    void drawBottom(Path& p)
    {
        Row& bottom = bottomRow();
        double rightCornerYOffset = 0;
        Path tail;
        for (auto it = bottom.elements.rbegin(); it != bottom.elements.rend(); ++it)
        {
            const Elem& elem = *it;
            if (elem.kind & kNext)
                elem.shape.pathRight(tail);
            else if (elem.kind & kLeftSquare)
                H(tail, bottom.xPos);
            else if (elem.kind & kLeftRound)
                arcBy(tail, 1, m_c.cornerRadius, -m_c.cornerRadius, -m_c.cornerRadius);
            else if (elem.kind & kRightRound)
            {
                arcBy(tail, 1, m_c.cornerRadius, -m_c.cornerRadius, m_c.cornerRadius);
                rightCornerYOffset = m_c.cornerRadius;
            }
            else if (elem.isSpacer())
                h(tail, -elem.width);
        }
        V(p, bottom.baseline - rightCornerYOffset);
        append(p, tail);
    }

    void drawLeftDynamic(Path& p)
    {
        m_output->shape.pathUp(p, m_output->height);
        close(p);
    }

    void draw(BlockLayout& layout)
    {
        Path& p = layout.outline;
        const bool dynamicOutput = m_output && m_output->shape.dynamic();
        if (dynamicOutput && !m_hasStatementInput && !bottomRow().hasNextConnection)
        {
            moveBy(p, topRow().xPos, m_startY);
            h(p, topRow().width);
            m_output->shape.pathRightDown(p, m_output->height);
            V(p, bottomRow().baseline);
            h(p, -bottomRow().width);
            drawLeftDynamic(p);
        }
        else
        {
            drawTop(p);
            for (std::size_t r = 1; r + 1 < m_rows.size(); ++r)
            {
                Row& row = m_rows[r];
                if (row.hasJaggedEdge)
                    v(p, row.height);
                else if (row.hasStatement)
                    drawStatementInput(p, row);
                else
                    drawRightSideRow(p, row);
            }
            drawBottom(p);
            if (dynamicOutput)
                drawLeftDynamic(p);
            else
                close(p);
        }

        // Connections and internals.
        if (topRow().hasPreviousConnection)
            layout.connections.push_back({m_block.previous(), {topRow().xPos + topRow().notchOffset, 0}});
        for (const Elem& elem : bottomRow().elements)
            if (elem.kind & kNext)
                layout.connections.push_back({m_block.next(), {elem.xPos, bottomRow().baseline}});
        if (m_output)
            layout.connections.push_back({m_block.output(), {m_startX + m_output->connectionOffsetX, m_output->connectionOffsetY}});
        for (const Row& row : m_rows)
        {
            for (const Elem& elem : row.elements)
            {
                if (elem.kind & kInlineInput)
                {
                    const double yPos = elem.centerline - elem.height / 2;
                    layout.connections.push_back({elem.connection, {elem.xPos + elem.connectionWidth + elem.connectionOffsetX, yPos + elem.connectionOffsetY}});
                    if (!elem.connectedBlock)
                    {
                        InputHole hole;
                        hole.input = elem.input;
                        const double width = elem.width - elem.connectionWidth * 2;
                        moveTo(hole.path, elem.xPos + elem.connectionWidth, yPos);
                        h(hole.path, width);
                        elem.shape.pathRightDown(hole.path, elem.height);
                        h(hole.path, -width);
                        elem.shape.pathUp(hole.path, elem.height);
                        close(hole.path);
                        layout.holes.push_back(std::move(hole));
                    }
                }
                else if (elem.kind & kStatementInput)
                    layout.connections.push_back({elem.connection, {row.xPos + row.statementEdge + elem.notchOffset, row.yPos}});
                else if (elem.kind & kField)
                {
                    if (elem.field->name() == "_TEMP_COLLAPSED_FIELD")
                    {
                        FieldBox box = elem.box;
                        box.field = nullptr;
                        box.x = elem.xPos;
                        box.y = elem.centerline - elem.height / 2;
                        layout.fields.push_back(box);
                        continue;
                    }
                    FieldBox box = elem.box;
                    box.x = elem.xPos;
                    box.y = elem.centerline - elem.height / 2;
                    layout.fullBlockField = layout.fullBlockField || box.look == FieldLook::FullBlock;
                    layout.fields.push_back(box);
                }
                else if (elem.kind & kIcon)
                    layout.icons.push_back({elem.icon, {elem.xPos, elem.centerline - elem.height / 2}, elem.width});
            }
        }
        layout.width = m_width;
        layout.height = m_height;
        layout.widthWithChildren = m_widthWithChildren;
        layout.outputShape = m_output ? m_output->shape.type : 0;
    }

    Block& m_block;
    const Constants& m_c;
    const TextMeasurer& m_text;
    LayoutCache& m_cache;
    std::optional<Elem> m_output;
    std::optional<Elem> m_rightSide;
    std::vector<Row> m_rows;
    bool m_isCollapsed = false;
    bool m_isMultiRow = false;
    int m_statementInputCount = 0;
    bool m_hasStatementInput = false;
    int m_inputRowCount = 0;
    double m_width = 0;
    double m_widthWithChildren = 0;
    double m_height = 0;
    double m_statementEdge = 0;
    double m_startX = 0;
    double m_startY = 0;
    std::unique_ptr<Input> m_collapsedInput;
    std::unique_ptr<Field> m_collapsedField;
};

} // namespace

// ── Public ───────────────────────────────────────────────────────────────────────────────────

const ConnectionPoint* BlockLayout::find(const Connection* connection) const
{
    for (const ConnectionPoint& point : connections)
        if (point.connection == connection)
            return &point;
    return nullptr;
}

Constants Constants::make(const Theme& theme, const TextMeasurer& text)
{
    Constants c;
    c.fontSizePt = theme.fontSize;
    c.addStartHats = theme.startHats;
    c.fieldTextHeight = text.height();
    c.fieldTextBaseline = text.baseline();
    c.fieldBorderRectHeight = c.fieldTextHeight + c.fieldBorderRectYPadding * 2;
    return c;
}

LayoutCache::LayoutCache(Constants constants, std::shared_ptr<const TextMeasurer> text) : m_constants(constants), m_text(std::move(text)) {}

const BlockLayout& LayoutCache::layout(Block& block)
{
    if (const auto it = m_layouts.find(&block); it != m_layouts.end())
        return it->second;
    // Blocks below first: their sizes shape this one.
    for (Block* child : block.children())
        layout(*child);
    BlockLayout computed = compute(block);
    return m_layouts.emplace(&block, std::move(computed)).first->second;
}

BlockLayout LayoutCache::compute(Block& block)
{
    Info info(block, m_constants, *m_text, *this);
    return info.measureAndDraw();
}

Point LayoutCache::stackSize(Block& block)
{
    const BlockLayout& own = layout(block);
    Point size{own.widthWithChildren, own.height};
    if (Block* next = block.nextBlock())
    {
        const Point below = stackSize(*next);
        size.y += below.y - m_constants.notchHeight;
        size.x = std::max(size.x, below.x);
    }
    return size;
}

void LayoutCache::invalidate(const Block& block)
{
    for (const Block* b = &block; b; b = b->parent())
        m_layouts.erase(b);
}

void LayoutCache::clear()
{
    m_layouts.clear();
}

void LayoutCache::positions(Block& top, std::unordered_map<const Block*, Point>& out)
{
    const BlockLayout& parentLayout = layout(top);
    const Point at = out.contains(&top) ? out[&top] : top.position();
    out[&top] = at;
    for (Block* child : top.children())
    {
        const Connection* parentConnection = child->parentConnection();
        const Connection* childConnection = child->output() && child->output()->target() ? child->output() : child->previous();
        const BlockLayout& childLayout = layout(*child);
        const ConnectionPoint* from = parentLayout.find(parentConnection);
        const ConnectionPoint* to = childLayout.find(childConnection);
        Point position = at;
        if (from && to)
            position = {at.x + from->offset.x - to->offset.x, at.y + from->offset.y - to->offset.y};
        out[child] = position;
        positions(*child, out);
    }
}

bool hasMutatorIcon(const Block& block)
{
    // Types with a mutator dialog (compose/decompose) in Blockly.
    const std::string& type = block.type();
    return !block.isShadow() && (type == "controls_if" || type == "text_join" || type == "lists_create_with" ||
                                 type == "procedures_defnoreturn" || type == "procedures_defreturn");
}

std::string blockToString(const Block& block, std::size_t maxLength)
{
    std::vector<std::string> tokens;
    const std::function<void(const Block&)> collect = [&](const Block& b) {
        if (b.isPlaceholder())
        {
            tokens.push_back(b.type());
            return;
        }
        for (const auto& input : b.inputs())
        {
            for (const auto& field : input->fields())
            {
                if (field->kind() == FieldKind::Image)
                    continue;
                const std::string text = b.fieldText(*field);
                if (!text.empty())
                    tokens.push_back(text);
            }
            if (Connection* connection = input->connection())
            {
                if (Block* child = connection->target())
                {
                    const bool parentheses = child->output() && child->inputs().size() > 1;
                    if (parentheses)
                        tokens.push_back("(");
                    collect(*child);
                    if (parentheses)
                        tokens.push_back(")");
                }
                else if (input->type() == InputType::Value)
                    tokens.push_back("?");
            }
        }
    };
    collect(block);
    std::string text;
    for (std::size_t i = 0; i < tokens.size(); ++i)
    {
        const bool noSpace = i == 0 || tokens[i] == ")" || tokens[i - 1] == "(";
        text += (noSpace ? "" : " ") + tokens[i];
    }
    std::size_t chars = 0;
    for (unsigned char c : text)
        chars += (c & 0xC0) != 0x80;
    if (chars > maxLength)
    {
        std::size_t bytes = 0;
        for (std::size_t n = 0; bytes < text.size() && n + 3 < maxLength; ++n)
        {
            ++bytes;
            while (bytes < text.size() && (static_cast<unsigned char>(text[bytes]) & 0xC0) == 0x80)
                ++bytes;
        }
        text = text.substr(0, bytes) + "...";
    }
    return text;
}

} // namespace b2op::blocks
