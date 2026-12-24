#include "RemoteEditor.h"
#include "RemoteWidgets.h"

#include "projects/ProjectUi.h"

#include "base/JsValue.h"
#include "base/Strings.h"
#include "i18n/Translations.h"
#include "project/Workbench.h"
#include "scene/Edit.h"
#include "settings/Schema.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/Widgets.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>

namespace b2op::ui
{

using base::Json;
using i18n::tr;
using remote::Layout;
using remote::Vec;
using remote::Widget;

namespace
{

float distance(ImVec2 a, ImVec2 b)
{
    return std::hypot(a.x - b.x, a.y - b.y);
}

/// The canvas hint without its markup.
std::string plainText(std::string text)
{
    for (const std::string_view tag : {"<code>", "</code>", "<b>", "</b>"})
        for (std::size_t at = text.find(tag); at != std::string::npos; at = text.find(tag))
            text.erase(at, tag.size());
    for (const auto& [entity, character] : {std::pair{"&lt;", "<"}, std::pair{"&gt;", ">"}, std::pair{"&amp;", "&"}})
        for (std::size_t at = text.find(entity); at != std::string::npos; at = text.find(entity))
            text.replace(at, std::string_view(entity).size(), character);
    return text;
}

void dashedRect(ImDrawList& draw, ImVec2 a, ImVec2 b, ImU32 colour, float thickness, float dash)
{
    const std::array<ImVec2, 4> c = {a, ImVec2{b.x, a.y}, b, ImVec2{a.x, b.y}};
    for (std::size_t i = 0; i < 4; ++i)
    {
        const ImVec2 p = c[i];
        const ImVec2 q = c[(i + 1) % 4];
        const float length = distance(p, q);
        for (float t = 0; t < length; t += 2 * dash)
        {
            const float u = std::min(length, t + dash);
            draw.AddLine({p.x + (q.x - p.x) * t / length, p.y + (q.y - p.y) * t / length}, {p.x + (q.x - p.x) * u / length, p.y + (q.y - p.y) * u / length},
                         colour, thickness);
        }
    }
}

} // namespace

RemoteEditor::RemoteEditor(ProjectUi& ui, std::string documentId) : m_ui(ui), m_documentId(std::move(documentId))
{
    m_view.setWindowFlags(ImGuiWindowFlags_NoNavInputs);
}

RemoteEditor::~RemoteEditor()
{
    // Closed while a control is held (a key, say): it must not stay pressed on the hub.
    if (isLive() && (m_grip || m_heldKey))
        releaseControls();
}

const std::vector<std::string>& RemoteEditor::parts()
{
    static const std::vector<std::string> ids = {"palette", "properties"};
    return ids;
}

SceneEditorState::Layout RemoteEditor::defaultLayout()
{
    SceneEditorState::Layout l;
    l.left.groups = {{"palette"}};
    l.left.shares = {1};
    l.left.width = 200;
    l.right.groups = {{"properties"}};
    l.right.shares = {1};
    l.right.width = 270;
    return l;
}

// ── The file ─────────────────────────────────────────────────────────────────────────────────

void RemoteEditor::sync(const project::OpenProject& open, const project::ProjectFile& file, const std::string& path)
{
    m_project = open.id();
    m_readOnly = open.isReadOnly();
    if (path != m_path)
    {
        m_path = path;
        m_stateKey = SceneEditorState::key(open.folder(), path);
        m_content = file.content + "\n"; // never equal: read below
        m_haveBounds = false;
    }
    if (file.content != m_content)
    {
        m_content = file.content;
        base::Result<Layout> parsed = remote::parseLayout(m_content);
        if (parsed)
        {
            m_layout = std::move(*parsed);
            m_error.clear();
            std::erase_if(m_selection, [&](const std::string& uid) { return m_layout->find(uid) == nullptr; });
        }
        else
        {
            m_layout.reset();
            m_error = tr(parsed.error());
            m_selection.clear();
        }
        // A change from elsewhere ends a drag.
        m_drag = Drag::None;
        m_dragLayout.reset();
    }
    if (open.revision() != m_symbolsRevision)
    {
        m_symbolsRevision = open.revision();
        m_symbols = remote::projectSymbols(open.project().files);
        m_conflicts = remote::symbolConflicts(m_symbols);
    }
}

void RemoteEditor::commit(Layout next, const std::optional<std::string>& coalesce)
{
    if (m_readOnly || !m_layout)
        return;
    std::string content = remote::serializeLayout(next);
    if (content == m_content)
        return;
    m_ui.remoteState().history(m_stateKey).record({m_content, m_selection}, coalesce);
    m_ui.bench().setContent(m_project, m_path, content);
    m_content = std::move(content);
    m_layout = std::move(next);
    std::erase_if(m_selection, [&](const std::string& uid) { return m_layout->find(uid) == nullptr; });
    // Names and ids of the project, for what comes next in this frame.
    if (const project::OpenProject* open = m_ui.bench().find(m_project))
    {
        m_symbols = remote::projectSymbols(open->project().files);
        m_conflicts = remote::symbolConflicts(m_symbols);
        m_symbolsRevision = open->revision();
    }
}

void RemoteEditor::update(const std::string& uid, const Json& patch)
{
    if (!m_layout || !m_layout->find(uid))
        return;
    Layout next = *m_layout;
    *next.find(uid) = remote::patched(*next.find(uid), patch);
    std::string key = uid + ":";
    for (const auto& [k, v] : patch.items())
        key += k + ",";
    commit(std::move(next), key);
}

bool RemoteEditor::canUndo() const
{
    return !m_readOnly && m_ui.remoteState().history(m_stateKey).canUndo();
}

bool RemoteEditor::canRedo() const
{
    return !m_readOnly && m_ui.remoteState().history(m_stateKey).canRedo();
}

void RemoteEditor::undo()
{
    if (m_readOnly || m_drag != Drag::None)
        return;
    if (auto snapshot = m_ui.remoteState().history(m_stateKey).undo({m_content, m_selection}))
    {
        m_ui.bench().setContent(m_project, m_path, snapshot->content);
        m_selection = std::move(snapshot->selection);
    }
}

void RemoteEditor::redo()
{
    if (m_readOnly || m_drag != Drag::None)
        return;
    if (auto snapshot = m_ui.remoteState().history(m_stateKey).redo({m_content, m_selection}))
    {
        m_ui.bench().setContent(m_project, m_path, snapshot->content);
        m_selection = std::move(snapshot->selection);
    }
}

void RemoteEditor::deleteSelected()
{
    if (!m_layout || m_selection.empty())
        return;
    Layout next = *m_layout;
    std::erase_if(next.widgets, [&](const Widget& w) { return m_selection.contains(w.uid()); });
    m_selection.clear();
    commit(std::move(next));
}

void RemoteEditor::copySelected()
{
    if (m_layout && !m_selection.empty())
        ImGui::SetClipboardText(remote::copyWidgets(*m_layout, m_selection).c_str());
}

void RemoteEditor::cutSelected()
{
    copySelected();
    deleteSelected();
}

void RemoteEditor::paste()
{
    const char* text = ImGui::GetClipboardText();
    if (!m_layout || !text || m_readOnly)
        return;
    const auto widgets = remote::parseWidgets(text);
    if (!widgets)
        return;
    Layout next = *m_layout;
    const std::vector<std::string> added = remote::pasteWidgets(next, *widgets, m_symbols, m_path);
    commit(std::move(next));
    m_selection = {added.begin(), added.end()};
}

void RemoteEditor::duplicateSelected()
{
    if (!m_layout || m_selection.empty() || m_readOnly)
        return;
    std::vector<Widget> copies;
    for (const Widget& w : m_layout->widgets)
        if (m_selection.contains(w.uid()))
            copies.push_back(w);
    Layout next = *m_layout;
    const std::vector<std::string> added = remote::pasteWidgets(next, copies, m_symbols, m_path);
    commit(std::move(next));
    m_selection = {added.begin(), added.end()};
}

void RemoteEditor::nudgeSelected(double dx, double dy)
{
    if (m_layout && !m_selection.empty())
        commit(remote::moved(*m_layout, m_selection, dx, dy), "nudge");
}

void RemoteEditor::alignSelected(remote::Align align)
{
    if (m_layout && m_selection.size() > 1)
        commit(remote::aligned(*m_layout, m_selection, align));
}

void RemoteEditor::addFromPalette(const std::string& kind)
{
    if (!m_layout)
        return;
    const Vec spot = remote::addSpot(*m_layout);
    addAt(kind, spot.x, spot.y);
}

void RemoteEditor::addAt(const std::string& kind, double x, double y)
{
    if (!m_layout || m_readOnly || !remote::isKnownKind(kind))
        return;
    Layout next = *m_layout;
    Widget w = remote::makeWidget(kind, x, y, m_symbols);
    const std::string uid = w.uid();
    next.widgets.push_back(std::move(w));
    commit(std::move(next));
    m_selection = {uid};
}

void RemoteEditor::fit()
{
    if (!m_layout || m_layout->widgets.empty())
    {
        m_view.zoomTo(1);
        return;
    }
    Vec extent;
    if (std::optional<Layout> moved = remote::fitted(*m_layout, &extent); moved && !m_readOnly)
    {
        commit(std::move(*moved));
        // The area starts at 0, 0 again; the fit sets the scroll itself.
        m_haveBounds = false;
    }
    m_pendingFit = extent;
}

void RemoteEditor::setFiles(std::vector<std::string> files)
{
    if (!m_layout)
        return;
    Layout next = *m_layout;
    next.files = std::move(files);
    commit(std::move(next));
}

bool RemoteEditor::hasConflict(const Widget& w) const
{
    return std::ranges::any_of(remote::widgetSymbols(w, m_path), [&](const remote::Symbol& s) { return remote::conflicted(m_conflicts, s); });
}

// ── Drawing ──────────────────────────────────────────────────────────────────────────────────

float RemoteEditor::toolbarWidth()
{
    return 6 * iconButtonWidth() + 8 * ImGui::GetStyle().ItemSpacing.x + px(16);
}

void RemoteEditor::drawToolbar()
{
    followSessions();
    const bool live = isLive();
    if (iconButton("edit", icons::kPencil, tr(live ? "remote.editLive" : "remote.editMode"), {.enabled = !live, .active = !isShowing()}))
        setPreview(false);
    ImGui::SameLine();
    if (iconButton("preview", icons::kEye, tr("remote.previewTitle"), {.enabled = m_layout.has_value() && !live, .active = m_preview}))
        setPreview(true);
    ImGui::SameLine();
    toolbarSeparator();
    ImGui::SameLine();
    if (iconButton("undo", icons::kUndo2, tr("components.undo"), {.enabled = canUndo() && !isShowing()}))
        undo();
    ImGui::SameLine();
    if (iconButton("redo", icons::kRedo2, tr("components.redo"), {.enabled = canRedo() && !isShowing()}))
        redo();
    ImGui::SameLine();
    toolbarSeparator();
    SceneEditorState& state = m_ui.remoteState();
    const struct
    {
        const char* id;
        const char* icon;
    } list[] = {{"palette", icons::kShapes}, {"properties", icons::kSlidersHorizontal}};
    for (const auto& part : list)
    {
        ImGui::SameLine();
        const bool open = state.isOpen(part.id);
        if (iconButton(part.id, part.icon, tr(std::string("desktop.remote.parts.") + part.id), {.active = open}))
            state.setOpen(part.id, !open);
    }
    ImGui::SameLine();
    toolbarSeparator();
    drawStatus();
}

void RemoteEditor::drawStatus()
{
    // With several hubs live: whose controller is shown.
    if (m_liveKeys.size() > 1)
        for (const std::string& key : m_liveKeys)
        {
            ImGui::SameLine();
            const std::string label = m_ui.devices().label(key);
            const bool shown = key == m_shownKey;
            ImGui::PushID(key.c_str());
            ImGui::PushStyleColor(ImGuiCol_Button, shown ? palette().activeBg : 0);
            ImGui::PushStyleColor(ImGuiCol_Text, shown ? palette().text : palette().dimText);
            if (ImGui::Button(label.c_str()))
                showHub(key);
            ImGui::PopStyleColor(2);
            tooltip(tr("remote.controlsOf", {{"device", label}}));
            ImGui::PopID();
        }
    const std::string status = isLive() ? tr(m_phase == remote::Phase::Starting ? "remote.status.starting" : "remote.status.running")
                               : m_preview                         ? tr("remote.status.preview")
                               : m_ui.devices().sessions().empty() ? tr("remote.status.editNoHub")
                                                                   : tr("remote.status.edit");
    const ImU32 colour = isLive() ? palette().okText : palette().dimText;
    ImGui::SameLine();
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, isLive() ? palette().okText : palette().accent);
    ImGui::TextUnformatted(icons::kGamepad2);
    ImGui::PopStyleColor();
    tooltip(status);
    // The words when they fit before the zoom controls.
    const float room = ImGui::GetContentRegionAvail().x - zoomControlsWidth() - spacing * 3;
    if (ImGui::CalcTextSize(status.c_str()).x <= room)
    {
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, colour);
        ImGui::TextUnformatted(status.c_str());
        ImGui::PopStyleColor();
    }
}

