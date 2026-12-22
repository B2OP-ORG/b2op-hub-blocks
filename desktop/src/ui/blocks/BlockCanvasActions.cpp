// The block canvas's context menus, clipboard and keyboard use: Blockly 12's menus
// (contextmenu_items.ts and the blocks' customContextMenu(), with Copy, Cut and Paste added),
// its clipboard on the system's (Blockly JSON as text), a cursor for the arrow keys and a
// searchable block list (Ctrl+Space).

#include "BlockCanvas.h"

#include "blocks/Checks.h"

#include "i18n/Translations.h"
#include "ui/Look.h"
#include "ui/Shortcut.h"
#include "ui/Widgets.h"

#include <SDL3/SDL_misc.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>

namespace b2op::ui
{

using blocks::Block;
using blocks::Connection;
using blocks::ConnectionType;
using blocks::InputType;
using blocks::Json;
using blocks::Point;

namespace
{

std::string fill(std::string text, std::string_view value)
{
    if (const auto at = text.find("%1"); at != std::string::npos)
        text.replace(at, 2, value);
    return text;
}

std::vector<Connection*> ownConnections(Block& block)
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

/// Whether a block is hidden inside a collapsed one.
bool isHidden(const Block& block)
{
    for (const Block* p = block.parent(); p; p = p->parent())
        if (p->isCollapsed())
            return true;
    return false;
}

/// A place of the keyboard's cursor: a block, or an empty place of it.
struct Item
{
    Block* block = nullptr;
    std::string slot;
    bool operator==(const Item&) const = default;
};

/// The statement blocks of a stack and its empty places for them, from top to bottom (into
/// statement inputs): what the up and down keys go through.
void statementItems(Block& top, std::vector<Item>& out)
{
    for (Block* b = &top; b; b = b->nextBlock())
    {
        out.push_back({b, {}});
        if (!b->isCollapsed())
            for (const auto& input : b->inputs())
            {
                if (input->type() != InputType::Statement || !input->connection() || !input->isVisible())
                    continue;
                Block* child = input->connection()->target();
                if (child && !child->isShadow())
                    statementItems(*child, out);
                else
                    out.push_back({b, input->name()});
            }
        if (!b->nextBlock() && b->next())
            out.push_back({b, std::string(BlockCanvas::kNextSlot)});
    }
}

/// The value inputs of a block: their blocks, or the empty places (also with a shadow).
std::vector<Item> valueItems(Block& block)
{
    std::vector<Item> out;
    if (block.isCollapsed())
        return out;
    for (const auto& input : block.inputs())
    {
        if (input->type() != InputType::Value || !input->connection() || !input->isVisible())
            continue;
        Block* child = input->connection()->target();
        if (child && !child->isShadow())
            out.push_back({child, {}});
        else
            out.push_back({&block, input->name()});
    }
    return out;
}

/// Fields the keys can open.
bool isEditableKind(blocks::FieldKind kind)
{
    using blocks::FieldKind;
    switch (kind)
    {
    case FieldKind::Text:
    case FieldKind::Number:
    case FieldKind::Dropdown:
    case FieldKind::Checkbox:
    case FieldKind::Variable:
    case FieldKind::Pin:
    case FieldKind::RemoteName:
    case FieldKind::SceneRef:
    case FieldKind::HubName:
        return true;
    default:
        return false;
    }
}

/// The first field of a block the keys can open, if any.
const blocks::Field* firstEditableField(const Block& block)
{
    if (!block.isEditable() || block.isCollapsed())
        return nullptr;
    for (const auto& input : block.inputs())
    {
        if (!input->isVisible())
            continue;
        for (const auto& field : input->fields())
            if (!field->name().empty() && isEditableKind(field->kind()) && !blocks::isShapeButton(block, *input, *field))
                return field.get();
    }
    return nullptr;
}

std::string shortcutText(Shortcut shortcut)
{
    return toString(shortcut);
}

} // namespace

// ── Positions ────────────────────────────────────────────────────────────────────────────────

std::unordered_map<const Block*, Point> BlockCanvas::currentPositions() const
{
    std::unordered_map<const Block*, Point> out;
    for (Block* top : m_workspace->topBlocks())
        m_layouts->positions(*top, out);
    return out;
}

Point BlockCanvas::positionOf(const Block& block) const
{
    std::unordered_map<const Block*, Point> out;
    m_layouts->positions(*const_cast<Block&>(block).root(), out);
    const auto it = out.find(&block);
    return it != out.end() ? it->second : block.position();
}

void BlockCanvas::moveToFreePlace(Block& block)
{
    const auto positions = currentPositions();
    const Point original = block.position();
    std::vector<Block*> own;
    block.forEachDescendant([&](Block& b) { own.push_back(&b); });
    const auto where = [&](const Connection& c, Point offset) -> std::optional<Point> {
        const auto at = positions.find(&c.owner());
        const blocks::ConnectionPoint* point = m_layouts->layout(c.owner()).find(&c);
        if (at == positions.end() || !point)
            return std::nullopt;
        return Point{at->second.x + point->offset.x + offset.x, at->second.y + point->offset.y + offset.y};
    };
    // Connections a block could take there: those of the other stacks.
    std::vector<std::pair<Connection*, Point>> neighbours;
    for (const auto& [other, at] : positions)
    {
        Block* b = const_cast<Block*>(other);
        if (std::ranges::find(own, b) != own.end() || b->isShadow() || isHidden(*b))
            continue;
        for (Connection* c : ownConnections(*b))
            if (const auto p = where(*c, {}))
                neighbours.emplace_back(c, *p);
    }
    const std::vector<Connection*> locals = ownConnections(block);
    Point offset{0, 0};
    for (int step = 0; step < 1000; ++step)
    {
        // Blockly's blockOverlapsOtherExactly(): every other block, also the new one's own.
        const Point at{original.x + offset.x, original.y + offset.y};
        bool conflict = std::ranges::any_of(positions, [&](const auto& entry) {
            return entry.first != &block && std::abs(entry.second.x - at.x) <= 1 && std::abs(entry.second.y - at.y) <= 1;
        });
        // blockIsInSnapRadius(): a connection of the block near one it could connect to.
        for (Connection* local : locals)
        {
            if (conflict)
                break;
            const auto p = where(*local, offset);
            if (!p)
                continue;
            for (const auto& [neighbour, q] : neighbours)
                if (std::hypot(p->x - q.x, p->y - q.y) <= blocks::kSnapRadius && blocks::canConnect(*local, *neighbour) &&
                    dragChecks(*local, *neighbour))
                {
                    conflict = true;
                    break;
                }
        }
        if (!conflict)
            break;
        offset = {offset.x + blocks::kSnapRadius, offset.y + 2 * blocks::kSnapRadius};
    }
    if (offset.x != 0 || offset.y != 0)
        m_edits->moveTo(block, {original.x + offset.x, original.y + offset.y});
}

Block& BlockCanvas::placeNew(const Json& state, Point at, bool freePlace)
{
    blocks::History::Group group(m_history);
    Block& block = m_edits->create(state, at);
    if (freePlace)
        moveToFreePlace(block);
    select(&block);
    return block;
}

void BlockCanvas::deleteBlock(Block& block)
{
    if (!blocks::canDelete(block))
        return;
    // Blockly's checkAndDelete(): the blocks below a statement block close the gap.
    addToTrash(block);
    if (selected() == &block)
        m_selected.clear();
    m_edits->remove(block, !block.output());
}

void BlockCanvas::centreOn(Block& block)
{
    const Point at = positionOf(block);
    const Point size = m_layouts->stackSize(block);
    const ImVec2 centre = m_lastView.toScreen({at.x + size.x / 2, at.y + size.y / 2});
    const ImVec2 middle = m_canvasRect.GetCenter();
    m_view.scrollBy({centre.x - middle.x, centre.y - middle.y});
}

void BlockCanvas::openHelp(const std::string& url)
{
    if (!url.empty())
        SDL_OpenURL(url.c_str());
}

// ── Clipboard ────────────────────────────────────────────────────────────────────────────────

void BlockCanvas::copySelected()
{
    Block* block = selected();
    if (!block || !m_slot.empty() || m_drag || !blocks::isCopyable(*block))
        return;
    ImGui::SetClipboardText(blocks::clipboardText(blocks::copyState(*block, positionOf(*block))).c_str());
}

void BlockCanvas::cutSelected()
{
    Block* block = selected();
    if (!block || !m_slot.empty() || m_drag || !blocks::isCopyable(*block) || !blocks::canDelete(*block))
        return;
    copySelected();
    deleteSelected();
}

void BlockCanvas::paste(std::optional<Point> at)
{
    if (!m_workspace || m_drag)
        return;
    const char* text = ImGui::GetClipboardText();
    const std::optional<Json> state = blocks::parseClipboard(text ? text : "");
    if (!state)
        return;
    // Blockly's paste shortcut: where it was copied from when that shows, else the middle.
    const BlockView& view = m_lastView;
    const Point min{(m_canvasRect.Min.x - view.origin.x) / view.scale, (m_canvasRect.Min.y - view.origin.y) / view.scale};
    const Point max{(m_canvasRect.Max.x - view.origin.x) / view.scale, (m_canvasRect.Max.y - view.origin.y) / view.scale};
    Point where{(min.x + max.x) / 2, (min.y + max.y) / 2};
    if (at)
        where = *at;
    else if (state->contains("x") && state->contains("y") && (*state)["x"].is_number() && (*state)["y"].is_number())
    {
        const Point copied{(*state)["x"].get<double>(), (*state)["y"].get<double>()};
        if (copied.x >= min.x && copied.x <= max.x && copied.y >= min.y && copied.y <= max.y)
            where = copied;
    }
    placeNew(*state, where, true);
    m_revealCursor = true;
}

void BlockCanvas::duplicate(Block& block)
{
    if (!blocks::isCopyable(block))
        return;
    const Point at = positionOf(block);
    placeNew(blocks::copyState(block, at), at, true);
}

void BlockCanvas::cleanUp()
{
    if (m_workspace && !m_drag)
        blocks::cleanUp(*m_edits, *m_layouts);
}

// ── Context menus ────────────────────────────────────────────────────────────────────────────

void BlockCanvas::openContextMenu(ImVec2 at, Block* block, std::optional<std::size_t> toolboxItem)
{
    std::vector<MenuEntry> entries;
    if (toolboxItem)
    {
        if (Block* b = m_toolbox.block(*toolboxItem))
            entries = flyoutMenu(*b);
    }
    else if (block)
        entries = blockMenu(*block);
    else
        entries = workspaceMenu({(at.x - m_lastView.origin.x) / m_lastView.scale, (at.y - m_lastView.origin.y) / m_lastView.scale});
    if (entries.empty())
        return;
    m_menu.reset();
    m_contextMenu = ContextMenu{at, std::move(entries), true};
}

std::vector<BlockCanvas::MenuEntry> BlockCanvas::blockMenu(Block& block)
{
    const blocks::Library& library = *m_library;
    std::vector<MenuEntry> out;
    const std::string id = block.id();
    // Runs an action on the block if it is still there.
    const auto on = [this, id](auto action) {
        return [this, id, action] {
            if (Block* b = m_workspace->blockById(id))
                action(*b);
        };
    };
    // Blockly's own items, by their weights.
    if (blocks::canDelete(block) && block.isMovable())
        out.push_back({library.message("DUPLICATE_BLOCK"), {}, true, false, on([this](Block& b) { duplicate(b); })});
    if (blocks::isCopyable(block))
    {
        out.push_back({i18n::tr("desktop.blocks.copy"), shortcutText(ImGuiMod_Ctrl | ImGuiKey_C), true, false, on([this](Block& b) {
                           select(&b);
                           copySelected();
                       })});
        out.push_back({i18n::tr("desktop.blocks.cut"), shortcutText(ImGuiMod_Ctrl | ImGuiKey_X), blocks::canDelete(block), false,
                       on([this](Block& b) {
                           select(&b);
                           copySelected();
                           deleteBlock(b);
                       })});
    }
    const bool fullBlockField = m_layouts->layout(block).fullBlockField;
    if (!block.isCollapsed() && block.isEditable() && (block.comment() || !fullBlockField))
        out.push_back({library.message(block.comment() ? "REMOVE_COMMENT" : "ADD_COMMENT"), {}, true, false, on([this](Block& b) {
                           if (b.comment())
                               m_edits->setComment(b, std::nullopt);
                           else
                               m_edits->setComment(b, blocks::BlockComment{});
                       })});
    if (blocks::canToggleInline(block))
        out.push_back({library.message(block.inputsInline() ? "EXTERNAL_INPUTS" : "INLINE_INPUTS"), {}, true, false,
                       on([this](Block& b) { m_edits->setInline(b, !b.inputsInline()); })});
    if (block.isMovable())
        out.push_back({library.message(block.isCollapsed() ? "EXPAND_BLOCK" : "COLLAPSE_BLOCK"), {}, true, false,
                       on([this](Block& b) { m_edits->setCollapsed(b, !b.isCollapsed()); })});
    if (block.isEditable())
    {
        const auto& reasons = block.disabledReasons();
        const bool manual = std::ranges::find(reasons, "MANUALLY_DISABLED") != reasons.end();
        bool inherited = false;
        for (const Block* p = block.parent(); p; p = p->parent())
            inherited = inherited || !p->isEnabled();
        const bool other = reasons.size() > (manual ? 1u : 0u);
        out.push_back({library.message(manual ? "ENABLE_BLOCK" : "DISABLE_BLOCK"), {}, !inherited && !other, false, on([this](Block& b) {
                           const auto& r = b.disabledReasons();
                           m_edits->setDisabled(b, std::ranges::find(r, "MANUALLY_DISABLED") == r.end());
                       })});
    }
    if (blocks::canDelete(block))
    {
        const std::size_t count = blocks::deleteCount(block);
        out.push_back({count == 1 ? library.message("DELETE_BLOCK") : fill(library.message("DELETE_X_BLOCKS"), std::to_string(count)),
                       shortcutText(ImGuiKey_Delete), true, false, on([this](Block& b) { deleteBlock(b); })});
    }
    if (block.definition() && !block.definition()->helpUrl.empty())
        out.push_back({library.message("HELP"), {}, true, false, [this, url = block.definition()->helpUrl] { openHelp(url); }});
    // What the block's type adds.
    for (blocks::CustomItem& item : blocks::customMenuItems(block, false))
    {
        if (item.kind == blocks::CustomItem::Kind::CreateBlock)
            out.push_back({item.text, {}, true, false, on([this, state = std::move(item.state)](Block& b) {
                               // Blockly's callbackFactory(): next to the block, selected.
                               const Point at = positionOf(b);
                               placeNew(state, {at.x + blocks::kSnapRadius, at.y + 2 * blocks::kSnapRadius}, false);
                           })});
        else if (item.kind == blocks::CustomItem::Kind::HighlightDefinition)
            out.push_back({item.text, {}, true, false, [this, name = item.name] {
                               if (Block* def = blocks::procedureDefinition(*m_workspace, name))
                               {
                                   centreOn(*def);
                                   select(def);
                               }
                           }});
    }
    return out;
}

std::vector<BlockCanvas::MenuEntry> BlockCanvas::workspaceMenu(Point at)
{
    const blocks::Library& library = *m_library;
    std::vector<MenuEntry> out;
    out.push_back({library.message("UNDO"), shortcutText(ImGuiMod_Ctrl | ImGuiKey_Z), m_history.canUndo(), false, [this] { undo(); }});
    out.push_back({library.message("REDO"), shortcutText(ImGuiMod_Ctrl | ImGuiKey_Y), m_history.canRedo(), false, [this] { redo(); }});
    const char* text = ImGui::GetClipboardText();
    out.push_back({i18n::tr("desktop.blocks.paste"), shortcutText(ImGuiMod_Ctrl | ImGuiKey_V), blocks::parseClipboard(text ? text : "").has_value(),
                   false, [this, at] { paste(at); }});
    out.push_back({library.message("CLEAN_UP"), {}, m_workspace->topBlocks().size() > 1, false, [this] { cleanUp(); }});
    out.push_back({library.message("COLLAPSE_ALL"), {}, blocks::anyStackBlock(*m_workspace, false), false,
                   [this] { blocks::setStacksCollapsed(*m_edits, true); }});
    out.push_back({library.message("EXPAND_ALL"), {}, blocks::anyStackBlock(*m_workspace, true), false,
                   [this] { blocks::setStacksCollapsed(*m_edits, false); }});
    const std::size_t count = blocks::deletableBlocks(*m_workspace).size();
    out.push_back({count == 1 ? library.message("DELETE_BLOCK") : fill(library.message("DELETE_X_BLOCKS"), std::to_string(count)), {}, count > 0,
                   false, [this, count] {
                       const auto deleteAll = [this] {
                           // Blockly's deleteNext_(): one after the other, each into the trash.
                           std::vector<std::string> ids;
                           for (Block* b : blocks::deletableBlocks(*m_workspace))
                               ids.push_back(b->id());
                           blocks::History::Group group(m_history);
                           for (const std::string& id : ids)
                               if (Block* b = m_workspace->blockById(id); b && blocks::canDelete(*b))
                               {
                                   addToTrash(*b);
                                   m_edits->remove(*b, false);
                               }
                           select(nullptr);
                       };
                       if (count < 2)
                           deleteAll();
                       else
                           m_confirm = Confirm{fill(m_library->message("DELETE_ALL_BLOCKS"), std::to_string(count)), deleteAll, true};
                   }});
    return out;
}

std::vector<BlockCanvas::MenuEntry> BlockCanvas::flyoutMenu(Block& block)
{
    std::vector<MenuEntry> out;
    // A toolbox block's menu: renaming and deleting its variable (variables_get), help.
    for (blocks::CustomItem& item : blocks::customMenuItems(block, true))
    {
        if (item.kind == blocks::CustomItem::Kind::RenameVariable)
            out.push_back({item.text, {}, true, false, [this, id = item.name] {
                               if (const blocks::Variable* v = m_workspace->variables().byId(id))
                                   m_prompt = VariablePrompt{id, v->name, {}, 0, true};
                           }});
        else if (item.kind == blocks::CustomItem::Kind::DeleteVariable)
            out.push_back({item.text, {}, true, false, [this, id = item.name] { askDeleteVariable(id); }});
    }
    if (block.definition() && !block.definition()->helpUrl.empty())
        out.push_back({m_library->message("HELP"), {}, true, false, [this, url = block.definition()->helpUrl] { openHelp(url); }});
    return out;
}

void BlockCanvas::drawContextMenu()
{
    if (!m_contextMenu)
    {
        m_contextViews.clear();
        return;
    }
    if (m_contextMenu->open)
    {
        ImGui::OpenPopup("##blockcontext");
        ImGui::SetNextWindowPos(m_contextMenu->at);
        m_contextMenu->open = false;
    }
    if (!ImGui::BeginPopup("##blockcontext"))
    {
        m_contextMenu.reset();
        m_contextViews.clear();
        return;
    }
    m_contextViews.clear();
    std::function<void()> chosen;
    for (std::size_t i = 0; i < m_contextMenu->entries.size(); ++i)
    {
        const MenuEntry& entry = m_contextMenu->entries[i];
        if (entry.separator)
        {
            ImGui::Separator();
            continue;
        }
        const std::string label = entry.text + "##" + std::to_string(i);
        if (ImGui::MenuItem(label.c_str(), entry.shortcut.empty() ? nullptr : entry.shortcut.c_str(), false, entry.enabled))
            chosen = entry.action;
        m_contextViews.push_back({entry.text, entry.enabled, {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()}});
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape))
        ImGui::CloseCurrentPopup();
    m_nextOverlays.push_back(ImGui::GetCurrentWindow()->Rect());
    ImGui::EndPopup();
    if (chosen)
    {
        m_contextMenu.reset();
        chosen();
    }
}

