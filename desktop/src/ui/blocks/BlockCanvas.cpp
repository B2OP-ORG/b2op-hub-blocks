#include "BlockCanvas.h"

#include "blocks/AutoShadow.h"
#include "blocks/Checks.h"
#include "blocks/ErrorKeys.h"
#include "blocks/Rules.h"

#include "base/Json.h"
#include "base/Log.h"
#include "i18n/Translations.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/Widgets.h"

#include "base/Strings.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <random>
#include <tuple>

namespace b2op::ui
{

using blocks::Block;
using blocks::Connection;
using blocks::ConnectionType;
using blocks::Json;
using blocks::Point;

namespace
{

/// Blockly's config: pixels before a press becomes a drag, and the snapping distances in
/// workspace units.
constexpr float kDragRadius = 5;
constexpr double kSnapRadius = 28;
constexpr double kConnectingSnapRadius = 28;
constexpr double kCurrentConnectionPreference = 8;
constexpr int kBumpRandomness = 10;
constexpr std::size_t kMaxTrash = 32;
/// Pixels from the canvas's edge where a drag scrolls it.
constexpr float kEdgeScroll = 30;
/// Keys of warning bubbles among the bubbles' places.
constexpr std::string_view kWarningKey = "warning:";
/// Blockly's TextInputBubble.MIN_SIZE (with its borders).
constexpr double kMinBubbleWidth = 45 + 12;
constexpr double kMinBubbleHeight = 20 + 12;

double distance(Point a, Point b)
{
    return std::hypot(a.x - b.x, a.y - b.y);
}

/// Every block of a stack.
std::vector<Block*> descendants(Block& root)
{
    std::vector<Block*> out;
    root.forEachDescendant([&](Block& b) { out.push_back(&b); });
    return out;
}

std::vector<Connection*> connectionsOf(Block& block)
{
    std::vector<Connection*> out;
    for (Connection* c : {block.output(), block.previous(), block.next()})
        if (c)
            out.push_back(c);
    if (!block.isCollapsed())
        for (const auto& input : block.inputs())
            if (input->connection())
                out.push_back(input->connection());
    return out;
}

/// Blockly's JSON of a deleted block for the trash: without ids and where it was.
Json trashJson(Json state)
{
    if (!state.is_object())
        return state;
    state.erase("id");
    state.erase("x");
    state.erase("y");
    if (state.contains("inputs"))
        for (auto& [name, connection] : state["inputs"].items())
            for (const char* kind : {"block", "shadow"})
                if (connection.contains(kind))
                    connection[kind] = trashJson(connection[kind]);
    if (state.contains("next"))
        for (const char* kind : {"block", "shadow"})
            if (state["next"].contains(kind))
                state["next"][kind] = trashJson(state["next"][kind]);
    return state;
}

} // namespace

// ── Library ──────────────────────────────────────────────────────────────────────────────────

std::shared_ptr<const blocks::Library> blockLibrary(std::string* error, std::string_view languageWanted)
{
    static std::map<std::string, std::shared_ptr<const blocks::Library>> loaded;
    static std::map<std::string, std::string> errors;
    const std::string language = languageWanted.empty() ? i18n::translations().language() : std::string(languageWanted);
    if (const auto it = loaded.find(language); it != loaded.end())
        return it->second;
    if (const auto it = errors.find(language); it != errors.end())
    {
        if (error)
            *error = it->second;
        return nullptr;
    }
    base::Result<std::shared_ptr<const blocks::Library>> library = blocks::Library::load(resourcesPath() / "generated" / "blocks", language);
    if (!library)
    {
        base::log::error("blocks: {}", library.error().detail);
        errors[language] = i18n::tr(library.error());
        if (error)
            *error = errors[language];
        return nullptr;
    }
    return loaded[language] = *library;
}

// ── Flyout ───────────────────────────────────────────────────────────────────────────────────

namespace
{

/// Blockly's flyout: margins and the gap between items, in workspace units.
constexpr double kFlyoutMargin = 16;
constexpr double kFlyoutGap = 24;
constexpr double kLabelHeight = 20;
constexpr double kButtonHeight = 32;
constexpr double kButtonPadding = 12;

} // namespace

void BlockFlyout::show(const std::shared_ptr<const blocks::Library>& library, const std::shared_ptr<BlockTextMeasurer>& text,
                       const std::vector<Json>& states)
{
    std::vector<blocks::FlyoutItem> items;
    for (const Json& state : states)
    {
        blocks::FlyoutItem item;
        item.block = state;
        items.push_back(std::move(item));
    }
    show(library, text, std::move(items));
}

void BlockFlyout::show(const std::shared_ptr<const blocks::Library>& library, const std::shared_ptr<BlockTextMeasurer>& text,
                       std::vector<blocks::FlyoutItem> items, const blocks::Workspace* variables)
{
    const bool reopen = m_open;
    m_open = true;
    m_painter.clear();
    m_blocks.clear();
    m_at.clear();
    m_size.clear();
    m_items = std::move(items);
    m_workspace = std::make_unique<blocks::Workspace>(library);
    if (variables)
        for (const blocks::Variable* v : variables->variables().all())
            m_workspace->variables().add(*v);
    m_layouts = std::make_unique<blocks::LayoutCache>(blocks::Constants::make(library->theme(), *text), text);
    if (!reopen)
        m_scroll = 0;
    const double fontSize = library->theme().fontSize * 4.0 / 3.0;
    double y = kFlyoutMargin;
    m_width = 120;
    for (const blocks::FlyoutItem& item : m_items)
    {
        Block* block = nullptr;
        Point size;
        if (item.kind == blocks::FlyoutItem::Kind::Block)
        {
            block = &blocks::loadBlockState(*m_workspace, item.block, nullptr, false);
            block->setPosition({kFlyoutMargin, y});
            size = m_layouts->stackSize(*block);
        }
        else
        {
            const float width = fonts().regular->CalcTextSizeA(static_cast<float>(fontSize), FLT_MAX, 0, item.text.c_str()).x;
            if (item.kind == blocks::FlyoutItem::Kind::Button)
                size = {width + 2 * kButtonPadding, kButtonHeight};
            else
                size = {width, kLabelHeight};
        }
        m_blocks.push_back(block);
        m_at.push_back({kFlyoutMargin, y});
        m_size.push_back(size);
        m_width = std::max(m_width, size.x + 2 * kFlyoutMargin);
        y += size.y + (item.gap >= 0 ? item.gap : kFlyoutGap);
    }
    m_height = y - kFlyoutGap + kFlyoutMargin;
}

ImRect BlockFlyout::draw(ImDrawList& draw, const ImRect& area, Side side, float scale, const BlockAreaColours& colours, float maxShare)
{
    if (!m_open || !m_workspace)
        return {};
    // Blocks may have grown since they were placed (fields measured now).
    for (std::size_t i = 0; i < m_items.size(); ++i)
        if (m_blocks[i])
        {
            m_size[i] = m_layouts->stackSize(*m_blocks[i]);
            m_width = std::max(m_width, m_size[i].x + 2 * kFlyoutMargin);
        }
    // A share of 1 or more: the whole area (a list of its own, not beside the blocks).
    const float w = maxShare >= 1 ? area.GetWidth() : std::min(static_cast<float>(m_width) * scale, area.GetWidth() * maxShare);
    m_rect = side == Side::Right ? ImRect({area.Max.x - w, area.Min.y}, area.Max) : ImRect(area.Min, {area.Min.x + w, area.Max.y});
    const float maxScroll = std::max(0.0f, static_cast<float>(m_height) * scale - m_rect.GetHeight());
    if (m_reveal && *m_reveal < m_items.size())
    {
        // The item fully in view, with the flyout's margin around it where there is room.
        const float top = static_cast<float>(m_at[*m_reveal].y - kFlyoutMargin) * scale;
        const float bottom = static_cast<float>(m_at[*m_reveal].y + m_size[*m_reveal].y + kFlyoutMargin) * scale;
        if (top < m_scroll)
            m_scroll = top;
        else if (bottom > m_scroll + m_rect.GetHeight())
            m_scroll = bottom - m_rect.GetHeight();
    }
    m_reveal.reset();
    m_scroll = std::clamp(m_scroll, 0.0f, maxScroll);
    draw.AddRectFilled(m_rect.Min, m_rect.Max, colours.flyoutBackground);
    draw.PushClipRect(m_rect.Min, m_rect.Max, true);
    m_view.scale = scale;
    m_view.origin = {m_rect.Min.x, m_rect.Min.y - m_scroll};
    m_painter.draw(draw, *m_workspace, *m_layouts, m_view, m_rect, colours);
    // Labels and buttons (Blockly's FlyoutButton): text in the flyout's colours.
    const float fontSize = std::round(static_cast<float>(m_workspace->library().theme().fontSize) * 4 / 3 * scale);
    for (std::size_t i = 0; i < m_items.size(); ++i)
    {
        const blocks::FlyoutItem& item = m_items[i];
        if (item.kind == blocks::FlyoutItem::Kind::Block || fontSize < 4)
            continue;
        const ImVec2 min = m_view.toScreen(m_at[i]);
        const ImVec2 max = m_view.toScreen({m_at[i].x + m_size[i].x, m_at[i].y + m_size[i].y});
        const ImVec2 size = fonts().regular->CalcTextSizeA(fontSize, FLT_MAX, 0, item.text.c_str());
        if (item.kind == blocks::FlyoutItem::Kind::Button)
        {
            const bool hot = ImRect(min, max).Contains(ImGui::GetIO().MousePos);
            draw.AddRectFilled(min, max, hot ? colours.buttonHover : colours.button, 4 * scale);
            draw.AddRect(min, max, colours.buttonBorder, 4 * scale, std::max(1.0f, scale));
            draw.AddText(fonts().regular, fontSize, {std::round((min.x + max.x - size.x) / 2), std::round((min.y + max.y - size.y) / 2)},
                         colours.buttonText, item.text.c_str());
        }
        else
            draw.AddText(fonts().regular, fontSize, {min.x, std::round((min.y + max.y - size.y) / 2)}, colours.flyoutText, item.text.c_str());
    }
    draw.PopClipRect();
    return m_rect;
}

std::optional<std::size_t> BlockFlyout::hit(ImVec2 screen) const
{
    if (!m_open || !m_rect.Contains(screen))
        return std::nullopt;
    Block* block = m_painter.hit(screen);
    if (!block)
        return std::nullopt;
    Block* root = block->root();
    for (std::size_t i = 0; i < m_blocks.size(); ++i)
        if (m_blocks[i] == root)
            return i;
    return std::nullopt;
}

std::optional<std::size_t> BlockFlyout::hitButton(ImVec2 screen) const
{
    if (!m_open || !m_rect.Contains(screen))
        return std::nullopt;
    for (std::size_t i = 0; i < m_items.size(); ++i)
        if (m_items[i].kind == blocks::FlyoutItem::Kind::Button && buttonRect(i).Contains(screen))
            return i;
    return std::nullopt;
}

Block* BlockFlyout::block(std::size_t index) const
{
    return index < m_blocks.size() ? m_blocks[index] : nullptr;
}

ImVec2 BlockFlyout::screenPosition(std::size_t index) const
{
    return m_view.toScreen(m_at.at(index));
}

ImRect BlockFlyout::itemRect(std::size_t index) const
{
    return ImRect(m_view.toScreen(m_at.at(index)), m_view.toScreen({m_at[index].x + m_size[index].x, m_at[index].y + m_size[index].y}));
}

// ── Canvas ───────────────────────────────────────────────────────────────────────────────────

BlockCanvas::BlockCanvas(std::shared_ptr<undo::Scope> scope) : m_history(std::move(scope))
{
    m_view.setWheel(CanvasView::Wheel::Zooms);
    // The arrow keys move the cursor among the blocks, not ImGui's focus.
    m_view.setWindowFlags(ImGuiWindowFlags_NoNavInputs);
}

BlockCanvas::~BlockCanvas()
{
    m_edits.reset();
}

void BlockCanvas::show(std::string_view workspaceJson, const std::function<std::string(const std::string&)>& remoteKind)
{
    const std::string language = i18n::translations().language();
    if (workspaceJson == m_json && language == m_language && (m_workspace || !m_error.empty()))
        return;
    m_json = std::string(workspaceJson);
    m_language = language;
    m_remoteKind = remoteKind;
    load();
}

void BlockCanvas::load()
{
    m_error.clear();
    m_report = {};
    m_drag.reset();
    m_press.reset();
    m_marker.reset();
    m_replaced = nullptr;
    m_edits.reset();
    m_history.clear();
    m_workspace.reset();
    m_layouts.reset();
    m_painter.clear();
    m_library = blockLibrary(&m_error);
    if (!m_library)
        return;
    base::Result<base::Json> state = base::parseJson(m_json);
    if (!state)
    {
        m_error = i18n::tr(blocks::errors::kBlocksDamaged, {{"error", state.error().detail}});
        return;
    }
    m_workspace = std::make_unique<blocks::Workspace>(m_library);
    ++m_loads;
    m_report = blocks::loadWorkspace(*m_workspace, blocks::migrateWorkspaceState(*state, m_remoteKind));
    for (const std::string& problem : m_report.problems)
        base::log::warning("blocks: {}", problem);
    // As the web app: empty inputs get their default shadows when the file opens.
    blocks::fillAllShadows(*m_workspace);
    m_text = std::make_shared<BlockTextMeasurer>(m_library->theme().fontSize);
    m_layouts = std::make_unique<blocks::LayoutCache>(blocks::Constants::make(m_library->theme(), *m_text), m_text);
    m_workspace->setChangeListener(
        [this](const Block* block) {
            if (block)
                m_layouts->invalidate(*block);
            else
                m_layouts->clear();
        },
        [this](const Block& block) {
            m_layouts->forget(block);
            if (m_replaced == &block)
                m_replaced = nullptr;
        });
    m_workspace->setPositionProvider([this](const Block& block) {
        const auto& positions = m_painter.positions();
        const auto it = positions.find(&block);
        return it != positions.end() ? it->second : block.position();
    });
    m_edits = std::make_unique<blocks::Edits>(*m_workspace, m_history);
    m_savedRevision = m_history.revision();
    m_rulesRevision = m_history.revision();
    blocks::updateWarnings(*m_workspace);
    m_textEdit.reset();
    m_menu.reset();
    m_prompt.reset();
    m_bubbleDrag.reset();
    m_slot.clear();
    m_contextMenu.reset();
    m_blockList.reset();
    m_confirm.reset();
    m_openWarnings.clear();
    m_commentAnchors.clear();
    m_bubbleOffsets.clear();
    m_hasContentOrigin = false;
    m_preferredStrip.clear();
    applyEnvironment();
    m_place = true;
}

Block* BlockCanvas::selected() const
{
    return m_workspace && !m_selected.empty() ? m_workspace->blockById(m_selected) : nullptr;
}

std::optional<ImVec2> BlockCanvas::screenOf(std::string_view id, Point offset) const
{
    Block* block = m_workspace ? m_workspace->blockById(id) : nullptr;
    const auto& positions = m_painter.positions();
    const auto it = block ? positions.find(block) : positions.end();
    if (it == positions.end())
        return std::nullopt;
    return m_lastView.toScreen({it->second.x + offset.x, it->second.y + offset.y});
}

std::optional<ImVec2> BlockCanvas::connectionScreen(std::string_view id, std::string_view which)
{
    Block* block = m_workspace ? m_workspace->blockById(id) : nullptr;
    if (!block)
        return std::nullopt;
    const Connection* c = which == "output" ? block->output() : which == "previous" ? block->previous() : which == "next" ? block->next()
                          : block->input(which) ? block->input(which)->connection() : nullptr;
    const blocks::ConnectionPoint* point = c ? m_layouts->layout(*block).find(c) : nullptr;
    if (!point)
        return std::nullopt;
    return screenOf(id, point->offset);
}

std::optional<ImRect> BlockCanvas::fieldRect(std::string_view id, std::string_view name)
{
    Block* block = m_workspace ? m_workspace->blockById(id) : nullptr;
    if (!block)
        return std::nullopt;
    const blocks::Field* field = block->field(name);
    for (const blocks::FieldBox& box : m_layouts->layout(*block).fields)
        if (box.field == field)
        {
            const auto min = screenOf(id, {box.x, box.y});
            const auto max = screenOf(id, {box.x + box.width, box.y + box.height});
            if (min && max)
                return ImRect(*min, *max);
        }
    return std::nullopt;
}

void BlockCanvas::select(Block* block)
{
    // Shadows are not selected: their parent is.
    while (block && block->isShadow())
        block = block->parent();
    m_selected = block ? block->id() : std::string();
    m_slot.clear();
}

void BlockCanvas::measure(Point& min, Point& max)
{
    min = {0, 0};
    max = {0, 0};
    bool first = true;
    for (Block* top : m_workspace->topBlocks())
    {
        const Point at = top->position();
        const Point size = m_layouts->stackSize(*top);
        if (first)
        {
            min = at;
            max = {at.x + size.x, at.y + size.y};
            first = false;
            continue;
        }
        min = {std::min(min.x, at.x), std::min(min.y, at.y)};
        max = {std::max(max.x, at.x + size.x), std::max(max.y, at.y + size.y)};
    }
    // Blockly's content bounds hold the comments on the workspace too.
    for (const blocks::WorkspaceComment& comment : m_workspace->comments())
    {
        const Point at = comment.position;
        const Point end{at.x + comment.width, at.y + comment.height};
        if (first)
        {
            min = at;
            max = end;
            first = false;
            continue;
        }
        min = {std::min(min.x, at.x), std::min(min.y, at.y)};
        max = {std::max(max.x, end.x), std::max(max.y, end.y)};
    }
}

float BlockCanvas::zoomControlsWidth()
{
    return ui::zoomControlsWidth();
}

void BlockCanvas::drawZoomControls()
{
    if (zoomControls(m_view, i18n::tr("desktop.blocks.fit").c_str()))
        m_fit = true;
}

void BlockCanvas::undo()
{
    if (!m_workspace || m_drag)
        return;
    m_edits->undo();
}

void BlockCanvas::redo()
{
    if (!m_workspace || m_drag)
        return;
    m_edits->redo();
}

void BlockCanvas::deleteSelected()
{
    Block* block = selected();
    if (!block || m_drag || !m_slot.empty() || !blocks::canDelete(*block))
        return;
    // The cursor stays where the block was: on the block that moves up, else the empty place.
    Block* next = block->output() ? nullptr : block->nextBlock();
    Block* parent = block->parent();
    std::string slot;
    if (parent && !next)
    {
        for (const auto& input : parent->inputs())
            if (input->connection() && input->connection() == block->parentConnection())
                slot = input->name();
        if (slot.empty())
            slot = std::string(kNextSlot);
    }
    const std::string nextId = next ? next->id() : std::string();
    const std::string parentId = parent ? parent->id() : std::string();
    deleteBlock(*block);
    if (Block* n = m_workspace->blockById(nextId))
        select(n);
    else if (Block* p = m_workspace->blockById(parentId))
        setCursor(p, slot);
    else
        select(nullptr);
    m_revealCursor = true;
}

void BlockCanvas::addToTrash(const Block& block)
{
    // Blockly's trash keeps the block alone when the stack below closes the gap.
    Json state = blocks::saveBlockState(block, false, true, false);
    state.erase("next");
    state = trashJson(std::move(state));
    std::erase(m_trash, state);
    m_trash.push_front(std::move(state));
    while (m_trash.size() > kMaxTrash)
        m_trash.pop_back();
    if (m_flyout.isOpen())
        m_flyout.show(m_library, m_text, std::vector<Json>(m_trash.begin(), m_trash.end()));
}

// ── Drawing ──────────────────────────────────────────────────────────────────────────────────

ImRect BlockCanvas::trashRect(const ImRect& canvas) const
{
    const float size = px(44);
    const ImVec2 max{canvas.Max.x - px(20), canvas.Max.y - px(24)};
    return ImRect({max.x - size, max.y - size}, max);
}

void BlockCanvas::drawTrash(ImDrawList& draw, const ImRect& canvas, bool hot)
{
    const ImRect rect = trashRect(canvas);
    m_trashRect = rect;
    const ImVec2 centre = rect.GetCenter();
    const float radius = rect.GetWidth() / 2;
    draw.AddCircleFilled(centre, radius, withAlpha(palette().panelBg, hot ? 0.95f : 0.7f));
    if (hot)
        draw.AddCircle(centre, radius, palette().accent, 0, px(2));
    const float size = std::round(radius * 1.1f);
    const ImVec2 glyph = fonts().regular->CalcTextSizeA(size, FLT_MAX, 0, icons::kTrash2);
    draw.AddText(fonts().regular, size, {std::round(centre.x - glyph.x / 2), std::round(centre.y - glyph.y / 2)},
                 hot ? palette().accent : palette().dimText, icons::kTrash2);
}

void BlockCanvas::draw(bool darkArea)
{
    if (!m_workspace || !m_layouts)
        return;
    const blocks::Theme& theme = m_library->theme();
    const BlockAreaColours colours = blockAreaColours(theme, darkArea);
    m_darkArea = darkArea;
    drawToolbox(colours, ImGui::GetContentRegionAvail().y);
    ImGui::SameLine(0, 0);
    // The workspace from a margin around the blocks; the view scrolls within it.
    Point min, max;
    measure(min, max);
    if (m_drag)
    {
        // The dragged stack can go anywhere: the area grows with it.
        const Point size = m_layouts->stackSize(*m_drag->block);
        min = {std::min(min.x, m_drag->position.x), std::min(min.y, m_drag->position.y)};
        max = {std::max(max.x, m_drag->position.x + size.x), std::max(max.y, m_drag->position.y + size.y)};
    }
    const double margin = 400;
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const Point origin{min.x - margin, min.y - margin};
    const float factor = m_view.factor();
    // Large enough that the view can start at the blocks' top left however few they are.
    const float start = static_cast<float>(margin - 20);
    const ImVec2 contentSize{std::max(static_cast<float>(max.x - min.x + 2 * margin), start + available.x / std::max(factor, 0.01f)),
                             std::max(static_cast<float>(max.y - min.y + 2 * margin), start + available.y / std::max(factor, 0.01f))};
    if (m_place)
    {
        m_place = false;
        m_placeFrames = 3;
    }
    if (m_placeFrames > 0)
    {
        // Blockly's start: 90 %, blocks at the top left. Again for a few frames: ImGui limits
        // the scroll position to the size the canvas had in the frame before.
        m_view.setZoom(m_startZoom > 0 ? m_startZoom : theme.zoomStart);
        m_view.scrollTo({start, start});
        --m_placeFrames;
        // Bubbles place themselves by the view: again once it stands.
        m_bubbleOffsets.clear();
    }
    if (m_fit)
    {
        m_view.fit({start, start}, {static_cast<float>(max.x - min.x + 40), static_cast<float>(max.y - min.y + 40)});
        m_fit = false;
    }
    // The wheel over a flyout scrolls the flyout.
    std::vector<ImRect> flyouts;
    if (m_toolbox.isOpen())
        flyouts.push_back(m_toolbox.rect());
    if (m_flyout.isOpen())
        flyouts.push_back(m_flyout.rect());
    m_view.setWheelExcluded(std::move(flyouts));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, colours.background);
    m_view.begin("blocks", contentSize);
    ImGui::PopStyleColor();
    ImGuiWindow& window = *ImGui::GetCurrentWindow();
    ImDrawList& draw = *window.DrawList;
    const ImRect clip = window.InnerRect;
    if (m_focusCanvas)
    {
        ImGui::SetWindowFocus();
        m_focusCanvas = false;
    }
    BlockView view;
    view.scale = m_view.factor();
    view.origin = m_view.toScreen({static_cast<float>(-origin.x), static_cast<float>(-origin.y)});
    // The origin of the content moves when the blocks' extent changes: keep the blocks where
    // they are on screen (scrolling itself moves them, of course).
    if (m_hasContentOrigin && m_placeFrames == 0 && (m_contentOrigin.x != origin.x || m_contentOrigin.y != origin.y))
    {
        const ImVec2 shift{static_cast<float>(origin.x - m_contentOrigin.x) * view.scale, static_cast<float>(origin.y - m_contentOrigin.y) * view.scale};
        m_view.scrollBy({-shift.x, -shift.y});
        view.origin = {view.origin.x + shift.x, view.origin.y + shift.y};
    }
    m_contentOrigin = origin;
    m_hasContentOrigin = true;
    m_lastView = view;
    m_canvasRect = clip;

