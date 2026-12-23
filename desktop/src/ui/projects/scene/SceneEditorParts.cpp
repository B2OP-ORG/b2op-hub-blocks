// The scene editor's parts: the dock space they live in (its arrangement shared by all scene
// tabs, see SceneEditorState), the outline and the palette.

#include "SceneEditor.h"
#include "SceneKinds.h"

#include "projects/ProjectUi.h"

#include "base/Strings.h"
#include "i18n/Translations.h"
#include "scene/Geometry.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/Widgets.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>

namespace b2op::ui
{

using i18n::tr;
using scene::SceneDoc;
using scene::SceneWidget;

namespace
{

std::string partWindow(const std::string& part, const std::string& documentId)
{
    return tr("desktop.scene.parts." + part) + "###scene-" + part + "-" + documentId;
}

float rounded(float v, float step)
{
    return std::round(v / step) * step;
}

} // namespace

// ── Kinds ────────────────────────────────────────────────────────────────────────────────────

const char* kindIcon(std::string_view kind)
{
    static const std::map<std::string, const char*, std::less<>> table = {
        {"label", icons::kType},
        {"textarea", icons::kTextCursorInput},
        {"table", icons::kTable},
        {"bar", icons::kBatteryMedium},
        {"arc", icons::kGauge},
        {"led", icons::kLightbulb},
        {"spinner", icons::kLoaderCircle},
        {"chart", icons::kChartLine},
        {"scale", icons::kRuler},
        {"button", icons::kMousePointerClick},
        {"list", icons::kList},
        {"roller", icons::kGalleryVerticalEnd},
        {"dropdown", icons::kSquareChevronDown},
        {"slider", icons::kSlidersHorizontal},
        {"checkbox", icons::kSquareCheck},
        {"switch", icons::kToggleRight},
        {"panel", icons::kLayoutPanelTop},
        {"scrollbox", icons::kScrollText},
        {"tabview", icons::kPanelsTopLeft},
        {"image", icons::kImage},
        {"qrcode", icons::kQrCode},
        {"line", icons::kSlash},
        {"rect", icons::kSquare},
        {"ellipse", icons::kCircle},
        {"arcline", icons::kRainbow},
    };
    const auto it = table.find(kind);
    return it == table.end() ? icons::kBox : it->second;
}

std::string kindLabel(std::string_view kind)
{
    return scene::isKnownKind(kind) ? tr("scene.kinds." + std::string(kind)) : std::string(kind);
}

const std::vector<PaletteCategory>& paletteCategories()
{
    static const std::vector<PaletteCategory> categories = {
        {"text", {"label", "textarea", "table"}},
        {"indicators", {"bar", "arc", "led", "spinner", "chart", "scale"}},
        {"inputs", {"button", "list", "roller", "dropdown", "slider", "checkbox", "switch"}},
        {"containers", {"panel", "scrollbox", "tabview"}},
        {"media", {"image", "qrcode"}},
    };
    return categories;
}

// ── Dock space ───────────────────────────────────────────────────────────────────────────────

void SceneEditor::drawParts(const std::string& id)
{
    SceneEditorState& state = m_ui.sceneState();
    const ImGuiID dockspace = ImGui::GetID(("scenedock-" + id).c_str());
    ImGuiWindowClass parts;
    parts.ClassId = dockspace;
    parts.DockingAllowUnclassed = false;
    parts.DockNodeFlagsOverrideSet = ImGuiDockNodeFlags_NoWindowMenuButton | ImGuiDockNodeFlags_NoCloseButton;
    const ImVec2 size{std::max(ImGui::GetContentRegionAvail().x, 1.0f), std::max(ImGui::GetContentRegionAvail().y, 1.0f)};
    if (!ImGui::DockBuilderGetNode(dockspace) || m_dockBuilt != state.layoutVersion())
        buildDock(dockspace, size);
    const ImVec2 start = ImGui::GetCursorScreenPos();
    ImGui::DockSpace(dockspace, size, ImGuiDockNodeFlags_PassthruCentralNode | ImGuiDockNodeFlags_NoDockingOverCentralNode, &parts);

    // The stage where nothing is docked.
    if (const ImGuiDockNode* central = ImGui::DockBuilderGetCentralNode(dockspace))
    {
        ImGui::SetCursorScreenPos(central->Pos);
        // The simulation has the hub's buttons and the events below the stage.
        const float bar = m_preview ? ImGui::GetFrameHeight() * 4.4f + ImGui::GetStyle().ItemSpacing.y * 3 : 0;
        ImGui::BeginChild("stagearea", {central->Size.x, std::max(1.0f, central->Size.y - bar)}, ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNavInputs);
        m_view.draw({.editing = !m_preview, .live = m_preview, .overlay = [this](const SceneView::Stage& stage) { drawStage(stage); }});
        ImGui::EndChild();
        if (m_preview)
        {
            ImGui::SetCursorScreenPos({central->Pos.x, central->Pos.y + central->Size.y - bar});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(8), px(6)});
            ImGui::BeginChild("buttons", {central->Size.x, bar}, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoNavInputs);
            m_stageFocused = m_stageFocused || ImGui::IsWindowFocused();
            drawButtons();
            ImGui::EndChild();
            ImGui::PopStyleVar();
        }
    }
    ImGui::SetCursorScreenPos({start.x, start.y + size.y});
    ImGui::Dummy({0, 0});

    bool focused = m_stageFocused;
    for (const std::string& part : SceneEditorState::parts())
    {
        if (!state.isOpen(part))
            continue;
        ImGui::SetNextWindowClass(&parts);
        bool open = true;
        const std::string name = partWindow(part, id);
        // The outline's arrow keys move widgets, not the keyboard focus.
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoFocusOnAppearing | (part == "outline" ? ImGuiWindowFlags_NoNavInputs : 0);
        if (ImGui::Begin(name.c_str(), &open, flags))
        {
            focused = focused || ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
            if (m_preview)
                helpText(tr("sceneEditor.editModeOnly"));
            else if (part == "outline")
                drawOutline();
            else if (part == "palette")
                drawPalette();
            else
                drawProperties();
        }
        ImGui::End();
        if (!open)
            state.setOpen(part, false);
    }
    m_focused = focused;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
        readDock(dockspace);
    handleKeys();
}