void BlockCanvas::drawConfirm()
{
    if (!m_confirm)
        return;
    if (m_confirm->open)
    {
        ImGui::OpenPopup("##blockconfirm");
        m_confirm->open = false;
    }
    if (!ImGui::BeginPopupModal("##blockconfirm", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar))
    {
        m_confirm.reset();
        return;
    }
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28);
    ImGui::TextUnformatted(m_confirm->text.c_str());
    ImGui::PopTextWrapPos();
    bool done = false;
    std::function<void()> action;
    // Enter confirms, as in the browser's confirm() Blockly uses.
    if (button(i18n::tr("common.delete"), {.kind = ButtonKind::Danger}) || ImGui::IsKeyPressed(ImGuiKey_Enter) ||
        ImGui::IsKeyPressed(ImGuiKey_KeypadEnter))
    {
        action = m_confirm->action;
        done = true;
    }
    ImGui::SameLine();
    if (button(i18n::tr("common.cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape))
        done = true;
    if (done)
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (done)
    {
        m_confirm.reset();
        if (action)
            action();
    }
}

// ── Keyboard ─────────────────────────────────────────────────────────────────────────────────

void BlockCanvas::setCursor(Block* block, std::string_view slot)
{
    select(block);
    if (selected())
        m_slot = std::string(slot);
}

void BlockCanvas::handleKeys()
{
    const auto key = [](ImGuiKeyChord chord) { return ImGui::Shortcut(chord, ImGuiInputFlags_Repeat); };
    if (key(ImGuiMod_Ctrl | ImGuiKey_Z))
    {
        if (!m_history.canUndo() && m_undoFallback && !m_drag)
            m_undoFallback();
        else
            undo();
    }
    if (key(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z) || key(ImGuiMod_Ctrl | ImGuiKey_Y))
    {
        if (!m_history.canRedo() && m_redoFallback && !m_drag)
            m_redoFallback();
        else
            redo();
    }
    if (m_drag)
    {
        if (ImGui::Shortcut(ImGuiKey_Escape))
            cancelDrag();
        return;
    }
    if (ImGui::Shortcut(ImGuiKey_Delete) || ImGui::Shortcut(ImGuiKey_Backspace))
        deleteSelected();
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_C))
        copySelected();
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_X))
        cutSelected();
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_V))
        paste();
    if (ImGui::Shortcut(ImGuiKey_Escape))
    {
        // Blockly's hideChaff(): the flyouts close; then the cursor goes.
        if (m_toolbox.isOpen())
            openCategory({});
        else if (m_flyout.isOpen())
            m_flyout.hide();
        else
            select(nullptr);
    }
    for (ImGuiKey arrow : {ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_LeftArrow, ImGuiKey_RightArrow})
        if (key(arrow))
            moveCursor(arrow);
    if (ImGui::Shortcut(ImGuiKey_Enter) || ImGui::Shortcut(ImGuiKey_KeypadEnter))
    {
        // A field to type into or choose from; an empty place gets a block.
        if (!editCursorField() && selected() && !m_slot.empty())
            openBlockList();
    }
    if (ImGui::Shortcut(ImGuiKey_Tab))
        editCursorField();
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Space))
        openBlockList();
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Enter) || ImGui::Shortcut(ImGuiMod_Shift | ImGuiKey_F10) || ImGui::Shortcut(ImGuiKey_Menu))
    {
        // Blockly's Ctrl+Enter: the menu of what the cursor is on.
        const auto rect = cursorRect();
        if (rect && m_slot.empty())
            openContextMenu({rect->Min.x, rect->Max.y}, selected(), std::nullopt);
        else
            openContextMenu(rect ? ImVec2{rect->Min.x, rect->Max.y} : m_canvasRect.GetCenter(), nullptr, std::nullopt);
    }
}