    handleInput(view, clip);
    if (m_history.revision() != m_rulesRevision)
        afterChange();
    if (m_toolbox.isOpen() && m_history.revision() != m_toolboxRevision && !m_drag)
        refreshToolbox();

    BlockPainter::drawGrid(draw, theme, view, clip, colours.grid);
    if (m_revealCursor && !m_drag)
    {
        m_revealCursor = false;
        revealCursor();
        view.origin = m_view.toScreen({static_cast<float>(-origin.x), static_cast<float>(-origin.y)});
        m_lastView = view;
    }
    PaintState state;
    state.selected = m_slot.empty() ? selected() : nullptr;
    state.replaced = m_replaced;
    if (m_drag)
    {
        state.dragged = m_drag->block;
        state.dragOffset = {m_drag->position.x - m_drag->start.x, m_drag->position.y - m_drag->start.y};
    }
    // Everything but the dragged stack under the trash and the flyout; that one above them.
    m_painter.draw(draw, *m_workspace, *m_layouts, view, clip, colours, state);
    if (!m_drag)
        drawCursor(draw);
    drawTrash(draw, clip, m_drag && m_drag->overTrash);
    if (m_flyout.isOpen())
        m_flyout.draw(draw, clip, BlockFlyout::Side::Right, view.scale, colours);
    if (m_toolbox.isOpen())
        m_toolbox.draw(draw, clip, BlockFlyout::Side::Left, m_environment.toolboxScale * scale(), colours);
    drawOverlays(view, clip);
    m_view.end();
}