void SceneEditor::buildDock(unsigned dockspace, ImVec2 size)
{
    SceneEditorState& state = m_ui.sceneState();
    const SceneEditorState::Layout& layout = state.layout();
    ImGui::DockBuilderRemoveNode(dockspace);
    ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspace, size);
    ImGuiID centre = dockspace;
    float room = size.x;
    const auto column = [&](const SceneEditorState::Column& c, ImGuiDir side) {
        std::vector<std::vector<std::string>> groups;
        std::vector<float> shares;
        for (std::size_t i = 0; i < c.groups.size(); ++i)
        {
            std::vector<std::string> open;
            for (const std::string& part : c.groups[i])
                if (!layout.closed.contains(part))
                    open.push_back(part);
            if (!open.empty())
            {
                groups.push_back(std::move(open));
                shares.push_back(i < c.shares.size() ? c.shares[i] : 1.0f);
            }
        }
        if (groups.empty())
            return;
        const float ratio = std::clamp(px(c.width) / std::max(room, 1.0f), 0.1f, 0.45f);
        ImGuiID node = ImGui::DockBuilderSplitNode(centre, side, ratio, nullptr, &centre);
        room *= 1 - ratio;
        float rest = 0;
        for (const float s : shares)
            rest += s;
        for (std::size_t i = 0; i < groups.size(); ++i)
        {
            ImGuiID here = node;
            if (i + 1 < groups.size())
            {
                here = ImGui::DockBuilderSplitNode(node, ImGuiDir_Up, std::clamp(shares[i] / std::max(rest, 0.01f), 0.05f, 0.95f), nullptr, &node);
                rest -= shares[i];
            }
            for (const std::string& part : groups[i])
                ImGui::DockBuilderDockWindow(partWindow(part, m_documentId).c_str(), here);
        }
    };
    column(layout.left, ImGuiDir_Left);
    column(layout.right, ImGuiDir_Right);
    ImGui::DockBuilderFinish(dockspace);
    m_dockBuilt = state.layoutVersion();
    // The arrangement just built is not a change of the user's.
    m_dockSignature.clear();
}