void BlockCanvas::moveCursor(ImGuiKey key)
{
    Block* block = selected();
    std::vector<Item> stacks;
    for (Block* top : blocks::orderedTopBlocks(*m_workspace))
        statementItems(*top, stacks);
    if (!block)
    {
        if (!stacks.empty())
            setCursor(stacks.front().block, stacks.front().slot);
        m_revealCursor = true;
        return;
    }
    const Item current{block, m_slot};
    // Value level: blocks in value inputs and the value inputs' places.
    const blocks::Input* slotInput = m_slot.empty() || m_slot == kNextSlot ? nullptr : block->input(m_slot);
    const bool valueSlot = slotInput && slotInput->type() == InputType::Value;
    const bool valueBlock = m_slot.empty() && block->output() && block->parent();
    const auto go = [&](const Item& item) { setCursor(item.block, item.slot); };
    switch (key)
    {
    case ImGuiKey_UpArrow:
    case ImGuiKey_DownArrow:
    {
        const int step = key == ImGuiKey_DownArrow ? 1 : -1;
        const std::vector<Item> list = valueSlot ? valueItems(*block) : valueBlock ? valueItems(*block->parent()) : stacks;
        const auto it = std::ranges::find(list, current);
        if (it == list.end())
            break;
        const auto index = static_cast<std::ptrdiff_t>(it - list.begin()) + step;
        if (index >= 0 && index < static_cast<std::ptrdiff_t>(list.size()))
            go(list[static_cast<std::size_t>(index)]);
        break;
    }
    case ImGuiKey_RightArrow:
        if (m_slot.empty())
            if (const std::vector<Item> inside = valueItems(*block); !inside.empty())
                go(inside.front());
        break;
    case ImGuiKey_LeftArrow:
        if (!m_slot.empty())
            select(block);
        else if (valueBlock)
            select(block->parent());
        else
        {
            // Out of the statement input the stack is in.
            Block* head = block;
            while (head->parent() && head->parent()->nextBlock() == head)
                head = head->parent();
            if (head->parent())
                select(head->parent());
        }
        break;
    default:
        break;
    }
    m_revealCursor = true;
}