// ── Input ────────────────────────────────────────────────────────────────────────────────────

void BlockCanvas::handleInput(const BlockView& view, const ImRect& canvas)
{
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;
    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

    // Keys: only while this canvas has the focus.
    if (focused && !io.WantTextInput && !m_menu && !m_prompt && !m_contextMenu && !m_blockList && !m_confirm)
        handleKeys();

    bool onOverlay = m_menu || m_prompt || m_contextMenu || m_blockList || m_confirm || ImGui::IsAnyItemActive();
    for (const ImRect& rect : m_overlays)
        onOverlay = onOverlay || rect.Contains(mouse);
    const bool hovered = m_view.isHovered() && canvas.Contains(mouse) && !onOverlay;
    if (hovered && (io.MouseWheel != 0 || io.MouseWheelH != 0))
    {
        const float steps = io.MouseWheel != 0 ? io.MouseWheel : io.MouseWheelH;
        if (m_toolbox.isOpen() && m_toolbox.rect().Contains(mouse))
            m_toolbox.scrollBy(-steps * px(60));
        else if (m_flyout.isOpen() && m_flyout.rect().Contains(mouse))
            m_flyout.scrollBy(-steps * px(60));
    }
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !m_drag && !m_press)
    {
        ImGui::SetWindowFocus();
        if (m_toolbox.isOpen() && m_toolbox.rect().Contains(mouse))
        {
            if (const auto index = m_toolbox.hit(mouse))
                openContextMenu(mouse, nullptr, *index);
            return;
        }
        if (m_flyout.isOpen() && m_flyout.rect().Contains(mouse))
            return;
        if (m_toolbox.isOpen())
            openCategory({});
        Block* block = m_painter.hit(mouse);
        if (block)
            select(block);
        openContextMenu(mouse, block ? selected() : nullptr, std::nullopt);
        return;
    }
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !m_drag)
    {
        ImGui::SetWindowFocus();
        if (m_toolbox.isOpen() && m_toolbox.rect().Contains(mouse))
        {
            if (const auto button = m_toolbox.hitButton(mouse))
                toolboxButton(m_toolbox.items()[*button]);
            else if (const auto index = m_toolbox.hit(mouse))
                m_press = Press{{}, mouse, std::nullopt, *index, true};
            return;
        }
        // Blockly hides the toolbox's flyout on any click elsewhere.
        if (m_toolbox.isOpen())
            openCategory({});
        const ImRect trash = trashRect(canvas);
        if (trash.Contains(mouse))
        {
            if (m_flyout.isOpen())
                m_flyout.hide();
            else if (!m_trash.empty())
                m_flyout.show(m_library, m_text, std::vector<Json>(m_trash.begin(), m_trash.end()));
            return;
        }
        if (m_flyout.isOpen() && m_flyout.rect().Contains(mouse))
        {
            if (const auto index = m_flyout.hit(mouse))
                m_press = Press{{}, mouse, std::nullopt, *index, false};
            return;
        }
        m_flyout.hide();
        Block* block = m_painter.hit(mouse);
        if (block)
        {
            select(block);
            m_press = Press{block->id(), mouse, m_painter.hitField(mouse, *m_layouts), std::nullopt, false};
        }
        else
        {
            m_selected.clear();
            m_panning = true;
        }
    }
    if (m_panning)
    {
        // Dragging the background scrolls, as in Blockly.
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
            m_view.scrollBy({-io.MouseDelta.x, -io.MouseDelta.y});
        else
            m_panning = false;
    }

    if (m_press && !m_drag && ImGui::IsMouseDown(ImGuiMouseButton_Left))
    {
        const float dx = mouse.x - m_press->at.x, dy = mouse.y - m_press->at.y;
        if (dx * dx + dy * dy > kDragRadius * kDragRadius * scale() * scale())
        {
            const Press press = *m_press;
            m_press.reset();
            if (press.flyout)
            {
                // A block out of the toolbox or the trash: a new one where its copy is drawn.
                BlockFlyout& flyout = press.toolbox ? m_toolbox : m_flyout;
                Block* source = flyout.block(*press.flyout);
                const ImVec2 at = flyout.screenPosition(*press.flyout);
                const Point position{(at.x - view.origin.x) / view.scale, (at.y - view.origin.y) / view.scale};
                Json state = blocks::saveBlockState(*source, false, true, false);
                m_history.begin();
                Block& block = m_edits->create(state, position);
                // Blockly's flyouts close when a block leaves them.
                if (press.toolbox)
                {
                    m_search.clear();
                    openCategory({});
                }
                else
                    m_flyout.hide();
                startDrag(block, view, press.at, false);
            }
            else if (Block* block = m_workspace->blockById(press.blockId))
            {
                // A shadow drags its parent; a block that can't move doesn't move.
                while (block && block->isShadow())
                    block = block->parent();
                if (block && block->isMovable())
                {
                    m_history.begin();
                    startDrag(*block, view, press.at, io.KeyCtrl || io.KeyAlt);
                }
            }
        }
    }
    if (m_drag)
    {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
            updateDrag(view, mouse, canvas);
        else
            endDrag();
    }
    else if (m_press && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
    {
        const Press press = *m_press;
        m_press.reset();
        click(press);
    }
}

void BlockCanvas::click(const Press& press)
{
    if (press.flyout)
        return;
    Block* block = m_workspace->blockById(press.blockId);
    if (!block)
        return;
    if (const auto icon = hitIcon(*block, press.at))
    {
        if (*icon == blocks::IconBox::Kind::Warning)
        {
            const auto it = std::ranges::find(m_openWarnings, block->id());
            if (it == m_openWarnings.end())
                m_openWarnings.push_back(block->id());
            else
                m_openWarnings.erase(it);
        }
        else if (block->comment())
        {
            // The comment icon opens and closes its bubble.
            blocks::BlockComment comment = *block->comment();
            comment.pinned = !comment.pinned;
            m_edits->setComment(*block, comment);
        }
        return;
    }
    if (!press.field || block != press.field->block)
        return;
    // Plus and minus buttons change the block's shape.
    if (blocks::isShapeButton(*block, *press.field->input, *press.field->field))
    {
        m_edits->click(*block, *press.field->input, *press.field->field);
        return;
    }
    if (block->isEditable())
        editField(*block, *press.field->field, press.field->rect);
}

std::optional<ImVec2> BlockCanvas::iconScreen(std::string_view id, blocks::IconBox::Kind kind)
{
    Block* block = m_workspace ? m_workspace->blockById(id) : nullptr;
    if (!block)
        return std::nullopt;
    for (const blocks::IconBox& icon : m_layouts->layout(*block).icons)
        if (icon.kind == kind)
            return screenOf(id, {icon.position.x + icon.size / 2, icon.position.y + icon.size / 2});
    return std::nullopt;
}

std::optional<blocks::IconBox::Kind> BlockCanvas::hitIcon(Block& block, ImVec2 screen)
{
    for (const blocks::IconBox& icon : m_layouts->layout(block).icons)
    {
        const auto min = screenOf(block.id(), icon.position);
        const auto max = screenOf(block.id(), {icon.position.x + icon.size, icon.position.y + icon.size});
        if (min && max && ImRect(*min, *max).Contains(screen))
            return icon.kind;
    }
    return std::nullopt;
}

void BlockCanvas::afterChange()
{
    // The web app's autoShadowListener: inputs that became empty (new rows of "+", blocks
    // from the toolbox, a block taken out) get their default shadows, in the group of the edit.
    if (m_history.amend())
    {
        blocks::fillAllShadows(*m_workspace);
        m_history.end();
    }
    else
    {
        blocks::Workspace::Quiet quiet(*m_workspace);
        blocks::fillAllShadows(*m_workspace);
    }
    blocks::applyMoveRules(*m_workspace);
    blocks::updateWarnings(*m_workspace);
    m_rulesRevision = m_history.revision();
}

// ── Fields ───────────────────────────────────────────────────────────────────────────────────

void BlockCanvas::editField(Block& block, const blocks::Field& field, const ImRect& rect)
{
    using blocks::FieldKind;
    switch (field.kind())
    {
    case FieldKind::Text:
    case FieldKind::Number:
        m_textEdit = TextEdit{block.id(), field.name(), field.value(), true};
        break;
    case FieldKind::Checkbox:
        m_edits->setField(block, field.name(), field.value() == "TRUE" ? "FALSE" : "TRUE");
        break;
    case FieldKind::Dropdown:
    case FieldKind::Variable:
    case FieldKind::Pin:
    case FieldKind::RemoteName:
    case FieldKind::SceneRef:
    case FieldKind::HubName:
        m_menu = Menu{block.id(), field.name(), {rect.Min.x, rect.Max.y + px(2)}, rect.GetWidth(), true, rect.Min.y - px(2)};
        break;
    default:
        break;
    }
}

std::optional<std::pair<std::string, std::string>> BlockCanvas::nextField(const Block& block, std::string_view current) const
{
    // Fields in the order of the stack: this block's later ones, then the blocks after it.
    std::vector<Block*> order = descendants(*const_cast<Block&>(block).root());
    bool passed = false;
    for (Block* b : order)
    {
        if (b->isCollapsed() || !b->isEditable())
            continue;
        for (const auto& input : b->inputs())
            for (const auto& field : input->fields())
            {
                if (b == &block && field->name() == current)
                {
                    passed = true;
                    continue;
                }
                if (!passed || field->name().empty())
                    continue;
                if (field->kind() == blocks::FieldKind::Text || field->kind() == blocks::FieldKind::Number)
                    return std::pair{b->id(), field->name()};
            }
    }
    return std::nullopt;
}

void BlockCanvas::commitText()
{
    if (!m_textEdit)
        return;
    TextEdit edit = *m_textEdit;
    m_textEdit.reset();
    if (Block* block = m_workspace->blockById(edit.blockId))
        if (const blocks::Field* field = block->field(edit.field); field && field->value() != edit.buffer)
            m_edits->setField(*block, edit.field, edit.buffer);
}