float RemoteEditor::zoomControlsWidth()
{
    return ui::zoomControlsWidth();
}

void RemoteEditor::drawZoomControls()
{
    if (zoomControls(m_view, tr("remote.fit").c_str()))
        fit();
}

void RemoteEditor::draw(const project::OpenProject& open, const project::ProjectFile& file, const std::string& path)
{
    sync(open, file, path);
    followSessions();
    if (!m_layout)
    {
        // A file that does not read: why, and a way out.
        ImGui::Dummy({0, px(12)});
        ImGui::Indent(px(16));
        ImGui::PushStyleColor(ImGuiCol_Text, palette().danger);
        ImGui::TextWrapped("%s", tr("desktop.remote.cannotRead", {{"name", path}}).c_str());
        ImGui::PopStyleColor();
        helpText(m_error);
        ImGui::Dummy({0, px(6)});
        if (!m_readOnly && button(tr("remote.replaceEmpty")))
            m_ui.bench().setContent(m_project, m_path, remote::serializeLayout(remote::emptyLayout()));
        ImGui::Unindent(px(16));
        return;
    }
    drawParts(m_documentId);
}

ImVec2 RemoteEditor::toScreen(Vec p) const
{
    return m_view.toScreen({static_cast<float>(p.x - m_bounds.left), static_cast<float>(p.y - m_bounds.top)});
}