bool BlockCanvas::editCursorField()
{
    Block* block = selected();
    if (!block)
        return false;
    Block* target = block;
    if (!m_slot.empty())
    {
        // An empty value input with a shadow: the shadow's field.
        const blocks::Input* input = m_slot == kNextSlot ? nullptr : block->input(m_slot);
        Block* shadow = input && input->connection() ? input->connection()->target() : nullptr;
        if (!shadow || !shadow->isShadow())
            return false;
        target = shadow;
    }
    const blocks::Field* field = firstEditableField(*target);
    if (!field && m_slot.empty() && !target->isCollapsed())
        // The block's own fields first, then those of the shadows in its inputs.
        for (const auto& input : target->inputs())
        {
            Block* child = input->connection() ? input->connection()->target() : nullptr;
            if (child && child->isShadow() && input->isVisible())
                if ((field = firstEditableField(*child)))
                {
                    target = child;
                    break;
                }
        }
    if (!field)
        return false;
    // Where it is: the layout's box on screen, as the field was drawn.
    const Point at = positionOf(*target);
    for (const blocks::FieldBox& box : m_layouts->layout(*target).fields)
        if (box.field == field)
        {
            const ImRect rect(m_lastView.toScreen({at.x + box.x, at.y + box.y}), m_lastView.toScreen({at.x + box.x + box.width, at.y + box.y + box.height}));
            editField(*target, *field, rect);
            return true;
        }
    return false;
}