void BlockCanvas::drawTextEdit(const BlockView& view)
{
    if (!m_textEdit)
        return;
    const auto rect = fieldRect(m_textEdit->blockId, m_textEdit->field);
    if (!rect)
    {
        m_textEdit.reset();
        return;
    }
    const float fontSize = std::round(static_cast<float>(m_layouts->constants().fontSize()) * view.scale);
    ImGui::PushFont(fonts().bold, std::max(fontSize, 6.0f));
    const float textWidth = ImGui::CalcTextSize(m_textEdit->buffer.c_str()).x;
    const float padding = static_cast<float>(m_layouts->constants().fieldBorderRectXPadding) * view.scale;
    const float width = std::max(rect->GetWidth(), textWidth + 2 * padding + px(8));
    ImGui::SetCursorScreenPos(rect->Min);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {padding, std::max(0.0f, (rect->GetHeight() - fontSize) / 2)});
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, static_cast<float>(m_layouts->constants().fieldBorderRectRadius) * view.scale);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(255, 255, 255, 255));
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0x57, 0x5E, 0x75, 0xFF));
    ImGui::SetNextItemWidth(width);
    if (m_textEdit->focus)
    {
        ImGui::SetKeyboardFocusHere();
        m_textEdit->focus = false;
    }
    char buffer[1024];
    std::snprintf(buffer, sizeof buffer, "%s", m_textEdit->buffer.c_str());
    // An ID per field: ImGui keeps the text of an active field by its ID (Tab goes to the next).
    const std::string id = "##edit." + m_textEdit->blockId + "." + m_textEdit->field;
    const bool enter = ImGui::InputText(id.c_str(), buffer, sizeof buffer, ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue);
    m_textEdit->buffer = buffer;
    m_nextOverlays.push_back({ImGui::GetItemRectMin(), ImGui::GetItemRectMax()});
    const bool escape = ImGui::IsItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape);
    const bool tab = ImGui::IsItemActive() && ImGui::IsKeyPressed(ImGuiKey_Tab);
    const bool left = ImGui::IsItemDeactivated();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);
    ImGui::PopFont();
    if (escape)
    {
        // Esc keeps the value the field had.
        m_textEdit.reset();
        return;
    }
    if (tab)
    {
        const std::string blockId = m_textEdit->blockId, field = m_textEdit->field;
        commitText();
        if (Block* block = m_workspace->blockById(blockId))
            if (const auto next = nextField(*block, field))
                if (Block* nextBlock = m_workspace->blockById(next->first))
                    m_textEdit = TextEdit{next->first, next->second, nextBlock->fieldValue(next->second), true};
        return;
    }
    if (enter || left)
        commitText();
}

void BlockCanvas::drawMenu()
{
    if (!m_menu)
    {
        m_menuOptions.clear();
        return;
    }
    Block* block = m_workspace->blockById(m_menu->blockId);
    const blocks::Field* field = block ? block->field(m_menu->field) : nullptr;
    if (!field)
    {
        m_menu.reset();
        return;
    }
    if (m_menu->open)
    {
        ImGui::OpenPopup("##fieldmenu");
        m_menu->open = false;
    }
    {
        // Below the field, or above it when there is no room below (as Blockly's dropdowns);
        // by the size of the last frame (the first one is not shown).
        const ImGuiViewport* viewport = ImGui::GetWindowViewport();
        const ImVec2 padding = ImGui::GetStyle().DisplaySafeAreaPadding;
        const ImRect work({viewport->WorkPos.x + padding.x, viewport->WorkPos.y + padding.y},
                          {viewport->WorkPos.x + viewport->WorkSize.x - padding.x, viewport->WorkPos.y + viewport->WorkSize.y - padding.y});
        const ImVec2 size = m_menu->size;
        ImVec2 pos = m_menu->at;
        if (pos.y + size.y > work.Max.y)
            pos.y = m_menu->top - size.y >= work.Min.y ? m_menu->top - size.y : std::max(work.Min.y, work.Max.y - size.y);
        pos.x = std::max(work.Min.x, std::min(pos.x, work.Max.x - size.x));
        ImGui::SetNextWindowPos(pos);
    }
    ImGui::SetNextWindowSizeConstraints({m_menu->width, 0}, {FLT_MAX, px(480)});
    if (!ImGui::BeginPopup("##fieldmenu"))
    {
        m_menu.reset();
        return;
    }
    m_menu->size = ImGui::GetWindowSize();
    m_menuOptions.clear();
    const auto option = [&](const std::string& label, const std::string& value) {
        const bool chosen = ImGui::Selectable((label + "##" + value).c_str(), field->value() == value);
        m_menuOptions.push_back({ImGui::GetItemRectMin(), ImGui::GetItemRectMax()});
        if (chosen)
        {
            const std::string blockId = m_menu->blockId, name = m_menu->field;
            m_menu.reset();
            ImGui::CloseCurrentPopup();
            if (Block* b = m_workspace->blockById(blockId))
                m_edits->setField(*b, name, value);
            return true;
        }
        return false;
    };
    const blocks::Library& library = m_workspace->library();
    using blocks::FieldKind;
    switch (field->kind())
    {
    case FieldKind::Dropdown:
        if (const auto it = block->definition()->options.find(field->name()); it != block->definition()->options.end())
            for (const auto& [label, value] : it->second)
                if (option(label.empty() ? value : label, value))
                    break;
        break;
    case FieldKind::Variable:
    {
        // Blockly's variable menu: the variables of the allowed types by name, then rename
        // and delete.
        std::vector<const blocks::Variable*> variables;
        const auto& types = field->spec()->variableTypes;
        for (const blocks::Variable* v : m_workspace->variables().all())
            if (!types || std::ranges::find(*types, v->type) != types->end())
                variables.push_back(v);
        // Blockly's compareByName(): ignoring case.
        const auto lower = [](std::string text) {
            std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return text;
        };
        std::ranges::stable_sort(variables, [&](const auto* x, const auto* y) { return lower(x->name) < lower(y->name); });
        bool chosen = false;
        for (const blocks::Variable* v : variables)
            if (!chosen && option(v->name, v->id))
                chosen = true;
        if (chosen)
            break;
        ImGui::Separator();
        const blocks::Variable* current = m_workspace->variables().byId(field->value());
        const auto entry = [&](const std::string& label) {
            const bool picked = ImGui::Selectable(label.c_str());
            m_menuOptions.push_back({ImGui::GetItemRectMin(), ImGui::GetItemRectMax()});
            return picked;
        };
        if (current && entry(library.message("RENAME_VARIABLE")))
        {
            m_prompt = VariablePrompt{current->id, current->name, {}, 0, true};
            m_menu.reset();
            ImGui::CloseCurrentPopup();
            break;
        }
        std::string remove = library.message("DELETE_VARIABLE");
        if (current)
            if (const auto at = remove.find("%1"); at != std::string::npos)
                remove.replace(at, 2, current->name);
        if (current && entry(remove))
        {
            askDeleteVariable(current->id);
            m_menu.reset();
            ImGui::CloseCurrentPopup();
        }
        break;
    }
    case FieldKind::Pin:
    {
        std::vector<std::pair<int, std::string>> pins;
        const bool adc = field->spec() && field->spec()->adc;
        if (m_workspace->providers().pins)
            pins = m_workspace->providers().pins(adc);
        if (pins.empty())
            for (int gpio = 0; gpio <= 48; ++gpio)
                if (!adc || (gpio >= 1 && gpio <= 20))
                    pins.emplace_back(gpio, std::string());
        for (const auto& [gpio, label] : pins)
            if (option("GPIO " + std::to_string(gpio) + (label.empty() ? "" : " · " + label), std::to_string(gpio)))
                break;
        break;
    }
    case FieldKind::HubName:
    {
        // The web app's FieldHubName: every hub, the project's hubs, and a name it doesn't have.
        std::vector<std::string> hubs;
        if (m_workspace->providers().hubNames)
            hubs = m_workspace->providers().hubNames();
        bool chosen = option(i18n::tr("blockFields.everyHub"), "");
        for (const std::string& hub : hubs)
            if (!chosen && option(hub, hub))
                chosen = true;
        if (!chosen && !field->value().empty() && std::ranges::find(hubs, field->value()) == hubs.end())
            option(i18n::tr("blockFields.hubNotInProject", {{"name", field->value()}}), field->value());
        break;
    }
    case FieldKind::SceneRef:
        if (m_workspace->providers().scenes && field->spec())
        {
            // src/blocks/defs/scene.ts FieldSceneRef.getOptions().
            const std::vector<std::string> choices = blocks::sceneRefChoices(*m_library, *field->spec(), m_workspace->providers().scenes());
            for (const std::string& c : choices)
                option(c, c);
            if (!field->value().empty() && std::ranges::find(choices, field->value()) == choices.end())
                option(i18n::tr("blockFields.notDefined", {{"name", field->value()}}), field->value());
            if (choices.empty() && field->value().empty())
                option(i18n::tr("blockFields.none"), "");
            break;
        }
        option(block->fieldText(*field), field->value());
        break;
    case FieldKind::RemoteName:
        if (m_workspace->providers().remotes && field->spec())
        {
            // src/blocks/defs/remote.ts FieldRemoteName.menuOptions().
            const std::vector<blocks::RemoteSymbol> symbols = blocks::remoteFieldSymbols(*field->spec(), m_workspace->providers().remotes());
            const bool listed = std::ranges::any_of(symbols, [&](const blocks::RemoteSymbol& s) { return s.name == field->value(); });
            const std::string current = field->value();
            bool chosen = false;
            for (const blocks::RemoteSymbol& s : symbols)
                if (!chosen)
                    chosen = option(s.name, s.name);
            if (chosen)
                break;
            if (!current.empty() && !listed)
                option(i18n::tr("blockFields.notDefined", {{"name", current}}), current);
            else if (symbols.empty())
                option(i18n::tr("blockFields.none"), "");
            break;
        }
        option(block->fieldText(*field), field->value());
        break;
    default:
        option(block->fieldText(*field), field->value());
        break;
    }
    if (m_menu)
        m_nextOverlays.push_back({ImGui::GetWindowPos(), {ImGui::GetWindowPos().x + ImGui::GetWindowSize().x, ImGui::GetWindowPos().y + ImGui::GetWindowSize().y}});
    ImGui::EndPopup();
}

void BlockCanvas::askDeleteVariable(const std::string& id)
{
    const blocks::Variable* variable = m_workspace->variables().byId(id);
    if (!variable)
        return;
    const std::size_t uses = m_edits->usesOf(id).size();
    if (const auto function = m_edits->parameterOf(id))
    {
        // Blockly's alert: a function's parameter stays.
        std::string text = m_library->message("CANNOT_DELETE_VARIABLE_PROCEDURE");
        if (const auto at = text.find("%1"); at != std::string::npos)
            text.replace(at, 2, variable->name);
        if (const auto at = text.find("%2"); at != std::string::npos)
            text.replace(at, 2, *function);
        m_prompt = VariablePrompt{id, variable->name, {}, 0, true};
        m_prompt->alert = std::move(text);
    }
    else if (uses > 1)
        m_prompt = VariablePrompt{id, variable->name, {}, uses, true};
    else
        m_edits->deleteVariable(id);
}