Vec RemoteEditor::toLayout(ImVec2 screen) const
{
    const ImVec2 c = m_view.toContent(screen);
    return {c.x + m_bounds.left, c.y + m_bounds.top};
}

void RemoteEditor::drawCanvas(ImVec2 size)
{
    // The area grows past widgets that stick out (committed ones: after a drop, not while
    // dragging). When it grows on the left or top, the view scrolls along: nothing jumps.
    const float factor = m_view.factor();
    ImVec2 view = m_view.viewSize();
    if (view.x <= 0 || view.y <= 0)
        view = size;
    const remote::Bounds b = remote::canvasBounds(m_layout->widgets, view.x / factor, view.y / factor);
    if (m_haveBounds && (b.left != m_bounds.left || b.top != m_bounds.top))
        m_view.scrollBy({static_cast<float>((m_bounds.left - b.left) * factor), static_cast<float>((m_bounds.top - b.top) * factor)});
    m_bounds = b;
    m_haveBounds = true;
    if (m_pendingFit)
    {
        m_view.fit({0, 0}, {static_cast<float>(m_pendingFit->x), static_cast<float>(m_pendingFit->y)});
        m_pendingFit.reset();
    }
    // Whole pixels, rounded down: a hair over the view's size would bring up scrollbars.
    const auto units = [&](double v) { return static_cast<float>(std::floor(v * factor + 1e-6) / factor); };
    m_view.begin("remotecanvas", {units(b.right - b.left), units(b.bottom - b.top)}, size);
    const ImGuiWindow& window = *ImGui::GetCurrentWindow();
    const ImRect inner = window.InnerRect;
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(inner.Min, inner.Max, palette().panelAltBg);

    // Dots every two grid steps, from the layout's 0, 0 (not on the finished controller).
    const float step = static_cast<float>(remote::kGrid * 2) * m_view.factor();
    if (step >= px(5) && !isShowing())
    {
        const ImVec2 zero = toScreen({0, 0});
        const float dot = std::max(1.0f, px(1));
        const ImU32 colour = palette().border;
        for (float y = zero.y + std::ceil((inner.Min.y - zero.y) / step) * step; y < inner.Max.y; y += step)
            for (float x = zero.x + std::ceil((inner.Min.x - zero.x) / step) * step; x < inner.Max.x; x += step)
                draw.AddRectFilled({std::floor(x), std::floor(y)}, {std::floor(x) + dot, std::floor(y) + dot}, colour);
    }

    ImGui::SetCursorScreenPos(inner.Min);
    // A text input's field may lie over it.
    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("##canvas", {std::max(1.0f, inner.GetWidth()), std::max(1.0f, inner.GetHeight())},
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool hovered = ImGui::IsItemHovered() && !m_view.isPanning();
    const bool active = ImGui::IsItemActive();
    m_canvasFocused = ImGui::IsWindowFocused();
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked(ImGuiMouseButton_Right))
        ImGui::SetWindowFocus();
    if (isShowing())
    {
        // While the program starts, nothing reacts yet.
        if (takesInput())
        {
            handleLive(hovered, active);
            handleFingers(inner);
        }
    }
    else
        handlePointer(hovered, active);
    drawWidgets(draw);
    if (takesInput())
        drawTextField();

    if (m_layout->widgets.empty() && !m_dragLayout)
    {
        const std::string hint = plainText(tr("remote.emptyCanvas"));
        const float f = m_view.factor();
        // Whole pixels: every size is a font of its own in the atlas.
        if (const float pixels = std::round(13 * f); pixels >= 4)
            draw.AddText(fonts().regular, pixels, toScreen({24, 24}), palette().dimText, hint.c_str(), nullptr, 360 * f);
    }
    if (!isShowing())
        contextMenu();
    m_view.end();
}