std::optional<ImRect> BlockCanvas::cursorRect()
{
    Block* block = selected();
    if (!block || !m_layouts)
        return std::nullopt;
    const BlockView& view = m_lastView;
    const Point at = positionOf(*block);
    if (m_slot.empty())
    {
        const blocks::BlockLayout& layout = m_layouts->layout(*block);
        return ImRect(view.toScreen(at), view.toScreen({at.x + layout.widthWithChildren, at.y + layout.height}));
    }
    const Connection* connection = m_slot == kNextSlot ? block->next() : block->input(m_slot) ? block->input(m_slot)->connection() : nullptr;
    const blocks::ConnectionPoint* point = connection ? m_layouts->layout(*block).find(connection) : nullptr;
    if (!point)
        return std::nullopt;
    const Point p{at.x + point->offset.x, at.y + point->offset.y};
    if (connection->type() == ConnectionType::Value)
    {
        // The shadow in it, else the empty hole.
        if (Block* shadow = connection->target())
        {
            const Point s = positionOf(*shadow);
            const blocks::BlockLayout& layout = m_layouts->layout(*shadow);
            return ImRect(view.toScreen(s), view.toScreen({s.x + layout.widthWithChildren, s.y + layout.height}));
        }
        const blocks::Constants& c = m_layouts->constants();
        return ImRect(view.toScreen(p), view.toScreen({p.x + c.emptyInlineInputPadding * 1.5, p.y + c.emptyInlineInputHeight}));
    }
    // Where a statement block would go: a bar.
    return ImRect(view.toScreen({p.x, p.y - 2}), view.toScreen({p.x + 64, p.y + 2}));
}