void SceneEditor::readDock(unsigned dockspace)
{
    const ImGuiDockNode* root = ImGui::DockBuilderGetNode(dockspace);
    const ImGuiDockNode* central = ImGui::DockBuilderGetCentralNode(dockspace);
    if (!root || !central)
        return;
    SceneEditorState& state = m_ui.sceneState();
    struct Placed
    {
        std::string part;
        const ImGuiDockNode* node;
    };
    std::vector<Placed> placed;
    std::string signature;
    for (const std::string& part : SceneEditorState::parts())
    {
        if (!state.isOpen(part))
            continue;
        const ImGuiWindow* window = ImGui::FindWindowByName(partWindow(part, m_documentId).c_str());
        if (!window || !window->DockNode || window->DockNode->HostWindow == nullptr)
            continue;
        placed.push_back({part, window->DockNode});
        const ImGuiDockNode* n = window->DockNode;
        signature += part + ":" + std::to_string(n->ID) + ":" + std::to_string(static_cast<int>(n->Pos.x)) + "," + std::to_string(static_cast<int>(n->Pos.y)) +
                     "," + std::to_string(static_cast<int>(n->Size.x)) + "," + std::to_string(static_cast<int>(n->Size.y)) + ";";
    }
    if (placed.empty() || signature == m_dockSignature)
        return;
    const bool first = m_dockSignature.empty();
    m_dockSignature = signature;
    if (first)
        return; // just built

    SceneEditorState::Layout layout;
    layout.closed = state.layout().closed;
    const float scaleBy = std::max(scale(), 0.01f);
    std::map<const ImGuiDockNode*, std::vector<std::string>> byNode;
    for (const Placed& p : placed)
        byNode[p.node].push_back(p.part);
    struct Group
    {
        float y;
        float height;
        std::vector<std::string> parts;
    };
    std::vector<Group> left, right;
    for (auto& [node, partsHere] : byNode)
    {
        // Tabs in the order the node shows them.
        std::vector<std::string> ordered;
        for (const ImGuiWindow* w : node->Windows)
            for (const std::string& part : partsHere)
                if (w->Name == partWindow(part, m_documentId))
                    ordered.push_back(part);
        const bool isLeft = node->Pos.x + node->Size.x / 2 < central->Pos.x;
        (isLeft ? left : right).push_back({node->Pos.y, node->Size.y, std::move(ordered)});
    }
    const auto column = [&](std::vector<Group>& groups, float width) {
        SceneEditorState::Column c;
        c.width = rounded(width / scaleBy, 1);
        std::ranges::sort(groups, {}, &Group::y);
        float total = 0;
        for (const Group& g : groups)
            total += g.height;
        for (Group& g : groups)
        {
            c.groups.push_back(std::move(g.parts));
            c.shares.push_back(rounded(g.height / std::max(total, 1.0f), 0.01f));
        }
        return c;
    };
    layout.left = column(left, central->Pos.x - root->Pos.x);
    layout.right = column(right, root->Pos.x + root->Size.x - central->Pos.x - central->Size.x);
    // Closed parts come back where they were.
    for (const std::string& part : layout.closed)
        for (const auto* old : {&state.layout().left, &state.layout().right})
            for (const auto& group : old->groups)
                if (std::ranges::find(group, part) != group.end())
                {
                    SceneEditorState::Column& c = old == &state.layout().left ? layout.left : layout.right;
                    c.groups.push_back({part});
                    c.shares.push_back(0.3f);
                }
    if (layout.left.groups.empty())
        layout.left.width = state.layout().left.width;
    if (layout.right.groups.empty())
        layout.right.width = state.layout().right.width;
    state.setLayout(std::move(layout));
    m_dockBuilt = state.layoutVersion();
}