void RemoteEditor::drawWidgets(ImDrawList& draw)
{
    const Layout& now = shown();
    const float factor = m_view.factor();
    for (const Widget& w : now.widgets)
    {
        const bool selected = m_selection.contains(w.uid());
        RemoteWidgetLook look;
        if (isShowing())
        {
            look.showing = true;
            look.values = takesInput() ? values() : nullptr;
            look.indicator = indicatorValue(w);
            look.focused = w.uid() == m_focusedWidget && w.uid() != m_editingText;
            if (const auto draft = m_drafts.find(w.uid()); draft != m_drafts.end())
                look.draft = draft->second;
        }
        else
        {
            look.selected = selected;
            look.conflict = hasConflict(w);
            look.dragging = selected && m_drag == Drag::Move;
        }
        drawRemoteWidget(draw, w, toScreen({w.x() + w.w() / 2, w.y() + w.h() / 2}), factor, look);
    }
    const Widget* single = m_selection.size() == 1 ? now.find(*m_selection.begin()) : nullptr;
    if (single && !m_readOnly && !isShowing())
        drawHandles(draw, *single);
    if (m_drag == Drag::Band && ImGui::IsMouseDown(ImGuiMouseButton_Left))
    {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const ImVec2 a{std::min(m_dragStart.x, mouse.x), std::min(m_dragStart.y, mouse.y)};
        const ImVec2 c{std::max(m_dragStart.x, mouse.x), std::max(m_dragStart.y, mouse.y)};
        draw.AddRectFilled(a, c, withAlpha(palette().accent, 0.12f));
        draw.AddRect(a, c, palette().accent, 0, px(1));
    }
}