void BlockCanvas::drawCursor(ImDrawList& draw)
{
    if (m_slot.empty())
        return;
    const auto rect = cursorRect();
    if (!rect)
        return;
    const ImU32 colour = blockAreaColours(m_library->theme(), m_darkArea).selection;
    const Block* block = selected();
    const Connection* connection = m_slot == kNextSlot ? block->next() : block->input(m_slot) ? block->input(m_slot)->connection() : nullptr;
    if (connection && connection->type() == ConnectionType::Value)
        draw.AddRect(rect->Min, rect->Max, colour, rect->GetHeight() / 2, std::max(2.5f, 3 * m_lastView.scale));
    else
        draw.AddRectFilled(rect->Min, {rect->Max.x, std::max(rect->Max.y, rect->Min.y + 4)}, colour, 2);
}

void BlockCanvas::revealCursor()
{
    const auto rect = cursorRect();
    if (!rect)
        return;
    const float margin = px(24);
    const ImRect area(m_canvasRect.Min.x + margin, m_canvasRect.Min.y + margin, m_canvasRect.Max.x - margin, m_canvasRect.Max.y - margin);
    const auto shift = [](float min, float max, float lo, float hi) {
        if (min < lo)
            return min - lo;
        if (max > hi)
            return std::min(max - hi, min - lo);
        return 0.0f;
    };
    const ImVec2 delta{shift(rect->Min.x, rect->Max.x, area.Min.x, area.Max.x), shift(rect->Min.y, rect->Max.y, area.Min.y, area.Max.y)};
    if (delta.x != 0 || delta.y != 0)
        m_view.scrollBy(delta);
}