void BlockCanvas::drawVariablePrompt()
{
    if (!m_prompt)
        return;
    const blocks::Library& library = m_workspace->library();
    const auto fill = [](std::string text, const std::string& a, const std::string& b = {}) {
        if (const auto at = text.find("%1"); at != std::string::npos)
            text.replace(at, 2, a);
        if (const auto at = text.find("%2"); at != std::string::npos)
            text.replace(at, 2, b);
        return text;
    };
    if (m_prompt->open)
    {
        ImGui::OpenPopup("##variable");
        m_prompt->open = false;
    }
    if (!ImGui::BeginPopupModal("##variable", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar))
    {
        m_prompt.reset();
        return;
    }
    const blocks::Variable* variable = m_workspace->variables().byId(m_prompt->id);
    const std::string name = variable ? variable->name : std::string();
    bool done = false;
    if (m_prompt->create)
    {
        // A new variable (Blockly's createVariableButtonHandler) or NeoPixel strip
        // (src/blocks/dialogs.ts createStripVariable).
        const bool strip = !m_prompt->type.empty();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28);
        ImGui::TextUnformatted(m_prompt->title.c_str());
        if (!m_prompt->body.empty())
        {
            ImGui::PushStyleColor(ImGuiCol_Text, palette().dimText);
            ImGui::TextUnformatted(m_prompt->body.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::PopTextWrapPos();
        if (ImGui::IsWindowAppearing() || m_prompt->refocus)
            ImGui::SetKeyboardFocusHere();
        m_prompt->refocus = false;
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 20);
        const bool enter = ImGui::InputText("##name", &m_prompt->buffer, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (!m_prompt->error.empty())
            fieldError(m_prompt->error);
        if (enter || button(strip ? i18n::tr("desktop.blocks.create") : i18n::tr("common.ok"), {.kind = ButtonKind::Primary}))
        {
            const std::string wanted(base::trim(m_prompt->buffer));
            const blocks::Variable* used = nullptr;
            for (const blocks::Variable* v : m_workspace->variables().all())
                if (blocks::foldCase(v->name) == blocks::foldCase(wanted))
                    used = v;
            if (wanted.empty())
            {
                if (strip)
                    m_prompt->error = i18n::tr("desktop.blocks.enterName");
                else
                    done = true;
            }
            else if (used && strip)
                m_prompt->error = i18n::tr("toolbox.nameUsed", {{"name", wanted}});
            else if (used)
                m_prompt->error = used->type == m_prompt->type ? fill(library.message("VARIABLE_ALREADY_EXISTS"), used->name)
                                                               : fill(library.message("VARIABLE_ALREADY_EXISTS_FOR_ANOTHER_TYPE"), used->name, used->type);
            else
            {
                m_edits->createVariable(wanted, m_prompt->type);
                if (strip)
                    m_preferredStrip = wanted;
                done = true;
            }
            m_prompt->refocus = !done;
        }
    }
    else if (!m_prompt->alert.empty())
    {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28);
        ImGui::TextUnformatted(m_prompt->alert.c_str());
        ImGui::PopTextWrapPos();
        if (button(i18n::tr("common.ok"), {.kind = ButtonKind::Primary}) || ImGui::IsKeyPressed(ImGuiKey_Enter) ||
            ImGui::IsKeyPressed(ImGuiKey_KeypadEnter) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            done = true;
    }
    else if (m_prompt->deleteUses > 0)
    {
        ImGui::TextUnformatted(fill(library.message("DELETE_VARIABLE_CONFIRMATION"), std::to_string(m_prompt->deleteUses), name).c_str());
        // Enter confirms, as in the browser's confirm() Blockly uses.
        if (button(i18n::tr("common.delete"), {.kind = ButtonKind::Danger}) || ImGui::IsKeyPressed(ImGuiKey_Enter) ||
            ImGui::IsKeyPressed(ImGuiKey_KeypadEnter))
        {
            m_edits->deleteVariable(m_prompt->id);
            done = true;
        }
    }
    else
    {
        ImGui::TextUnformatted(fill(library.message("RENAME_VARIABLE_TITLE"), name).c_str());
        // Enter leaves the text field: back into it after a refused name.
        if (ImGui::IsWindowAppearing() || m_prompt->refocus)
            ImGui::SetKeyboardFocusHere();
        m_prompt->refocus = false;
        char buffer[256];
        std::snprintf(buffer, sizeof buffer, "%s", m_prompt->buffer.c_str());
        const bool enter = ImGui::InputText("##name", buffer, sizeof buffer, ImGuiInputTextFlags_EnterReturnsTrue);
        m_prompt->buffer = buffer;
        if (!m_prompt->error.empty())
            fieldError(m_prompt->error);
        if (enter || button(i18n::tr("common.ok"), {.kind = ButtonKind::Primary}))
        {
            const std::string wanted(base::trim(m_prompt->buffer));
            if (wanted.empty() || wanted == name)
                done = true;
            else if (m_edits->renameVariable(m_prompt->id, wanted))
                done = true;
            else
            {
                m_prompt->error = fill(library.message("VARIABLE_ALREADY_EXISTS"), wanted);
                m_prompt->refocus = true;
            }
        }
    }
    if (m_prompt->alert.empty())
    {
        ImGui::SameLine();
        if (button(i18n::tr("common.cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            done = true;
    }
    if (done)
    {
        m_prompt.reset();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

// ── Comments and warnings ────────────────────────────────────────────────────────────────────

namespace
{

/// Blockly's bubble tail: a wedge from the icon's edge to the bubble's middle, drawn under it.
void drawTail(ImVec2 anchor, const ImRect& bubble, ImU32 colour, float scale)
{
    const ImVec2 centre = bubble.GetCenter();
    const float dx = centre.x - anchor.x, dy = centre.y - anchor.y;
    const float length = std::sqrt(dx * dx + dy * dy);
    if (length < 1)
        return;
    // Bubble.ANCHOR_RADIUS is 8; the base is a quarter of the bubble's smaller side.
    const float start = std::min(8 * scale, length);
    const float half = std::min(bubble.GetWidth(), bubble.GetHeight()) / 4;
    const ImVec2 tip{anchor.x + dx / length * start, anchor.y + dy / length * start};
    const ImVec2 normal{-dy / length * half, dx / length * half};
    ImGui::GetWindowDrawList()->AddTriangleFilled(tip, {centre.x + normal.x, centre.y + normal.y}, {centre.x - normal.x, centre.y - normal.y},
                                                  colour);
}

/// A box with a bar to drag it by and a corner to resize it; the text inside can be edited.
/// Returns true when the text changed (after editing).
bool commentBox(const char* id, ImRect rect, ImU32 border, ImU32 fill, std::string& text, bool editable, bool& dragBar, bool& resize,
                const char* closeIcon, bool& closed, std::vector<ImRect>& overlays)
{
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const float bar = px(16);
    draw.AddRectFilled(rect.Min, rect.Max, fill, px(4));
    draw.AddRectFilled(rect.Min, {rect.Max.x, rect.Min.y + bar}, border, px(4), ImDrawFlags_RoundCornersTop);
    draw.AddRect(rect.Min, rect.Max, border, px(4), px(1.5f));
    overlays.push_back(rect);
    ImGui::PushID(id);
    ImGui::SetCursorScreenPos(rect.Min);
    ImGui::InvisibleButton("bar", {std::max(1.0f, rect.GetWidth() - bar), bar});
    dragBar = ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1);
    closed = false;
    if (closeIcon)
    {
        ImGui::SetCursorScreenPos({rect.Max.x - bar, rect.Min.y});
        if (ImGui::InvisibleButton("close", {bar, bar}))
            closed = true;
        const ImVec2 size = fonts().regular->CalcTextSizeA(bar * 0.8f, FLT_MAX, 0, closeIcon);
        draw.AddText(fonts().regular, bar * 0.8f, {rect.Max.x - bar + (bar - size.x) / 2, rect.Min.y + (bar - size.y) / 2}, IM_COL32_WHITE, closeIcon);
    }
    ImGui::SetCursorScreenPos({rect.Min.x + px(4), rect.Min.y + bar + px(2)});
    ImGui::PushStyleColor(ImGuiCol_FrameBg, 0);
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0x33, 0x33, 0x33, 0xFF));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
    char buffer[4096];
    std::snprintf(buffer, sizeof buffer, "%s", text.c_str());
    ImGui::InputTextMultiline("##text", buffer, sizeof buffer, {rect.GetWidth() - px(8), rect.GetHeight() - bar - px(10)},
                              editable ? 0 : ImGuiInputTextFlags_ReadOnly);
    const bool changed = ImGui::IsItemDeactivatedAfterEdit();
    text = buffer;
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
    const float corner = px(10);
    ImGui::SetCursorScreenPos({rect.Max.x - corner, rect.Max.y - corner});
    ImGui::InvisibleButton("resize", {corner, corner});
    resize = ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1);
    if (ImGui::IsItemHovered() || ImGui::IsItemActive())
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE);
    draw.AddTriangleFilled({rect.Max.x - corner, rect.Max.y - px(2)}, {rect.Max.x - px(2), rect.Max.y - corner}, {rect.Max.x - px(2), rect.Max.y - px(2)}, border);
    ImGui::PopID();
    return changed;
}

} // namespace

Point BlockCanvas::commentAnchor(Block& block) const
{
    Point anchor{0, 0};
    for (const blocks::IconBox& icon : m_layouts->layout(block).icons)
        if (icon.kind == blocks::IconBox::Kind::Comment)
            anchor = {icon.position.x + icon.size / 2, icon.position.y + icon.size / 2};
    const Point at = m_painter.positions().at(&block);
    return {at.x + anchor.x, at.y + anchor.y};
}

Point BlockCanvas::bubblePlace(Block& block, Point anchor, Point size, const BlockView& view, const ImRect& canvas)
{
    // Blockly's Bubble.positionByRect(): above the block, left of it, right of it or below it,
    // whichever shows most of the bubble; the first one when they tie.
    const Point owner = m_layouts->stackSize(block);
    const double left = (canvas.Min.x - view.origin.x) / view.scale, top = (canvas.Min.y - view.origin.y) / view.scale;
    const double width = canvas.GetWidth() / view.scale, height = canvas.GetHeight() / view.scale;
    const double scrollbar = ImGui::GetStyle().ScrollbarSize / view.scale;
    const auto optimal = [&](double extent, double viewStart, double viewExtent, double anchorAt) {
        double offset = -extent / 4;
        if (extent > viewExtent)
            return offset;
        const double viewEnd = viewStart + viewExtent - scrollbar;
        if (anchorAt + offset < viewStart)
            offset = viewStart - anchorAt;
        else if (anchorAt + offset + extent > viewEnd)
            offset = viewEnd - anchorAt - extent;
        return offset;
    };
    const double bestLeft = optimal(size.x, left, width, anchor.x);
    const double bestTop = optimal(size.y, top, height, anchor.y);
    const Point above{bestLeft, -size.y - m_layouts->constants().minBlockHeight};
    const Point before{-size.x - 30, bestTop};
    const Point after{owner.x, bestTop};
    const Point below{bestLeft, owner.y};
    const Point third = owner.x < owner.y ? after : below;
    const Point fourth = owner.x < owner.y ? below : after;
    const auto overlap = [&](Point place) {
        const double x = anchor.x + place.x, y = anchor.y + place.y;
        const double w = std::min(x + size.x, left + width) - std::max(x, left);
        const double h = std::min(y + size.y, top + height) - std::max(y, top);
        return std::clamp(w * h / (size.x * size.y), 0.0, 1.0);
    };
    Point best = above;
    double most = overlap(above);
    for (const Point& place : {before, third, fourth})
        if (const double o = overlap(place); o > most)
        {
            most = o;
            best = place;
        }
    return best;
}

void BlockCanvas::drawBubbles(const BlockView& view, const ImRect& canvas)
{
    const ImGuiIO& io = ImGui::GetIO();
    // Blockly moves a comment's place along with its block (CommentIcon.onLocationChange());
    // not an undoable change of its own.
    std::unordered_map<std::string, Point> anchors;
    std::vector<Block*> withComments;
    for (const auto& [constBlock, at] : m_painter.positions())
    {
        Block* block = const_cast<Block*>(constBlock);
        if (!block->comment() || block->isInsertionMarker())
            continue;
        const Point anchor = commentAnchor(*block);
        anchors[block->id()] = anchor;
        if (const auto it = m_commentAnchors.find(block->id()); it != m_commentAnchors.end() && block->comment()->position &&
                                                                 (it->second.x != anchor.x || it->second.y != anchor.y))
        {
            blocks::BlockComment moved = *block->comment();
            moved.position = Point{moved.position->x + anchor.x - it->second.x, moved.position->y + anchor.y - it->second.y};
            blocks::Workspace::Quiet quiet(*m_workspace);
            block->setComment(moved);
        }
        if (block->comment()->pinned)
            withComments.push_back(block);
    }
    m_commentAnchors = std::move(anchors);
    std::ranges::sort(withComments, [](const Block* a, const Block* b) { return a->id() < b->id(); });
    // A bubble placed by itself is placed when it opens, and again when it opens next time.
    std::erase_if(m_bubbleOffsets, [&](const auto& entry) {
        if (entry.first.starts_with(kWarningKey))
            return !isWarningOpen(std::string_view(entry.first).substr(kWarningKey.size()));
        return std::ranges::none_of(withComments, [&](const Block* b) { return b->id() == entry.first && !b->comment()->position; });
    });
    for (Block* block : withComments)
    {
        blocks::BlockComment comment = *block->comment();
        const Point iconAt = m_commentAnchors.at(block->id());
        Point at;
        if (comment.position)
            at = *comment.position;
        else
        {
            auto it = m_bubbleOffsets.find(block->id());
            if (it == m_bubbleOffsets.end())
                it = m_bubbleOffsets.emplace(block->id(), bubblePlace(*block, iconAt, {comment.width, comment.height}, view, canvas)).first;
            at = {iconAt.x + it->second.x, iconAt.y + it->second.y};
        }
        const ImVec2 min = view.toScreen(at);
        const ImRect rect(min, {min.x + static_cast<float>(comment.width) * view.scale, min.y + static_cast<float>(comment.height) * view.scale});
        m_bubbleRects[block->id()] = rect;
        const blocks::BlockStyle& style = m_workspace->library().theme().style(block->styleName());
        const ImU32 border = IM_COL32(style.primary.r, style.primary.g, style.primary.b, 255);
        drawTail(view.toScreen(iconAt), rect, border, view.scale);
        std::string text = comment.text;
        bool bar = false, resize = false, closed = false;
        const bool changed = commentBox(("c" + block->id()).c_str(), rect, border, IM_COL32(255, 255, 255, 250), text, block->isEditable(), bar, resize,
                                        icons::kX, closed, m_nextOverlays);
        if (changed)
        {
            comment.text = text;
            m_edits->setComment(*block, comment);
        }
        if (closed)
        {
            comment.pinned = false;
            m_edits->setComment(*block, comment);
        }
        if ((bar || resize) && !m_bubbleDrag)
            m_bubbleDrag = BubbleDrag{block->id(), false, resize, at, {comment.width, comment.height}, io.MousePos, comment.position};
        if (m_bubbleDrag && !m_bubbleDrag->workspaceComment && m_bubbleDrag->id == block->id())
        {
            const Point delta{(io.MousePos.x - m_bubbleDrag->mouse.x) / view.scale, (io.MousePos.y - m_bubbleDrag->mouse.y) / view.scale};
            blocks::BlockComment moved = comment;
            if (m_bubbleDrag->resize)
            {
                moved.width = std::max(kMinBubbleWidth, m_bubbleDrag->size.x + delta.x);
                moved.height = std::max(kMinBubbleHeight, m_bubbleDrag->size.y + delta.y);
                moved.position = at;
            }
            else
                moved.position = Point{m_bubbleDrag->start.x + delta.x, m_bubbleDrag->start.y + delta.y};
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
                // Shown while dragging, one undoable step at the end.
                blocks::Workspace::Quiet quiet(*m_workspace);
                block->setComment(moved);
            }
            else
            {
                blocks::BlockComment start = *block->comment();
                start.position = m_bubbleDrag->original;
                start.width = m_bubbleDrag->size.x;
                start.height = m_bubbleDrag->size.y;
                {
                    blocks::Workspace::Quiet quiet(*m_workspace);
                    block->setComment(start);
                }
                m_edits->setComment(*block, moved);
                m_bubbleDrag.reset();
            }
        }
    }
    // Warnings, read only: Blockly's TextBubble, in the block's colour.
    for (const std::string& id : m_openWarnings)
    {
        Block* block = m_workspace->blockById(id);
        if (!block || block->warning().empty() || !m_painter.positions().contains(block))
            continue;
        Point anchor{0, 0};
        for (const blocks::IconBox& icon : m_layouts->layout(*block).icons)
            if (icon.kind == blocks::IconBox::Kind::Warning)
                anchor = {icon.position.x + icon.size / 2, icon.position.y + icon.size / 2};
        const Point blockAt = m_painter.positions().at(block);
        anchor = {blockAt.x + anchor.x, blockAt.y + anchor.y};
        // Text at the size of the blocks' text, with Bubble.BORDER_WIDTH around it.
        const float fontSize = static_cast<float>(m_layouts->constants().fontSize()) * view.scale;
        if (fontSize < 4)
            continue;
        const ImVec2 textSize = fonts().regular->CalcTextSizeA(fontSize, FLT_MAX, 0, block->warning().c_str());
        constexpr double kBorder = 6;
        const Point size{textSize.x / view.scale + 2 * kBorder, textSize.y / view.scale + 2 * kBorder};
        const std::string key = std::string(kWarningKey) + id;
        auto it = m_bubbleOffsets.find(key);
        if (it == m_bubbleOffsets.end())
            it = m_bubbleOffsets.emplace(key, bubblePlace(*block, anchor, size, view, canvas)).first;
        const ImVec2 min = view.toScreen({anchor.x + it->second.x, anchor.y + it->second.y});
        const ImRect rect(min, {min.x + static_cast<float>(size.x) * view.scale, min.y + static_cast<float>(size.y) * view.scale});
        const blocks::BlockStyle& style = m_workspace->library().theme().style(block->styleName());
        const ImU32 colour = IM_COL32(style.primary.r, style.primary.g, style.primary.b, 255);
        drawTail(view.toScreen(anchor), rect, colour, view.scale);
        ImDrawList& draw = *ImGui::GetWindowDrawList();
        draw.AddRectFilled(rect.Min, rect.Max, colour, static_cast<float>(kBorder) * view.scale);
        // Zelos' .blocklyBubbleText.
        const float border = static_cast<float>(kBorder) * view.scale;
        draw.AddText(fonts().regular, fontSize, {rect.Min.x + border, rect.Min.y + border}, IM_COL32(0x57, 0x5E, 0x75, 0xFF), block->warning().c_str());
        m_bubbleRects[key] = rect;
        m_nextOverlays.push_back(rect);
    }
}