// ── Outline ──────────────────────────────────────────────────────────────────────────────────

void SceneEditor::drawOutline()
{
    if (!m_doc)
        return;
    // A copy: a change below replaces the scene, the rows point into this one.
    const SceneDoc doc = *m_doc;
    SceneEditorState& state = m_ui.sceneState();
    const ImGuiIO& io = ImGui::GetIO();
    const float row = ImGui::GetFrameHeight();
    const float indent = px(14);

    // The rows shown, in order (for Shift ranges).
    struct Row
    {
        const SceneWidget* w;
        int depth;
    };
    std::vector<Row> rows;
    std::set<std::string> visited;
    const std::function<void(const std::optional<std::string>&, int)> visit = [&](const std::optional<std::string>& parent, int depth) {
        if (parent && !visited.insert(*parent).second)
            return;
        for (const SceneWidget& w : doc.widgets)
            if (w.parent() == parent)
            {
                rows.push_back({&w, depth});
                if (scene::isContainer(w.kind()) && !m_collapsed.contains(w.uid()))
                    visit(w.uid(), depth + 1);
            }
    };
    if (!m_sceneCollapsed)
        visit(std::nullopt, 1);

    const auto drop = [&](const scene::TreeDrop& where) {
        if (ImGui::BeginDragDropTarget())
        {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("B2OP_SCENE_WIDGET", ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect))
            {
                const std::string uid(static_cast<const char*>(payload->Data), static_cast<std::size_t>(payload->DataSize));
                if (scene::canDrop(doc, uid, where) && !m_readOnly)
                {
                    const ImRect r(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
                    ImDrawList& d = *ImGui::GetWindowDrawList();
                    if (where.at == scene::TreeDrop::At::Into)
                        d.AddRect(r.Min, r.Max, palette().accent, 0, px(1));
                    else
                    {
                        const float y = where.at == scene::TreeDrop::At::Before ? r.Min.y : r.Max.y;
                        d.AddLine({r.Min.x, y}, {r.Max.x, y}, palette().accent, px(2));
                    }
                    if (payload->IsDelivery())
                        if (auto next = scene::moveWidget(doc, uid, where))
                        {
                            commit(std::move(*next));
                            m_selection = {uid};
                        }
                }
            }
            ImGui::EndDragDropTarget();
        }
    };

    // The scene itself.
    {
        ImGui::PushID("scene");
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (ImGui::Selectable("##row", m_selection.empty(), ImGuiSelectableFlags_None, {0, row}))
            m_selection.clear();
        drop({scene::TreeDrop::At::Into, ""});
        ImDrawList& d = *ImGui::GetWindowDrawList();
        const float textY = at.y + (row - ImGui::GetFontSize()) / 2;
        if (!doc.widgets.empty())
        {
            ImGui::SetCursorScreenPos({at.x, at.y});
            if (ImGui::InvisibleButton("twisty", {indent, row}))
                m_sceneCollapsed = !m_sceneCollapsed;
            d.AddText({at.x + px(2), textY}, palette().dimText, m_sceneCollapsed ? icons::kChevronRight : icons::kChevronDown);
        }
        d.AddText(fonts().bold, ImGui::GetFontSize(), {at.x + indent + px(2), textY}, palette().text, tr("sceneEditor.scene").c_str());
        ImGui::SetCursorScreenPos(at);
        ImGui::Dummy({1, row});
        ImGui::PopID();
    }
    if (!m_sceneCollapsed && rows.empty())
    {
        ImGui::Indent(indent * 2);
        ImGui::TextDisabled("%s", tr("sceneEditor.noWidgets").c_str());
        ImGui::Unindent(indent * 2);
    }

    for (std::size_t i = 0; i < rows.size(); ++i)
    {
        const SceneWidget& w = *rows[i].w;
        const std::string uid = w.uid();
        ImGui::PushID(uid.c_str());
        const bool selected = m_selection.contains(uid);
        const bool hiddenHere = state.hidden(m_stateKey).contains(uid);
        const bool locked = state.locked(m_stateKey).contains(uid);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const float x0 = at.x + indent * static_cast<float>(rows[i].depth);
        ImDrawList& d = *ImGui::GetWindowDrawList();
        const float textY = at.y + (row - ImGui::GetFontSize()) / 2;

        if (m_renaming == uid)
        {
            ImGui::SetCursorScreenPos({x0, at.y});
            ImGui::SetNextItemWidth(std::max(px(60), at.x + width - x0));
            if (m_focusRename)
            {
                ImGui::SetKeyboardFocusHere();
                m_focusRename = false;
            }
            const bool enter = ImGui::InputText("##rename", &m_renameDraft, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
            const std::string name = std::string(base::trim(m_renameDraft));
            m_renameError = name == w.name() ? std::string() : scene::nameProblem(name, doc, uid, w.kind());
            if (!m_renameError.empty())
                tooltip(m_renameError);
            if (ImGui::IsKeyPressed(ImGuiKey_Escape))
                m_renaming.clear();
            else if (enter || ImGui::IsItemDeactivated())
            {
                if (m_renameError.empty() && name != w.name())
                    renameWidget(uid, name);
                m_renaming.clear();
            }
            ImGui::PopID();
            continue;
        }

        ImGui::SetNextItemAllowOverlap();
        const bool clicked = ImGui::Selectable("##row", selected, ImGuiSelectableFlags_AllowDoubleClick, {0, row});
        const bool rowHovered = ImGui::IsItemHovered();
        if (clicked)
        {
            if (io.KeyShift && !m_outlineAnchor.empty())
            {
                const auto anchor = std::ranges::find_if(rows, [&](const Row& r) { return r.w->uid() == m_outlineAnchor; });
                if (anchor != rows.end())
                {
                    const std::size_t a = static_cast<std::size_t>(anchor - rows.begin());
                    if (!io.KeyCtrl)
                        m_selection.clear();
                    for (std::size_t k = std::min(a, i); k <= std::max(a, i); ++k)
                        m_selection.insert(rows[k].w->uid());
                }
            }
            else if (io.KeyCtrl)
            {
                if (!m_selection.erase(uid))
                    m_selection.insert(uid);
                m_outlineAnchor = uid;
            }
            else
            {
                m_selection = {uid};
                m_outlineAnchor = uid;
            }
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !m_readOnly)
            {
                m_renaming = uid;
                m_renameDraft = w.name();
                m_focusRename = true;
            }
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
        {
            if (!selected)
                m_selection = {uid};
            ImGui::OpenPopup("stagemenu");
        }
        if (!m_readOnly && ImGui::BeginDragDropSource())
        {
            ImGui::SetDragDropPayload("B2OP_SCENE_WIDGET", uid.data(), uid.size());
            ImGui::TextUnformatted(w.name().c_str());
            ImGui::EndDragDropSource();
        }
        {
            // Edges move before / after, the middle of a container moves into it.
            const float frac = (io.MousePos.y - at.y) / row;
            const bool container = scene::isContainer(w.kind());
            scene::TreeDrop where{frac < 0.5f ? scene::TreeDrop::At::Before : scene::TreeDrop::At::After, uid};
            if (container && frac >= 0.25f && frac <= 0.75f)
                where = {scene::TreeDrop::At::Into, uid};
            else if (container)
                where.at = frac < 0.25f ? scene::TreeDrop::At::Before : scene::TreeDrop::At::After;
            drop(where);
        }

        // Twisty, icon, name, kind and marks over the row.
        const bool hasKids = scene::isContainer(w.kind()) && std::ranges::any_of(doc.widgets, [&](const SceneWidget& o) { return o.parent() == uid; });
        if (hasKids)
        {
            ImGui::SetCursorScreenPos({x0 - indent, at.y});
            if (ImGui::InvisibleButton("twisty", {indent, row}))
            {
                if (!m_collapsed.erase(uid))
                    m_collapsed.insert(uid);
            }
            d.AddText({x0 - indent + px(2), textY}, palette().dimText, m_collapsed.contains(uid) ? icons::kChevronRight : icons::kChevronDown);
        }
        const float dim = hiddenHere || w.truthy("hidden") ? 0.5f : 1.0f;
        d.AddText({x0, textY}, withAlpha(palette().dimText, dim), kindIcon(w.kind()));
        float x = x0 + ImGui::GetFontSize() + px(4);
        d.AddText({x, textY}, withAlpha(palette().text, dim), w.name().c_str());
        x += ImGui::CalcTextSize(w.name().c_str()).x + px(6);
        std::string detail = kindLabel(w.kind());
        if (!scene::isKnownKind(w.kind()))
            detail = tr("desktop.scene.unknownKind", {{"kind", w.kind()}});
        if (w.has("tab"))
            if (const SceneWidget* p = w.parent() ? doc.find(*w.parent()) : nullptr; p && p->kind() == "tabview")
                detail += tr("sceneEditor.tabSuffix", {{"n", static_cast<int>(w.numberOr("tab", 0)) + 1}});
        if (scene::isKnownKind(w.kind()) && scene::isOutside(doc, w))
        {
            const std::string off = tr("sceneEditor.offScreen");
            d.AddText({x, textY}, palette().danger, off.c_str());
            if (rowHovered && io.MousePos.x >= x && io.MousePos.x <= x + ImGui::CalcTextSize(off.c_str()).x)
                tooltip(tr("sceneEditor.offScreenTitle"));
            x += ImGui::CalcTextSize(off.c_str()).x + px(6);
        }
        d.AddText({x, textY}, palette().dimText, detail.c_str());

        // At the right: move back / forward (selected), hide and lock in the editor.
        const float button = row;
        float right = at.x + width;
        const auto mark = [&](const char* id, const char* icon, bool on, const std::string& tip) {
            right -= button;
            if (!(on || rowHovered || selected))
                return false;
            ImGui::SetCursorScreenPos({right, at.y});
            const bool pressed = ImGui::InvisibleButton(id, {button, row});
            const bool hover = ImGui::IsItemHovered();
            if (hover)
                tooltip(tip);
            d.AddText({right + (button - ImGui::GetFontSize()) / 2, textY}, on || hover ? palette().text : palette().dimText, icon);
            return pressed;
        };
        if (mark("lock", locked ? icons::kLock : icons::kLockOpen, locked, tr(locked ? "desktop.scene.unlock" : "desktop.scene.lock")))
            state.setLocked(m_stateKey, uid, !locked);
        if (mark("eye", hiddenHere ? icons::kEyeOff : icons::kEye, hiddenHere, tr(hiddenHere ? "desktop.scene.showHere" : "desktop.scene.hideHere")))
            state.setHidden(m_stateKey, uid, !hiddenHere);
        if (selected && m_selection.size() == 1 && !m_readOnly)
        {
            if (mark("down", icons::kArrowDown, false, tr("sceneEditor.moveForward")))
                if (auto next = scene::moveZ(doc, uid, 1))
                    commit(std::move(*next));
            if (mark("up", icons::kArrowUp, false, tr("sceneEditor.moveBack")))
                if (auto next = scene::moveZ(doc, uid, -1))
                    commit(std::move(*next));
        }
        ImGui::SetCursorScreenPos(at);
        ImGui::Dummy({1, row});
        ImGui::PopID();
    }

    // F2 renames the selected widget.
    if (ImGui::IsWindowFocused() && m_selection.size() == 1 && ImGui::IsKeyPressed(ImGuiKey_F2) && !m_readOnly)
        if (const SceneWidget* w = doc.find(*m_selection.begin()))
        {
            m_renaming = w->uid();
            m_renameDraft = w->name();
            m_focusRename = true;
        }
    // The empty room below: the end of the screen's widgets.
    const ImVec2 rest = ImGui::GetContentRegionAvail();
    if (rest.y > 1)
    {
        ImGui::InvisibleButton("rest", {std::max(rest.x, 1.0f), rest.y});
        if (ImGui::IsItemClicked())
            m_selection.clear();
        drop({scene::TreeDrop::At::Into, ""});
    }
    contextMenu();
}

// ── Palette ──────────────────────────────────────────────────────────────────────────────────

void SceneEditor::drawPalette()
{
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    // The drawing tools first: pick one, then draw on the screen.
    {
        sectionTitle(tr("sceneEditor.draw"));
        static const std::array<std::pair<const char*, const char*>, 6> tools = {{{"line", icons::kSlash},
                                                                                   {"polyline", icons::kSpline},
                                                                                   {"pen", icons::kPenLine},
                                                                                   {"rect", icons::kSquare},
                                                                                   {"ellipse", icons::kCircle},
                                                                                   {"arcline", icons::kRainbow}}};
        float lineLeft = ImGui::GetContentRegionAvail().x;
        bool firstInLine = true;
        for (const auto& [tool, icon] : tools)
        {
            const std::string label = std::string(icon) + "  " + tr(std::string("scene.draw.") + tool);
            const float w = ImGui::CalcTextSize(label.c_str()).x + ImGui::GetStyle().FramePadding.x * 2;
            if (!firstInLine && w + spacing <= lineLeft)
            {
                ImGui::SameLine();
                lineLeft -= w + spacing;
            }
            else
                lineLeft = ImGui::GetContentRegionAvail().x - w;
            firstInLine = false;
            const bool active = m_tool == tool;
            if (active)
                ImGui::PushStyleColor(ImGuiCol_Button, palette().accent);
            ImGui::BeginDisabled(m_readOnly);
            if (ImGui::Button((label + "##draw-" + tool).c_str()))
                setTool(tool);
            ImGui::EndDisabled();
            if (active)
                ImGui::PopStyleColor();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
                tooltip(tr("sceneEditor.drawHint", {{"hint", tr(std::string("scene.draw.") + tool + "Hint")}}));
        }
        ImGui::Spacing();
    }
    for (const PaletteCategory& category : paletteCategories())
    {
        sectionTitle(tr("scene.categories." + category.id));
        float lineLeft = ImGui::GetContentRegionAvail().x;
        bool firstInLine = true;
        for (const std::string& kind : category.kinds)
        {
            const std::string label = std::string(kindIcon(kind)) + "  " + (kind == "arc" ? tr("scene.arcGauge") : kindLabel(kind));
            const float w = ImGui::CalcTextSize(label.c_str()).x + ImGui::GetStyle().FramePadding.x * 2;
            if (!firstInLine && w + spacing <= lineLeft)
            {
                ImGui::SameLine();
                lineLeft -= w + spacing;
            }
            else
                lineLeft = ImGui::GetContentRegionAvail().x - w;
            firstInLine = false;
            ImGui::BeginDisabled(m_readOnly);
            if (ImGui::Button((label + "##" + kind).c_str()))
                addFromPalette(kind);
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
                tooltip(tr("sceneEditor.paletteHint", {{"hint", tr("scene.hints." + kind)}}));
            if (!m_readOnly && ImGui::BeginDragDropSource())
            {
                ImGui::SetDragDropPayload("B2OP_SCENE_KIND", kind.data(), kind.size());
                ImGui::TextUnformatted(label.c_str());
                ImGui::EndDragDropSource();
            }
        }
        ImGui::Spacing();
    }
}

} // namespace b2op::ui