// ── Block list ───────────────────────────────────────────────────────────────────────────────

void BlockCanvas::openBlockList()
{
    if (!m_workspace || m_drag)
        return;
    ImVec2 at{m_canvasRect.GetCenter().x - px(170), m_canvasRect.Min.y + px(40)};
    if (const auto rect = cursorRect())
        at = {rect->Min.x, rect->Max.y + px(6)};
    m_blockList = BlockList{at};
    m_listFlyout.hide();
}

void BlockCanvas::drawBlockList(const BlockAreaColours& colours)
{
    if (!m_blockList)
        return;
    const ImVec2 size{px(360), px(420)};
    if (m_blockList->open)
    {
        ImGui::OpenPopup("##blocklist");
        m_blockList->open = false;
        // Inside the window: above the cursor when there is no room below.
        const ImGuiViewport* viewport = ImGui::GetWindowViewport();
        ImVec2 at = m_blockList->at;
        if (at.y + size.y > viewport->WorkPos.y + viewport->WorkSize.y)
            at.y = std::max(viewport->WorkPos.y, viewport->WorkPos.y + viewport->WorkSize.y - size.y);
        at.x = std::clamp(at.x, viewport->WorkPos.x, std::max(viewport->WorkPos.x, viewport->WorkPos.x + viewport->WorkSize.x - size.x));
        ImGui::SetNextWindowPos(at);
    }
    ImGui::SetNextWindowSize(size);
    if (!ImGui::BeginPopup("##blocklist"))
    {
        m_blockList.reset();
        m_listFlyout.hide();
        return;
    }
    BlockList& list = *m_blockList;
    if (list.focus)
    {
        ImGui::SetKeyboardFocusHere();
        list.focus = false;
    }
    ImGui::SetNextItemWidth(-1);
    const bool changed = ImGui::InputTextWithHint("##find", i18n::tr("desktop.blocks.findBlock").c_str(), &list.query);
    const bool active = ImGui::IsItemActive();
    if (changed)
        list.refresh = true;
    // Blocks only: what the arrow keys go through.
    const auto blockItems = [&] {
        std::vector<std::size_t> out;
        for (std::size_t i = 0; i < m_listFlyout.items().size(); ++i)
            if (m_listFlyout.items()[i].kind == blocks::FlyoutItem::Kind::Block)
                out.push_back(i);
        return out;
    };
    if (list.refresh)
    {
        list.refresh = false;
        std::vector<blocks::FlyoutItem> items;
        if (!list.query.empty())
        {
            if (!m_english && m_library->language() != "en")
                m_english = blockLibrary(nullptr, "en");
            items = blocks::searchBlocks(list.query, *m_workspace, flyoutOptions(), m_english);
        }
        if (items.empty())
        {
            blocks::FlyoutItem label;
            label.kind = blocks::FlyoutItem::Kind::Label;
            label.text = i18n::tr(list.query.empty() ? "desktop.blocks.findBlockHint" : "desktop.blocks.noMatches");
            items.push_back(std::move(label));
        }
        m_listFlyout.show(m_library, m_text, std::move(items), m_workspace.get());
        const std::vector<std::size_t> choices = blockItems();
        list.chosen = choices.empty() ? 0 : choices.front();
        m_listFlyout.reveal(list.chosen);
    }
    const std::vector<std::size_t> choices = blockItems();
    if (!choices.empty())
    {
        auto it = std::ranges::find(choices, list.chosen);
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow) && it != choices.end() && it + 1 != choices.end())
            ++it;
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) && it != choices.end() && it != choices.begin())
            --it;
        if (it != choices.end() && *it != list.chosen)
        {
            list.chosen = *it;
            m_listFlyout.reveal(list.chosen);
        }
    }
    // The matches, drawn as in the toolbox.
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImRect area(min, {min.x + avail.x, min.y + avail.y});
    ImGui::Dummy(avail);
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    m_listFlyout.draw(draw, area, BlockFlyout::Side::Left, m_environment.toolboxScale * scale(), colours, 1.0f);
    std::optional<std::size_t> pick;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    if (area.Contains(mouse) && ImGui::IsWindowHovered())
    {
        if (ImGui::GetIO().MouseWheel != 0)
            m_listFlyout.scrollBy(-ImGui::GetIO().MouseWheel * px(60));
        if (const auto hit = m_listFlyout.hit(mouse))
        {
            list.chosen = *hit;
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                pick = *hit;
        }
    }
    if (std::ranges::find(choices, list.chosen) != choices.end())
    {
        draw.PushClipRect(area.Min, area.Max, true);
        const ImRect r = m_listFlyout.itemRect(list.chosen);
        draw.AddRect({r.Min.x - px(4), r.Min.y - px(4)}, {r.Max.x + px(4), r.Max.y + px(4)}, palette().accent, px(6), px(2));
        draw.PopClipRect();
    }
    if ((active || ImGui::IsWindowFocused()) && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) &&
        std::ranges::find(choices, list.chosen) != choices.end())
        pick = list.chosen;
    bool close = ImGui::IsKeyPressed(ImGuiKey_Escape);
    std::optional<Json> state;
    if (pick)
        if (Block* b = m_listFlyout.block(*pick))
        {
            state = blocks::saveBlockState(*b, false, true, false);
            close = true;
        }
    m_nextOverlays.push_back(ImGui::GetCurrentWindow()->Rect());
    if (close)
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (close)
    {
        m_blockList.reset();
        m_listFlyout.hide();
        if (state)
            insertAtCursor(*state);
        // Back to the blocks for the keys.
        ImGui::SetWindowFocus(nullptr);
        m_focusCanvas = true;
    }
}