void BlockCanvas::drawWorkspaceComments(const BlockView& view)
{
    const ImGuiIO& io = ImGui::GetIO();
    // A copy: edits change the list.
    const std::vector<blocks::WorkspaceComment> comments = m_workspace->comments();
    for (const blocks::WorkspaceComment& original : comments)
    {
        blocks::WorkspaceComment comment = original;
        if (m_bubbleDrag && m_bubbleDrag->workspaceComment && m_bubbleDrag->id == comment.id)
        {
            const Point delta{(io.MousePos.x - m_bubbleDrag->mouse.x) / view.scale, (io.MousePos.y - m_bubbleDrag->mouse.y) / view.scale};
            if (m_bubbleDrag->resize)
            {
                comment.width = std::max(80.0, m_bubbleDrag->size.x + delta.x);
                comment.height = std::max(40.0, m_bubbleDrag->size.y + delta.y);
            }
            else
                comment.position = {m_bubbleDrag->start.x + delta.x, m_bubbleDrag->start.y + delta.y};
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
                m_edits->changeWorkspaceComment(comment);
                m_bubbleDrag.reset();
            }
        }
        const ImVec2 min = view.toScreen(comment.position);
        const float height = comment.collapsed ? px(16) : static_cast<float>(comment.height) * view.scale;
        const ImRect rect(min, {min.x + static_cast<float>(comment.width) * view.scale, min.y + height});
        m_bubbleRects[comment.id] = rect;
        std::string text = comment.text;
        bool bar = false, resize = false, closed = false;
        // Blockly's workspace comments: a yellow note.
        const bool changed = commentBox(("w" + comment.id).c_str(), rect, IM_COL32(0xD8, 0xB9, 0x5C, 0xFF), IM_COL32(0xFF, 0xF7, 0xC2, 0xFF), text,
                                        comment.editable, bar, resize, comment.deletable ? icons::kTrash2 : nullptr, closed, m_nextOverlays);
        if (changed)
        {
            comment.text = text;
            m_edits->changeWorkspaceComment(comment);
        }
        if (closed)
        {
            m_edits->removeWorkspaceComment(comment.id);
            continue;
        }
        if ((bar && comment.movable) || resize)
            if (!m_bubbleDrag)
                m_bubbleDrag = BubbleDrag{comment.id, true, resize, original.position, {original.width, original.height}, io.MousePos, original.position};
    }
}

void BlockCanvas::drawOverlays(const BlockView& view, const ImRect& canvas)
{
    m_nextOverlays.clear();
    m_bubbleRects.clear();
    if (!m_drag)
    {
        drawWorkspaceComments(view);
        drawBubbles(view, canvas);
    }
    if (!m_toolbox.isOpen())
        drawBoardChip(canvas);
    else
        m_boardChipRect = {};
    drawTextEdit(view);
    drawMenu();
    drawVariablePrompt();
    drawContextMenu();
    drawBlockList(blockAreaColours(m_library->theme(), m_darkArea));
    drawConfirm();
    m_overlays = m_nextOverlays;
}

void BlockCanvas::startDrag(Block& block, const BlockView& view, ImVec2 mouse, bool heal)
{
    const Point at = m_painter.positions().contains(&block) ? m_painter.positions().at(&block) : block.position();
    // Blockly's shouldDisconnect(): off its parent, or with Ctrl also off the blocks below.
    if (block.parent() || (heal && block.nextBlock()))
        m_edits->unplug(block, heal);
    block.setPosition(at);
    Drag drag;
    drag.block = &block;
    drag.start = at;
    const Point pointer{(mouse.x - view.origin.x) / view.scale, (mouse.y - view.origin.y) / view.scale};
    drag.grab = {pointer.x - at.x, pointer.y - at.y};
    drag.position = at;
    m_drag = drag;
    m_selected = block.id();
    m_slot.clear();
}

void BlockCanvas::updateDrag(const BlockView& view, ImVec2 mouse, const ImRect& canvas)
{
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    // Near the edge the canvas scrolls along.
    ImVec2 scroll{0, 0};
    const float edge = px(kEdgeScroll), speed = px(12);
    const bool overToolbox = m_toolboxRect.Contains(mouse) || (m_toolbox.isOpen() && m_toolbox.rect().Contains(mouse));
    if (!overToolbox)
    {
        if (mouse.x < canvas.Min.x + edge)
            scroll.x = -speed;
        else if (mouse.x > canvas.Max.x - edge)
            scroll.x = speed;
        if (mouse.y < canvas.Min.y + edge)
            scroll.y = -speed;
        else if (mouse.y > canvas.Max.y - edge)
            scroll.y = speed;
    }
    if (scroll.x != 0 || scroll.y != 0)
        m_view.scrollBy(scroll);

    const Point pointer{(mouse.x - view.origin.x) / view.scale, (mouse.y - view.origin.y) / view.scale};
    m_drag->position = {pointer.x - m_drag->grab.x, pointer.y - m_drag->grab.y};
    // Blockly's delete areas: the trash can, the toolbox and the flyouts.
    m_drag->overTrash = trashRect(canvas).Contains(mouse) || (m_flyout.isOpen() && m_flyout.rect().Contains(mouse)) || overToolbox;
    if (m_drag->overTrash || !m_drag->block->isDeletable())
        m_drag->overTrash = m_drag->overTrash && m_drag->block->isDeletable();
    std::optional<Candidate> candidate = m_drag->overTrash ? std::nullopt : findCandidate();
    const bool same = candidate && m_drag->candidate && candidate->local == m_drag->candidate->local &&
                      candidate->neighbour == m_drag->candidate->neighbour;
    if (!same)
    {
        removeMarker();
        m_drag->candidate = candidate;
        if (candidate)
            placeMarker(*candidate);
    }
}

void BlockCanvas::cancelDrag()
{
    if (!m_drag)
        return;
    removeMarker();
    m_drag.reset();
    const std::uint64_t before = m_history.revision();
    m_history.end();
    // Back where it came from, if it moved at all.
    if (m_history.revision() != before)
        m_edits->undo();
}