ImVec2 RemoteEditor::rotateHandle(const Widget& w) const
{
    const ImVec2 corner = toScreen(remote::fromLocal(w, {w.w(), 0}));
    const ImVec2 middle = toScreen({w.x() + w.w() / 2, w.y() + w.h() / 2});
    const float length = std::max(1.0f, distance(corner, middle));
    const float out = px(14);
    return {corner.x + (corner.x - middle.x) / length * out, corner.y + (corner.y - middle.y) / length * out};
}

RemoteEditor::Grab RemoteEditor::grabAt(const Widget& w, ImVec2 mouse) const
{
    if (distance(mouse, rotateHandle(w)) <= px(10))
        return Grab::Rotate;
    if (distance(mouse, toScreen(remote::fromLocal(w, {w.w(), w.h()}))) <= px(9))
        return Grab::Resize;
    return Grab::None;
}

void RemoteEditor::drawHandles(ImDrawList& draw, const Widget& w)
{
    const ImU32 accent = palette().accent;
    const ImVec2 corner = toScreen(remote::fromLocal(w, {w.w(), w.h()}));
    const float r = px(6);
    draw.AddRectFilled({corner.x - r, corner.y - r}, {corner.x + r, corner.y + r}, accent, px(3));
    draw.AddRect({corner.x - r, corner.y - r}, {corner.x + r, corner.y + r}, IM_COL32_WHITE, px(3), px(1));
    const ImVec2 h = rotateHandle(w);
    draw.AddCircleFilled(h, px(8), accent);
    const ImVec2 iconSize = ImGui::CalcTextSize(icons::kRotateCw);
    draw.AddText({h.x - iconSize.x / 2, h.y - iconSize.y / 2}, IM_COL32_WHITE, icons::kRotateCw);
    if (m_rotateLabel)
    {
        const std::string label = base::jsNumberToString(*m_rotateLabel) + "°";
        const ImVec2 size = ImGui::CalcTextSize(label.c_str());
        const ImVec2 at{h.x + px(12), h.y - px(10) - size.y};
        draw.AddRectFilled({at.x - px(4), at.y - px(2)}, {at.x + size.x + px(4), at.y + size.y + px(2)}, accent, px(3));
        draw.AddText(at, IM_COL32_WHITE, label.c_str());
    }
}