void BlockCanvas::insertAtCursor(const Json& state)
{
    blocks::History::Group group(m_history);
    Block* cursor = selected();
    const std::string slot = m_slot;
    Block& block = m_edits->create(state, {0, 0});
    Connection* target = nullptr;
    if (cursor)
    {
        if (slot == kNextSlot)
            target = cursor->next();
        else if (!slot.empty())
            target = cursor->input(slot) ? cursor->input(slot)->connection() : nullptr;
        else if (!cursor->output())
            // After a statement block.
            target = cursor->next();
        else
        {
            // Into the first empty input of a value block.
            for (const auto& input : cursor->inputs())
                if (Connection* c = input->connection(); c && c->type() == ConnectionType::Value && (!c->target() || c->target()->isShadow()))
                {
                    target = c;
                    break;
                }
        }
    }
    Connection* local = target && target->type() == ConnectionType::Value ? block.output() : block.previous();
    if (target && local && blocks::canConnect(*local, *target) && m_edits->connect(block, *target))
    {
        select(&block);
        m_revealCursor = true;
        return;
    }
    // Doesn't fit: next to the cursor's stack, else in the middle of the view.
    Point at{(m_canvasRect.GetCenter().x - m_lastView.origin.x) / m_lastView.scale, (m_canvasRect.GetCenter().y - m_lastView.origin.y) / m_lastView.scale};
    if (cursor)
    {
        Block* root = cursor->root();
        const Point size = m_layouts->stackSize(*root);
        at = {root->position().x + size.x + 2 * blocks::kSnapRadius, positionOf(*cursor).y};
    }
    m_edits->moveTo(block, at);
    moveToFreePlace(block);
    select(&block);
    m_revealCursor = true;
}

} // namespace b2op::ui