void BlockCanvas::endDrag()
{
    Drag drag = *m_drag;
    m_drag.reset();
    removeMarker();
    Block& block = *drag.block;
    if (drag.overTrash)
    {
        addToTrash(block);
        // The whole dragged stack goes.
        m_edits->remove(block, false);
        m_selected.clear();
        m_history.end();
        return;
    }
    m_edits->moveTo(block, drag.position);
    if (drag.candidate)
    {
        Connection& local = *drag.candidate->local;
        Connection& neighbour = *drag.candidate->neighbour;
        if (&local.owner() == &block && (local.type() == ConnectionType::Output || local.type() == ConnectionType::Previous))
            m_edits->connect(block, neighbour);
        else
            m_edits->connect(neighbour.owner(), local);
    }
    bumpNeighbours(*block.root());
    m_history.end();
}

// ── Connections ──────────────────────────────────────────────────────────────────────────────

std::optional<Point> BlockCanvas::connectionPosition(const Connection& connection, Point offset)
{
    const auto& positions = m_painter.positions();
    const auto at = positions.find(&connection.owner());
    if (at == positions.end())
        return std::nullopt;
    const blocks::ConnectionPoint* point = m_layouts->layout(connection.owner()).find(&connection);
    if (!point)
        return std::nullopt;
    return Point{at->second.x + point->offset.x + offset.x, at->second.y + point->offset.y + offset.y};
}

bool BlockCanvas::dragChecks(const Connection& a, const Connection& b) const
{
    // Blockly's ConnectionChecker.doDragChecks(), `a` on the dragged block.
    const Block* target = b.target();
    if (b.owner().isInsertionMarker())
        return false;
    switch (b.type())
    {
    case ConnectionType::Previous:
        if (a.target() && !a.target()->isInsertionMarker())
            return false;
        if (!target)
            return true;
        return target->isInsertionMarker() && !target->parent();
    case ConnectionType::Output:
        if ((b.target() && !b.target()->isInsertionMarker()) || (a.target() && !a.target()->isInsertionMarker()))
            return false;
        return true;
    case ConnectionType::Value:
        return !(target && !target->isMovable() && !target->isShadow());
    case ConnectionType::Next:
    case ConnectionType::Statement:
        if (target && !a.owner().next() && !target->isShadow() && target->next() && !target->isInsertionMarker())
            return false;
        return !(target && !target->isMovable() && !target->isShadow() && !target->isInsertionMarker());
    }
    return false;
}

std::optional<BlockCanvas::Candidate> BlockCanvas::findCandidate()
{
    Block& root = *m_drag->block;
    const Point offset{m_drag->position.x - m_drag->start.x, m_drag->position.y - m_drag->start.y};
    // Connections of the dragged block, and the end of its stack.
    std::vector<Connection*> locals = connectionsOf(root);
    if (Connection* last = blocks::lastConnectionInStack(root); last && last != root.next())
        locals.push_back(last);
    std::vector<Block*> dragged = descendants(root);
    const auto isDragged = [&](const Block& b) { return std::ranges::find(dragged, &b) != dragged.end(); };
    const Block* marker = m_marker ? m_workspace->blockById(m_marker->id) : nullptr;

    std::vector<std::pair<Connection*, Point>> neighbours;
    for (const auto& [block, position] : m_painter.positions())
    {
        Block* b = const_cast<Block*>(block);
        if (isDragged(*b) || b == marker || b->isShadow())
            continue;
        if (b->isCollapsed() && b->parent())
            continue;
        for (Connection* c : connectionsOf(*b))
            if (auto p = connectionPosition(*c))
                neighbours.emplace_back(c, *p);
    }

    const double radius = m_drag->candidate ? kConnectingSnapRadius : kSnapRadius;
    std::optional<Candidate> best;
    for (Connection* local : locals)
    {
        const auto at = connectionPosition(*local, offset);
        if (!at)
            continue;
        for (const auto& [neighbour, position] : neighbours)
        {
            const double d = distance(*at, position);
            if (d > (best ? best->distance : radius))
                continue;
            if (!blocks::canConnect(*local, *neighbour) || !dragChecks(*local, *neighbour))
                continue;
            best = Candidate{local, neighbour, d};
        }
    }
    // Blockly keeps the current candidate unless the new one is clearly closer.
    if (best && m_drag->candidate)
    {
        const Candidate& current = *m_drag->candidate;
        const auto a = connectionPosition(*current.local, offset);
        const auto b = connectionPosition(*current.neighbour);
        if (a && b && blocks::canConnect(*current.local, *current.neighbour) &&
            best->distance > distance(*a, *b) - kCurrentConnectionPreference && distance(*a, *b) <= radius)
            return current;
    }
    return best;
}

void BlockCanvas::placeMarker(const Candidate& candidate)
{
    Block& root = *m_drag->block;
    Connection& local = *candidate.local;
    Connection& neighbour = *candidate.neighbour;
    const bool plugsIn = &local.owner() == &root && (local.type() == ConnectionType::Output || local.type() == ConnectionType::Previous);
    // Blockly fades a value block in the way instead when it could not go into the new one.
    if (plugsIn && neighbour.target() && !neighbour.target()->isShadow() && !neighbour.target()->isInsertionMarker())
    {
        Block* orphan = neighbour.target();
        bool fits = false;
        if (local.type() == ConnectionType::Output)
        {
            for (const auto& input : root.inputs())
                fits = fits || (input->connection() && orphan->output() && blocks::canConnect(*input->connection(), *orphan->output()));
        }
        else if (Connection* last = blocks::lastConnectionInStack(root))
            fits = orphan->previous() && blocks::canConnect(*last, *orphan->previous());
        if (!fits)
        {
            m_replaced = orphan;
            return;
        }
    }

    blocks::Workspace::Quiet quiet(*m_workspace);
    Block& marker = m_workspace->newBlock(root.type());
    marker.setInsertionMarker(true);
    if (const Json extra = blocks::extraStateOf(root); !extra.is_null())
        blocks::applyExtraState(marker, extra);
    Marker info;
    info.id = marker.id();
    if (plugsIn)
    {
        Connection* own = local.type() == ConnectionType::Output ? marker.output() : marker.previous();
        if (own)
        {
            info.neighbour = &neighbour;
            Block* old = neighbour.target();
            info.orphan = old && !old->isShadow() ? old : nullptr;
            if (info.orphan)
                m_workspace->disconnect(*info.orphan);
            m_workspace->connect(neighbour, marker);
            if (info.orphan)
            {
                // Where the real drop would put it: into the marker.
                Connection* home = nullptr;
                if (local.type() == ConnectionType::Output)
                {
                    for (const auto& input : marker.inputs())
                        if (input->connection() && info.orphan->output() && blocks::canConnect(*input->connection(), *info.orphan->output()))
                            home = home ? home : input->connection();
                }
                else
                    home = marker.next();
                if (home)
                    m_workspace->connect(*home, *info.orphan);
            }
        }
    }
    else
    {
        // A loose block or stack plugs into the dragged block: the marker goes on top of it.
        Connection* own = nullptr;
        if (local.type() == ConnectionType::Next)
            own = marker.next();
        else
            for (const auto& input : root.inputs())
                if (input->connection() == &local)
                    if (blocks::Input* same = marker.input(input->name()))
                        own = same->connection();
        Block& lower = neighbour.owner();
        if (own)
        {
            info.lower = &lower;
            info.lowerPosition = lower.position();
            const Point lowerAt = m_painter.positions().contains(&lower) ? m_painter.positions().at(&lower) : lower.position();
            m_workspace->connect(*own, lower);
            // The marker goes where the loose block stays.
            const blocks::BlockLayout& layout = m_layouts->layout(marker);
            const blocks::ConnectionPoint* from = layout.find(own);
            const blocks::ConnectionPoint* to = m_layouts->layout(lower).find(&neighbour);
            if (from && to)
                marker.setPosition({lowerAt.x + to->offset.x - from->offset.x, lowerAt.y + to->offset.y - from->offset.y});
        }
    }
    m_marker = info;
}

void BlockCanvas::removeMarker()
{
    m_replaced = nullptr;
    if (!m_marker)
        return;
    Marker info = *m_marker;
    m_marker.reset();
    blocks::Workspace::Quiet quiet(*m_workspace);
    Block* marker = m_workspace->blockById(info.id);
    if (!marker)
        return;
    if (info.orphan)
    {
        if (info.orphan->parent())
            m_workspace->disconnect(*info.orphan);
    }
    if (info.lower)
    {
        if (info.lower->parent())
            m_workspace->disconnect(*info.lower);
        info.lower->setPosition(info.lowerPosition);
    }
    if (marker->parent())
        m_workspace->disconnect(*marker);
    if (info.orphan && info.neighbour)
        m_workspace->connect(*info.neighbour, *info.orphan);
    m_workspace->deleteBlock(*marker);
}

void BlockCanvas::bumpNeighbours(Block& root)
{
    // Positions after the drop.
    std::unordered_map<const Block*, Point> positions;
    for (Block* top : m_workspace->topBlocks())
        m_layouts->positions(*top, positions);
    const auto where = [&](const Connection& c) -> std::optional<Point> {
        const auto at = positions.find(&c.owner());
        const blocks::ConnectionPoint* point = m_layouts->layout(c.owner()).find(&c);
        if (at == positions.end() || !point)
            return std::nullopt;
        return Point{at->second.x + point->offset.x, at->second.y + point->offset.y};
    };
    static std::mt19937 random(7);
    for (Block* block : descendants(root))
    {
        for (Connection* connection : connectionsOf(*block))
        {
            const auto at = where(*connection);
            if (!at)
                continue;
            for (const auto& [other, position] : positions)
            {
                Block* otherBlock = const_cast<Block*>(other);
                if (otherBlock->root() == &root || otherBlock->isShadow())
                    continue;
                for (Connection* near : connectionsOf(*otherBlock))
                {
                    const auto p = where(*near);
                    if (!p || distance(*at, *p) > kSnapRadius)
                        continue;
                    // Only opposite kinds are neighbours (Blockly's connection databases).
                    const bool opposite = (connection->isParentSide() != near->isParentSide()) &&
                                          ((connection->type() == ConnectionType::Output) == (near->type() == ConnectionType::Value)) &&
                                          ((connection->type() == ConnectionType::Value) == (near->type() == ConnectionType::Output));
                    if (!opposite || (connection->target() && near->target()))
                        continue;
                    // The block below or inside moves away from the one above (bumpAwayFrom).
                    Connection& inferior = near->isParentSide() ? *connection : *near;
                    Connection& superior = near->isParentSide() ? *near : *connection;
                    Block* moving = inferior.owner().root();
                    if (!moving->isMovable() || moving == &root)
                        continue;
                    const auto from = where(superior), to = where(inferior);
                    if (!from || !to)
                        continue;
                    const double dx = from->x + kSnapRadius + random() % kBumpRandomness - to->x;
                    const double dy = from->y + kSnapRadius + random() % kBumpRandomness - to->y;
                    m_edits->moveTo(*moving, {moving->position().x + dx, moving->position().y + dy});
                    return; // Positions changed: one bump per drop is enough here.
                }
            }
        }
    }
}

// ── Toolbox ──────────────────────────────────────────────────────────────────────────────────

namespace
{

/// The web app's chips (blockly-theme.css): a column 78 px wide, chips of 58 × 46.
constexpr float kToolboxWidth = 78;
constexpr float kChipHeight = 46;
/// The open category's id for the search's results.
constexpr std::string_view kSearchCategory = "?";

} // namespace

bool BlockCanvas::Environment::sameAs(const Environment& other) const
{
    const auto boardKey = [](const std::optional<blocks::ToolboxBoard>& b) {
        return b ? std::tuple(true, b->label, b->features, b->hasPins) : std::tuple(false, std::string(), std::vector<std::string>(), false);
    };
    return boardKey(board) == boardKey(other.board) && pins == other.pins && analogPins == other.analogPins && hubNames == other.hubNames &&
           showAdvanced == other.showAdvanced && toolboxScale == other.toolboxScale && boardLabel == other.boardLabel && boardTag == other.boardTag &&
           boardTooltip == other.boardTooltip && boardKnown == other.boardKnown && scenes == other.scenes && remotes == other.remotes;
}

void BlockCanvas::setEnvironment(Environment environment)
{
    if (environment.sameAs(m_environment))
    {
        m_environment.chooseBoard = std::move(environment.chooseBoard);
        m_environment.createScene = std::move(environment.createScene);
        m_environment.createRemoteName = std::move(environment.createRemoteName);
        m_environment.helpPage = std::move(environment.helpPage);
        m_environment.showHelp = std::move(environment.showHelp);
        return;
    }
    m_environment = std::move(environment);
    applyEnvironment();
}