void RemoteEditor::handlePointer(bool hovered, bool active)
{
    const ImGuiIO& io = ImGui::GetIO();
    const float factor = m_view.factor();
    const Vec mouse = toLayout(io.MousePos);
    const Layout& now = shown();
    const Widget* hit = hovered && m_drag == Drag::None ? remote::widgetAt(now, mouse) : nullptr;
    const std::string hitId = hit ? hit->uid() : std::string();
    const Widget* single = m_selection.size() == 1 ? now.find(*m_selection.begin()) : nullptr;
    const bool editable = single && !m_readOnly;
    const Grab grab = hovered && editable && m_drag == Drag::None ? grabAt(*single, io.MousePos) : Grab::None;
    // A change below replaces the layout: only ids are kept.
    const std::string singleId = single ? single->uid() : std::string();
    if (grab == Grab::Resize)
    {
        ImGui::SetMouseCursor(remote::uprightFrame(*single).quarter % 2 ? ImGuiMouseCursor_ResizeNESW : ImGuiMouseCursor_ResizeNWSE);
        tooltip(tr("remote.resize"));
    }
    else if (grab == Grab::Rotate)
    {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        tooltip(tr("components.rotateTitle"));
    }

    // A widget from the palette: its outline under the pointer, dropped there.
    if (ImGui::BeginDragDropTarget())
    {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("B2OP_REMOTE_KIND", ImGuiDragDropFlags_AcceptNoDrawDefaultRect | ImGuiDragDropFlags_AcceptBeforeDelivery))
        {
            const std::string kind(static_cast<const char*>(payload->Data), static_cast<std::size_t>(payload->DataSize));
            const Json size = remote::defaultsFor(kind);
            const double w = size.value("w", 64.0);
            const double h = size.value("h", 48.0);
            const Vec tl{mouse.x - w / 2, mouse.y - h / 2};
            dashedRect(*ImGui::GetWindowDrawList(), toScreen({remote::snap(tl.x), remote::snap(tl.y)}), toScreen({remote::snap(tl.x) + w, remote::snap(tl.y) + h}),
                       palette().accent, px(1.5f), px(4));
            if (payload->IsDelivery() && !m_readOnly)
                addAt(kind, tl.x, tl.y);
        }
        ImGui::EndDragDropTarget();
    }

    // Press: on a handle, a widget or the empty canvas.
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !m_view.isPanning())
    {
        m_dragStart = io.MousePos;
        m_dragFrom = *m_layout;
        m_dragLayout.reset();
        const bool add = io.KeyCtrl || io.KeyShift;
        const Widget* pressedOn = grab != Grab::None ? m_dragFrom.find(singleId) : nullptr;
        if (pressedOn)
        {
            m_pressed = singleId;
            m_drag = grab == Grab::Resize ? Drag::Resize : Drag::Rotate;
            m_pivot = {mouse.x - (pressedOn->x() + pressedOn->w() / 2), mouse.y - (pressedOn->y() + pressedOn->h() / 2)};
        }
        else if (!hitId.empty())
        {
            m_pressed = hitId;
            m_pressedWasSelected = m_selection.contains(m_pressed);
            if (io.KeyCtrl && m_pressedWasSelected)
                m_selection.erase(m_pressed);
            else if (add || !m_pressedWasSelected)
            {
                if (!add)
                    m_selection.clear();
                m_selection.insert(m_pressed);
            }
            m_drag = m_selection.contains(m_pressed) && !m_readOnly ? Drag::Pending : Drag::None;
        }
        else
        {
            if (!add)
                m_selection.clear();
            m_drag = Drag::Band;
        }
    }
    if (m_view.isPanning() && m_drag != Drag::None)
    {
        m_drag = Drag::None;
        m_dragLayout.reset();
        m_rotateLabel.reset();
    }
    const double dx = (io.MousePos.x - m_dragStart.x) / factor;
    const double dy = (io.MousePos.y - m_dragStart.y) / factor;
    if (active && m_drag == Drag::Pending && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
        m_drag = Drag::Move;
    if (active && m_drag == Drag::Move)
        m_dragLayout = remote::moved(m_dragFrom, m_selection, dx, dy);
    if (active && (m_drag == Drag::Resize || m_drag == Drag::Rotate))
        if (const Widget* o = m_dragFrom.find(m_pressed))
        {
            Layout next = m_dragFrom;
            Widget& n = *next.find(m_pressed);
            if (m_drag == Drag::Resize)
                n = remote::resized(*o, dx, dy);
            else
            {
                const settings::Settings& s = m_ui.settings();
                const scene::RotateSnap snap{s.get(settings::kRotateNear), s.get(settings::kRotateFar), s.get(settings::kRotateDistance)};
                const double a = scene::dragAngle(o->angle(), {m_pivot.x, m_pivot.y}, dx, dy, 0, o->w(), o->h(), factor, snap);
                if (a != 0)
                    n.json["angle"] = base::jsonNumber(a);
                else
                    n.json.erase("angle");
                m_rotateLabel = a;
            }
            m_dragLayout = std::move(next);
        }
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && m_drag != Drag::None)
    {
        if (m_drag == Drag::Pending && m_pressedWasSelected && !io.KeyCtrl && !io.KeyShift)
            m_selection = {m_pressed};
        else if ((m_drag == Drag::Move || m_drag == Drag::Resize || m_drag == Drag::Rotate) && m_dragLayout)
        {
            Layout next = std::move(*m_dragLayout);
            m_dragLayout.reset();
            commit(std::move(next));
        }
        else if (m_drag == Drag::Band)
        {
            const float x0 = std::min(m_dragStart.x, io.MousePos.x);
            const float x1 = std::max(m_dragStart.x, io.MousePos.x);
            const float y0 = std::min(m_dragStart.y, io.MousePos.y);
            const float y1 = std::max(m_dragStart.y, io.MousePos.y);
            if (x1 - x0 > 2 || y1 - y0 > 2)
                for (const Widget& w : m_layout->widgets)
                {
                    const remote::Box box = remote::rotatedBounds(w);
                    const ImVec2 a = toScreen({box.x, box.y});
                    const ImVec2 c = toScreen({box.x + box.w, box.y + box.h});
                    if (c.x >= x0 && a.x <= x1 && c.y >= y0 && a.y <= y1)
                        m_selection.insert(w.uid());
                }
        }
        m_drag = Drag::None;
        m_dragLayout.reset();
        m_rotateLabel.reset();
    }
    // Right click: the menu of the widget under the mouse (selected first).
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
    {
        if (!hitId.empty() && !m_selection.contains(hitId))
            m_selection = {hitId};
        ImGui::OpenPopup("remotemenu");
    }
}

void RemoteEditor::contextMenu()
{
    if (!ImGui::BeginPopup("remotemenu"))
        return;
    const bool any = !m_selection.empty() && !m_readOnly;
    if (ImGui::MenuItem(tr("desktop.blocks.cut").c_str(), "Ctrl+X", false, any))
        cutSelected();
    if (ImGui::MenuItem(tr("desktop.blocks.copy").c_str(), "Ctrl+C", false, !m_selection.empty()))
        copySelected();
    if (ImGui::MenuItem(tr("desktop.blocks.paste").c_str(), "Ctrl+V", false, !m_readOnly))
        paste();
    if (ImGui::MenuItem(tr("common.duplicate").c_str(), "Ctrl+D", false, any))
        duplicateSelected();
    if (ImGui::MenuItem(tr("common.delete").c_str(), "Del", false, any))
        deleteSelected();
    if (m_selection.size() > 1 && !m_readOnly && ImGui::BeginMenu(tr("desktop.remote.align.title").c_str()))
    {
        const struct
        {
            remote::Align align;
            const char* id;
            const char* icon;
        } aligns[] = {{remote::Align::Left, "left", icons::kAlignStartVertical},  {remote::Align::Centre, "centre", icons::kAlignCenterVertical},
                      {remote::Align::Right, "right", icons::kAlignEndVertical},  {remote::Align::Top, "top", icons::kAlignStartHorizontal},
                      {remote::Align::Middle, "middle", icons::kAlignCenterHorizontal}, {remote::Align::Bottom, "bottom", icons::kAlignEndHorizontal}};
        for (const auto& a : aligns)
            if (ImGui::MenuItem((std::string(a.icon) + "  " + tr(std::string("desktop.remote.align.") + a.id)).c_str()))
                alignSelected(a.align);
        ImGui::EndMenu();
    }
    ImGui::EndPopup();
}