void BlockCanvas::applyEnvironment()
{
    if (!m_workspace)
        return;
    blocks::FieldProviders& providers = m_workspace->providers();
    providers.board = m_environment.board;
    if (m_environment.pins.empty())
        providers.pins = nullptr;
    else
        providers.pins = [pins = m_environment.pins, analog = m_environment.analogPins](bool adc) { return adc ? analog : pins; };
    providers.hubNames = [names = m_environment.hubNames] { return names; };
    providers.scenes = [scenes = m_environment.scenes] { return scenes; };
    providers.remotes = [remotes = m_environment.remotes] { return remotes; };
    // Field texts (pins, hub names) and warnings follow.
    m_layouts->clear();
    m_painter.clear();
    blocks::updateWarnings(*m_workspace);
    if (m_toolbox.isOpen())
        refreshToolbox();
}

blocks::FlyoutOptions BlockCanvas::flyoutOptions() const
{
    blocks::FlyoutOptions options;
    options.showAdvanced = m_environment.showAdvanced;
    options.board = m_environment.board ? &*m_environment.board : nullptr;
    options.preferredStrip = m_preferredStrip;
    return options;
}

std::optional<ImRect> BlockCanvas::chipRect(std::string_view category) const
{
    for (const auto& [id, rect] : m_chipRects)
        if (id == category)
            return rect;
    return std::nullopt;
}

void BlockCanvas::openCategory(std::string_view id)
{
    if (id != m_openCategory)
        m_toolbox.hide();
    m_openCategory = std::string(id);
    if (id != kSearchCategory)
        m_search.clear();
    if (m_openCategory.empty())
    {
        m_toolbox.hide();
        return;
    }
    refreshToolbox();
}

void BlockCanvas::refreshToolbox()
{
    if (!m_workspace || m_openCategory.empty())
        return;
    m_toolboxRevision = m_history.revision();
    const blocks::FlyoutOptions options = flyoutOptions();
    std::vector<blocks::FlyoutItem> items;
    if (m_openCategory == kSearchCategory)
    {
        // Also in English, whatever the app's language is.
        if (!m_english && m_library->language() != "en")
            m_english = blockLibrary(nullptr, "en");
        items = blocks::searchBlocks(m_search, *m_workspace, options, m_english);
        if (items.empty())
        {
            blocks::FlyoutItem none;
            none.kind = blocks::FlyoutItem::Kind::Label;
            none.text = i18n::tr("desktop.blocks.noMatches");
            items.push_back(std::move(none));
        }
    }
    else
    {
        const blocks::ToolboxCategory* category = nullptr;
        for (const blocks::ToolboxCategory* c : blocks::visibleCategories(*m_library, options.showAdvanced, options.board))
            if (!c->separator && c->id == m_openCategory)
                category = c;
        if (!category)
        {
            // Gone with the board or the setting.
            m_openCategory.clear();
            m_toolbox.hide();
            return;
        }
        items = blocks::flyoutContents(*category, *m_workspace, options);
    }
    m_toolbox.show(m_library, m_text, std::move(items), m_workspace.get());
}

void BlockCanvas::toolboxButton(const blocks::FlyoutItem& item)
{
    if (item.action == blocks::kCreateVariable)
    {
        m_prompt = VariablePrompt{};
        m_prompt->create = true;
        m_prompt->title = m_library->message("NEW_VARIABLE_TITLE");
    }
    else if (item.action == blocks::kCreateScene)
    {
        if (m_environment.createScene)
            m_environment.createScene();
    }
    else if (item.action == blocks::kCreateRemoteName)
    {
        if (m_environment.createRemoteName)
            m_environment.createRemoteName();
    }
    else if (item.action == blocks::kCreateStrip)
    {
        // src/blocks/dialogs.ts createStripVariable(): "strip", else "strip2", …
        const auto taken = [&](const std::string& name) {
            return std::ranges::any_of(m_workspace->variables().all(),
                                       [&](const blocks::Variable* v) { return blocks::foldCase(v->name) == blocks::foldCase(name); });
        };
        std::string initial = "strip";
        for (int i = 2; taken(initial); ++i)
            initial = "strip" + std::to_string(i);
        m_prompt = VariablePrompt{};
        m_prompt->create = true;
        m_prompt->type = std::string(blocks::kStripType);
        m_prompt->buffer = initial;
        m_prompt->title = i18n::tr("toolbox.newStripTitle");
        m_prompt->body = i18n::tr("toolbox.newStripBody");
    }
}

void BlockCanvas::drawToolbox(const BlockAreaColours& colours, float height)
{
    const float width = px(kToolboxWidth);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, colours.toolboxBackground);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(6), px(8)});
    ImGui::BeginChild("toolbox", {width, height}, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGuiWindow& window = *ImGui::GetCurrentWindow();
    m_toolboxRect = window.Rect();
    ImDrawList* draw = window.DrawList;
    draw->AddLine({m_toolboxRect.Max.x - 1, m_toolboxRect.Min.y}, {m_toolboxRect.Max.x - 1, m_toolboxRect.Max.y}, colours.toolboxBorder);

    // The search over all blocks: typing shows the matches in the flyout, Escape clears it.
    const float iconSpace = px(18);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {iconSpace, ImGui::GetStyle().FramePadding.y});
    ImGui::SetNextItemWidth(-1);
    const bool focusSearch = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput &&
                             ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_F, ImGuiInputFlags_RouteGlobal);
    if (focusSearch)
        ImGui::SetKeyboardFocusHere();
    const std::string before = m_search;
    ImGui::InputTextWithHint("##search", i18n::tr("desktop.blocks.search").c_str(), &m_search, ImGuiInputTextFlags_EscapeClearsAll);
    ImGui::PopStyleVar();
    m_searchRect = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    if (ImGui::IsItemHovered() && m_search.empty())
        tooltip(i18n::tr("desktop.blocks.search"));
    {
        const float size = ImGui::GetFontSize() * 0.9f;
        const ImVec2 glyph = fonts().regular->CalcTextSizeA(size, FLT_MAX, 0, icons::kSearch);
        draw->AddText(fonts().regular, size, {m_searchRect.Min.x + (iconSpace - glyph.x) / 2, m_searchRect.GetCenter().y - glyph.y / 2},
                      palette().dimText, icons::kSearch);
    }
    if (m_search != before)
        openCategory(m_search.empty() ? std::string_view() : kSearchCategory);
    ImGui::Dummy({0, px(4)});
    // Below the search, the chips scroll (wheel) when they don't fit.
    ImGui::PushStyleColor(ImGuiCol_ChildBg, 0);
    ImGui::BeginChild("chips", {0, 0}, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleColor();
    draw = ImGui::GetWindowDrawList();

    // Categories as chips: a coloured circle with the name below.
    m_chipRects.clear();
    const blocks::FlyoutOptions options = flyoutOptions();
    ImFont* font = fonts().bold;
    const float fontSize = px(10);
    for (const blocks::ToolboxCategory* category : blocks::visibleCategories(*m_library, options.showAdvanced, options.board))
    {
        if (category->separator)
        {
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImGui::Dummy({ImGui::GetContentRegionAvail().x, px(9)});
            draw->AddLine({at.x + px(8), at.y + px(4)}, {at.x + ImGui::GetContentRegionAvail().x - px(8), at.y + px(4)}, colours.toolboxBorder);
            continue;
        }
        ImGui::PushID(category->id.c_str());
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const ImVec2 size{ImGui::GetContentRegionAvail().x, px(kChipHeight)};
        const bool clicked = ImGui::InvisibleButton("chip", size);
        const ImRect rect(at, {at.x + size.x, at.y + size.y});
        m_chipRects.emplace_back(category->id, rect);
        const bool open = m_openCategory == category->id;
        if (open)
        {
            draw->AddRectFilled(rect.Min, rect.Max, colours.chipSelected, px(8));
            draw->AddRect(rect.Min, rect.Max, colours.chipSelectedBorder, px(8), px(1));
        }
        else if (ImGui::IsItemHovered())
            draw->AddRectFilled(rect.Min, rect.Max, colours.chipHover, px(8));
        const blocks::Colour c = blocks::categoryColour(*m_library, *category);
        draw->AddCircleFilled({rect.GetCenter().x, rect.Min.y + px(15)}, px(9), IM_COL32(c.r, c.g, c.b, 255));
        // The name, shortened to the chip.
        std::string name = i18n::tr(category->nameKey);
        const float room = size.x - px(4);
        if (font->CalcTextSizeA(fontSize, FLT_MAX, 0, name.c_str()).x > room)
        {
            while (!name.empty() && font->CalcTextSizeA(fontSize, FLT_MAX, 0, (name + "…").c_str()).x > room)
            {
                // Whole UTF-8 characters.
                std::size_t cut = name.size() - 1;
                while (cut > 0 && (static_cast<unsigned char>(name[cut]) & 0xC0) == 0x80)
                    --cut;
                name.resize(cut);
            }
            name += "…";
            if (ImGui::IsItemHovered())
                tooltip(i18n::tr(category->nameKey));
        }
        const ImVec2 text = font->CalcTextSizeA(fontSize, FLT_MAX, 0, name.c_str());
        draw->AddText(font, fontSize, {std::round(rect.GetCenter().x - text.x / 2), rect.Min.y + px(28)}, colours.toolboxText, name.c_str());
        if (clicked)
            openCategory(open ? std::string_view() : std::string_view(category->id));
        ImGui::PopID();
        ImGui::Dummy({0, px(2)});
    }
    ImGui::EndChild();
    ImGui::EndChild();
}

void BlockCanvas::drawBoardChip(const ImRect& canvas)
{
    m_boardChipRect = {};
    if (m_environment.boardLabel.empty())
        return;
    // The web app's BoardChip: the board's name, and whether it was chosen for this file or
    // found by itself.
    const Palette& p = palette();
    ImFont* font = fonts().bold;
    const float size = px(11);
    const std::string label = std::string(icons::kCpu) + "  " + m_environment.boardLabel;
    const ImVec2 labelSize = font->CalcTextSizeA(size, FLT_MAX, 0, label.c_str());
    const ImVec2 tagSize = m_environment.boardTag.empty() ? ImVec2{0, 0} : fonts().regular->CalcTextSizeA(size, FLT_MAX, 0, m_environment.boardTag.c_str());
    const float padX = px(9), padY = px(4);
    const float width = labelSize.x + (tagSize.x > 0 ? tagSize.x + px(5) : 0) + 2 * padX;
    const float height = labelSize.y + 2 * padY;
    const ImVec2 min{canvas.Min.x + px(10), canvas.Max.y - height - px(10)};
    const ImRect rect(min, {min.x + width, min.y + height});
    m_boardChipRect = rect;
    ImGui::SetCursorScreenPos(rect.Min);
    const bool clicked = ImGui::InvisibleButton("##boardchip", rect.GetSize());
    const bool hovered = ImGui::IsItemHovered();
    if (hovered)
        tooltip(m_environment.boardTooltip);
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const bool known = m_environment.boardKnown;
    draw.AddRectFilled({rect.Min.x, rect.Min.y + px(1)}, {rect.Max.x, rect.Max.y + px(1)}, p.shadow, height / 2);
    draw.AddRectFilled(rect.Min, rect.Max, known ? (hovered ? p.hoverBg : p.surface) : p.warnBg, height / 2);
    draw.AddRect(rect.Min, rect.Max, known ? p.border : p.warnBorder, height / 2);
    draw.AddText(font, size, {rect.Min.x + padX, rect.Min.y + padY}, known ? p.text : p.warnText, label.c_str());
    if (tagSize.x > 0)
        draw.AddText(fonts().regular, size, {rect.Min.x + padX + labelSize.x + px(5), rect.Min.y + padY}, p.dimText, m_environment.boardTag.c_str());
    m_nextOverlays.push_back(rect);
    if (clicked && m_environment.chooseBoard)
        m_environment.chooseBoard();
}

} // namespace b2op::ui