void RemoteEditor::handleKeys()
{
    const ImGuiIO& io = ImGui::GetIO();
    // A key being assigned is no command.
    if (!m_captureSlot.empty() || std::exchange(m_captureEnded, false))
        return;
    if (isShowing())
    {
        if (takesInput() && m_layout)
        {
            applyInputs();
            liveKeys();
        }
        else
            m_mapper.reset();
        return;
    }
    if (!m_focused || io.WantTextInput || !m_layout || m_drag != Drag::None)
        return;
    const auto chord = [](ImGuiKeyChord c) { return ImGui::IsKeyChordPressed(c, ImGuiInputFlags_Repeat, ImGuiKeyOwner_Any); };
    if (chord(ImGuiMod_Ctrl | ImGuiKey_Z))
        undo();
    else if (chord(ImGuiMod_Ctrl | ImGuiKey_Y) || chord(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z))
        redo();
    if (m_readOnly)
        return;
    if (chord(ImGuiMod_Ctrl | ImGuiKey_C))
        copySelected();
    else if (chord(ImGuiMod_Ctrl | ImGuiKey_X))
        cutSelected();
    else if (chord(ImGuiMod_Ctrl | ImGuiKey_V))
        paste();
    else if (chord(ImGuiMod_Ctrl | ImGuiKey_D))
        duplicateSelected();
    else if (chord(ImGuiMod_Ctrl | ImGuiKey_A))
    {
        m_selection.clear();
        for (const Widget& w : m_layout->widgets)
            m_selection.insert(w.uid());
    }
    else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        m_selection.clear();
    else if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false))
        deleteSelected();
    else if (!io.KeyCtrl)
    {
        const double step = io.KeyShift ? remote::kGrid * 4 : remote::kGrid;
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow))
            nudgeSelected(-step, 0);
        else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow))
            nudgeSelected(step, 0);
        else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))
            nudgeSelected(0, -step);
        else if (ImGui::IsKeyPressed(ImGuiKey_DownArrow))
            nudgeSelected(0, step);
    }
}

} // namespace b2op::ui
