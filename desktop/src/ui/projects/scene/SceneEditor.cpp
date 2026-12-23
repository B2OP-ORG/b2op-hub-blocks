#include "SceneEditor.h"

#include "projects/ProjectUi.h"

#include "i18n/Translations.h"
#include "project/Folder.h"
#include "project/Workbench.h"
#include "scene/Codegen.h"
#include "scene/Geometry.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/Widgets.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>

namespace b2op::ui
{

using i18n::tr;
using scene::SceneDoc;
using scene::SceneWidget;
using scene::Vec;

namespace
{

/// Handles of a box, clockwise from the top-left corner: where they are in it (0, ½, 1).
constexpr std::array<std::array<double, 2>, 8> kHandles = {{{0, 0}, {0.5, 0}, {1, 0}, {1, 0.5}, {1, 1}, {0.5, 1}, {0, 1}, {0, 0.5}}};

double snap(double v, double step)
{
    return std::round(v / step) * step;
}

ImVec2 toIm(const SceneView::Stage& stage, Vec p)
{
    return stage.toScreen(p);
}

/// A dashed outline (ImGui has none).
void dashedPolygon(ImDrawList& draw, const std::array<ImVec2, 4>& points, ImU32 colour, float thickness, float dash)
{
    for (std::size_t i = 0; i < 4; ++i)
    {
        const ImVec2 a = points[i];
        const ImVec2 b = points[(i + 1) % 4];
        const float length = std::hypot(b.x - a.x, b.y - a.y);
        for (float t = 0; t < length; t += 2 * dash)
        {
            const float u = std::min(length, t + dash);
            draw.AddLine({a.x + (b.x - a.x) * t / length, a.y + (b.y - a.y) * t / length},
                         {a.x + (b.x - a.x) * u / length, a.y + (b.y - a.y) * u / length}, colour, thickness);
        }
    }
}

std::array<ImVec2, 4> cornersOf(const SceneView::Stage& stage, const SceneDoc& doc, const SceneWidget& w)
{
    const std::array<Vec, 4> c = scene::screenCorners(doc, w);
    return {toIm(stage, c[0]), toIm(stage, c[1]), toIm(stage, c[2]), toIm(stage, c[3])};
}

} // namespace

SceneEditor::SceneEditor(ProjectUi& ui, std::string documentId) : m_ui(ui), m_documentId(std::move(documentId)) {}

SceneEditor::~SceneEditor() = default;

// ── The file ─────────────────────────────────────────────────────────────────────────────────

void SceneEditor::sync(const project::OpenProject& open, const project::ProjectFile& file, const std::string& path)
{
    m_project = open.id();
    m_readOnly = open.isReadOnly();
    if (path != m_path)
    {
        m_path = path;
        m_module = scene::moduleOfPath(path);
        m_stateKey = SceneEditorState::key(open.folder(), path);
        m_content.clear();
    }
    if (file.content != m_content || !m_doc)
    {
        m_content = file.content;
        const scene::SplitScene split = scene::splitSceneHeader(m_content);
        m_doc = split.doc;
        if (m_doc)
            std::erase_if(m_selection, [&](const std::string& uid) { return m_doc->find(uid) == nullptr; });
        // A change from elsewhere ends a drag.
        m_drag = Drag::None;
        m_dragDoc.reset();
    }
    // The images it shows, by content: a changed picture builds the scene again.
    if (open.revision() != m_imagesRevision && m_doc)
    {
        m_imagesRevision = open.revision();
        m_imagesKey.clear();
        for (const SceneWidget& w : m_doc->widgets)
            if (w.kind() == "image")
                if (const auto image = scene::resolveSceneSrc(m_path, w.text("src")))
                    if (const project::ProjectFile* f = open.project().file(*image))
                        m_imagesKey += *image + "=" + project::contentHash(f->content) + "\n";
    }
}

void SceneEditor::commit(SceneDoc next, const std::optional<std::string>& coalesce)
{
    if (m_readOnly)
        return;
    std::string content = scene::withSceneHeader(next, scene::sceneToPython(next, m_module));
    if (content == m_content)
        return;
    m_ui.sceneState().history(m_stateKey).record({m_content, m_selection}, coalesce);
    m_ui.bench().setContent(m_project, m_path, content);
    m_content = std::move(content);
    m_doc = std::move(next);
    std::erase_if(m_selection, [&](const std::string& uid) { return m_doc->find(uid) == nullptr; });
}

void SceneEditor::updateSelected(const std::function<base::Json(const SceneWidget&)>& patch, const std::string& coalesce)
{
    if (!m_doc)
        return;
    SceneDoc next = *m_doc;
    for (const std::string& uid : m_selection)
        if (const SceneWidget* w = next.find(uid))
            next = scene::updateWidget(next, uid, patch(*w));
    std::string key = coalesce;
    for (const std::string& uid : m_selection)
        key += ":" + uid;
    commit(std::move(next), key);
}

bool SceneEditor::canUndo() const
{
    return !m_readOnly && m_ui.sceneState().history(m_stateKey).canUndo();
}

bool SceneEditor::canRedo() const
{
    return !m_readOnly && m_ui.sceneState().history(m_stateKey).canRedo();
}

void SceneEditor::undo()
{
    if (m_readOnly || m_drag != Drag::None)
        return;
    if (auto snapshot = m_ui.sceneState().history(m_stateKey).undo({m_content, m_selection}))
    {
        m_ui.bench().setContent(m_project, m_path, snapshot->content);
        m_content.clear(); // read again
        m_selection = std::move(snapshot->selection);
    }
}

void SceneEditor::redo()
{
    if (m_readOnly || m_drag != Drag::None)
        return;
    if (auto snapshot = m_ui.sceneState().history(m_stateKey).redo({m_content, m_selection}))
    {
        m_ui.bench().setContent(m_project, m_path, snapshot->content);
        m_content.clear();
        m_selection = std::move(snapshot->selection);
    }
}

void SceneEditor::deleteSelected()
{
    if (!m_doc || m_selection.empty())
        return;
    SceneDoc next = scene::removeWidgets(*m_doc, m_selection);
    m_selection.clear();
    commit(std::move(next));
}

void SceneEditor::copySelected()
{
    if (m_doc && !m_selection.empty())
        ImGui::SetClipboardText(scene::copyWidgets(*m_doc, m_selection).c_str());
}

void SceneEditor::cutSelected()
{
    copySelected();
    deleteSelected();
}

void SceneEditor::paste()
{
    const char* text = ImGui::GetClipboardText();
    if (!m_doc || !text)
        return;
    const auto widgets = scene::parseWidgets(text);
    if (!widgets)
        return;
    // Into the selected container, else beside the selection, else on the screen.
    scene::Place target;
    const SceneWidget* first = m_selection.empty() ? nullptr : m_doc->find(*m_selection.begin());
    if (first && m_selection.size() == 1 && scene::isContainer(first->kind()))
    {
        target.parent = first->uid();
        if (first->kind() == "tabview")
            target.tab = shownTab(*first);
    }
    else if (first && first->parent())
    {
        target.parent = first->parent();
        if (const SceneWidget* p = m_doc->find(*target.parent); p && p->kind() == "tabview")
            target.tab = static_cast<int>(first->numberOr("tab", 0));
    }
    SceneDoc next = *m_doc;
    const std::vector<std::string> added = scene::pasteWidgets(next, *widgets, target);
    commit(std::move(next));
    m_selection = {added.begin(), added.end()};
}

void SceneEditor::duplicateSelected()
{
    if (!m_doc || m_selection.empty())
        return;
    const auto widgets = scene::parseWidgets(scene::copyWidgets(*m_doc, m_selection));
    if (!widgets)
        return;
    // Each beside its original.
    SceneDoc next = *m_doc;
    std::set<std::string> added;
    for (const std::string& uid : scene::outermost(*m_doc, m_selection))
    {
        const SceneWidget* w = m_doc->find(uid);
        const auto one = scene::parseWidgets(scene::copyWidgets(*m_doc, {uid}));
        scene::Place target{w->parent(), std::nullopt, 0, 0};
        if (const SceneWidget* p = target.parent ? m_doc->find(*target.parent) : nullptr; p && p->kind() == "tabview")
            target.tab = static_cast<int>(w->numberOr("tab", 0));
        for (const std::string& n : scene::pasteWidgets(next, *one, target))
            added.insert(n);
    }
    commit(std::move(next));
    m_selection = std::move(added);
}

void SceneEditor::nudgeSelected(double dx, double dy)
{
    if (!m_doc || m_selection.empty())
        return;
    std::set<std::string> movable;
    for (const std::string& uid : m_selection)
        if (!isLocked(uid))
            movable.insert(uid);
    commit(scene::nudge(*m_doc, movable, dx, dy), "nudge");
}

void SceneEditor::addFromPalette(std::string_view kind)
{
    if (!m_doc)
        return;
    SceneDoc next = *m_doc;
    const SceneWidget* selected = m_selection.size() == 1 ? next.find(*m_selection.begin()) : nullptr;
    // A tab view takes new widgets on the tab it shows.
    SceneWidget shown;
    if (selected && selected->kind() == "tabview")
    {
        shown = *selected;
        scene::setNumber(shown, "value", shownTab(*selected));
        selected = &shown;
    }
    const std::string uid = scene::addDefault(next, kind, selected);
    commit(std::move(next));
    m_selection = {uid};
}

// ── What the stage shows ─────────────────────────────────────────────────────────────────────

bool SceneEditor::isLocked(const std::string& uid) const
{
    return m_ui.sceneState().locked(m_stateKey).contains(uid);
}

bool SceneEditor::isHiddenHere(const std::string& uid) const
{
    return m_ui.sceneState().hidden(m_stateKey).contains(uid);
}

int SceneEditor::shownTab(const SceneWidget& tabview) const
{
    // The tab that holds the selection, else the one it shows.
    const SceneDoc& doc = m_dragDoc ? *m_dragDoc : *m_doc;
    for (const std::string& uid : m_selection)
    {
        std::set<std::string> seen;
        for (const SceneWidget* q = doc.find(uid); q && q->parent() && seen.insert(q->uid()).second; q = doc.find(*q->parent()))
            if (*q->parent() == tabview.uid())
                return static_cast<int>(q->numberOr("tab", 0));
    }
    return static_cast<int>(tabview.numberOr("value", 0));
}

SceneDoc SceneEditor::displayDoc() const
{
    SceneDoc doc = m_dragDoc ? *m_dragDoc : *m_doc;
    for (SceneWidget& w : doc.widgets)
    {
        if (isHiddenHere(w.uid()))
            w.json["hidden"] = true;
        else if (w.truthy("hidden"))
        {
            // Hidden on the hub: faint here, so that it can be found and changed.
            w.json.erase("hidden");
            scene::setNumber(w, "opacity", std::round(std::clamp(w.numberOr("opacity", 100), 0.0, 100.0) * 0.45));
        }
        if (w.kind() == "tabview")
            scene::setNumber(w, "value", shownTab(w));
    }
    return doc;
}

// ── Drawing ──────────────────────────────────────────────────────────────────────────────────

float SceneEditor::toolbarWidth()
{
    return 5 * iconButtonWidth() + 6 * ImGui::GetStyle().ItemSpacing.x + px(8);
}

void SceneEditor::drawToolbar(const project::OpenProject&, const project::ProjectFile&)
{
    if (iconButton("undo", icons::kUndo2, tr("components.undo"), {.enabled = canUndo()}))
        undo();
    ImGui::SameLine();
    if (iconButton("redo", icons::kRedo2, tr("components.redo"), {.enabled = canRedo()}))
        redo();
    ImGui::SameLine();
    toolbarSeparator();
    SceneEditorState& state = m_ui.sceneState();
    const struct
    {
        const char* id;
        const char* icon;
    } parts[] = {{"outline", icons::kListTree}, {"palette", icons::kShapes}, {"properties", icons::kSlidersHorizontal}};
    for (const auto& part : parts)
    {
        ImGui::SameLine();
        const bool open = state.isOpen(part.id);
        if (iconButton(part.id, part.icon, tr(std::string("desktop.scene.parts.") + part.id), {.active = open}))
            state.setOpen(part.id, !open);
    }
}

void SceneEditor::draw(const project::OpenProject& open, const project::ProjectFile& file, const std::string& path)
{
    sync(open, file, path);
    if (!m_doc)
        return;
    const project::Project& p = open.project();
    m_view.showDoc(displayDoc(), m_imagesKey, [&p, this](const std::string& src) -> std::optional<std::vector<std::uint8_t>> {
        const auto image = scene::resolveSceneSrc(m_path, src);
        const project::ProjectFile* f = image ? p.file(*image) : nullptr;
        if (!f)
            return std::nullopt;
        return std::vector<std::uint8_t>(f->content.begin(), f->content.end());
    });
    drawParts(m_documentId);
}

void SceneEditor::drawStage(const SceneView::Stage& stage)
{
    const SceneDoc& shown = m_dragDoc ? *m_dragDoc : *m_doc;
    ImDrawList& draw = *stage.draw;
    const ImGuiIO& io = ImGui::GetIO();
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    m_stageFocused = ImGui::IsWindowFocused();
    const scene::ShownTab tabOf = [this](const SceneWidget& tv) { return shownTab(tv); };
    const auto pickable = [this](const SceneWidget& w) { return scene::isKnownKind(w.kind()) && !isLocked(w.uid()) && !isHiddenHere(w.uid()); };
    const Vec mouse = stage.toScene(io.MousePos);
    const SceneWidget* hit = hovered && m_drag == Drag::None ? scene::widgetAt(shown, mouse, tabOf, pickable) : nullptr;
    const std::string hitId = hit ? hit->uid() : std::string();

    // The single selected widget can be resized by its handles.
    const SceneWidget* single = m_selection.size() == 1 ? shown.find(*m_selection.begin()) : nullptr;
    const bool resizable = single && !m_readOnly && pickable(*single) && single->kind() != "line";
    const float handleSize = px(7);
    int handle = -1;
    if (resizable && hovered && m_drag == Drag::None)
    {
        const Vec s = scene::drawnSize(*single);
        for (int i = 0; i < 8; ++i)
        {
            const ImVec2 h = toIm(stage, scene::toScreen(shown, *single, {kHandles[static_cast<std::size_t>(i)][0] * s.x, kHandles[static_cast<std::size_t>(i)][1] * s.y}));
            if (std::abs(io.MousePos.x - h.x) <= handleSize && std::abs(io.MousePos.y - h.y) <= handleSize)
                handle = i;
        }
        if (handle >= 0)
            ImGui::SetMouseCursor(handle % 4 == 0 ? ImGuiMouseCursor_ResizeNWSE : handle % 4 == 2 ? ImGuiMouseCursor_ResizeNESW
                                  : handle % 4 == 1                              ? ImGuiMouseCursor_ResizeNS
                                                                                 : ImGuiMouseCursor_ResizeEW);
    }

    // Press: on a handle, a widget or the empty stage.
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
    {
        m_dragStart = io.MousePos;
        m_dragFrom = *m_doc;
        m_dragDoc.reset();
        const bool add = io.KeyCtrl || io.KeyShift;
        if (handle >= 0)
        {
            m_drag = Drag::Resize;
            m_handle = handle;
            m_pressed = single->uid();
        }
        else if (hit)
        {
            m_pressed = hit->uid();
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
    const float dx = (io.MousePos.x - m_dragStart.x) / stage.zoom;
    const float dy = (io.MousePos.y - m_dragStart.y) / stage.zoom;
    if (active && m_drag == Drag::Pending && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
        m_drag = Drag::Move;
    m_guides.clear();
    if (active && m_drag == Drag::Move)
    {
        SceneDoc next = m_dragFrom;
        const double step = io.KeyShift ? 4 : 1;
        std::set<std::string> movable;
        for (const std::string& uid : m_selection)
            if (!isLocked(uid))
                movable.insert(uid);
        const std::set<std::string> outer = scene::outermost(m_dragFrom, movable);
        for (const std::string& uid : outer)
        {
            const SceneWidget* o = m_dragFrom.find(uid);
            const Vec d = scene::rotateVec(dx, dy, -scene::ancestorAngle(m_dragFrom, *o));
            double x = snap(o->x() + d.x, step);
            double y = snap(o->y() + d.y, step);
            // Alignment guides: one widget without turned containers, edges and middles of its
            // siblings and of the area it is in. Alt moves freely.
            if (outer.size() == 1 && !io.KeyShift && !io.KeyAlt && scene::ancestorAngle(m_dragFrom, *o) == 0)
            {
                SceneWidget probe = *o;
                scene::setNumber(probe, "x", x);
                scene::setNumber(probe, "y", y);
                const scene::Box b = scene::coveredBox(probe);
                const Vec area = scene::parentArea(m_dragFrom, *o);
                std::vector<double> xs{0, area.x / 2, area.x};
                std::vector<double> ys{0, area.y / 2, area.y};
                for (const SceneWidget& s : m_dragFrom.widgets)
                {
                    if (s.uid() == uid || s.parent() != o->parent() || s.numberOr("tab", 0) != o->numberOr("tab", 0) || !scene::isKnownKind(s.kind()) ||
                        isHiddenHere(s.uid()))
                        continue;
                    const scene::Box sb = scene::coveredBox(s);
                    xs.insert(xs.end(), {sb.x, sb.x + sb.w / 2, sb.x + sb.w});
                    ys.insert(ys.end(), {sb.y, sb.y + sb.h / 2, sb.y + sb.h});
                }
                const double reach = std::max(1.0, 5.0 / stage.zoom);
                const auto best = [&](const std::vector<double>& lines, std::array<double, 3> edges) -> std::optional<std::pair<double, double>> {
                    std::optional<std::pair<double, double>> found;
                    for (const double line : lines)
                        for (const double edge : edges)
                            if (std::abs(line - edge) <= reach && (!found || std::abs(line - edge) < std::abs(found->first)))
                                found = std::pair{line - edge, line};
                    return found;
                };
                const SceneWidget* parent = o->parent() ? m_dragFrom.find(*o->parent()) : nullptr;
                Vec origin{0, 0};
                if (parent)
                {
                    const Vec pa = scene::absolutePos(m_dragFrom, *parent);
                    const Vec off = scene::contentOffset(*parent);
                    origin = {pa.x + off.x, pa.y + off.y};
                }
                if (const auto gx = best(xs, {b.x, b.x + b.w / 2, b.x + b.w}))
                {
                    x += gx->first;
                    m_guides.push_back({stage.toScreen({origin.x + gx->second, origin.y}), stage.toScreen({origin.x + gx->second, origin.y + area.y})});
                }
                if (const auto gy = best(ys, {b.y, b.y + b.h / 2, b.y + b.h}))
                {
                    y += gy->first;
                    m_guides.push_back({stage.toScreen({origin.x, origin.y + gy->second}), stage.toScreen({origin.x + area.x, origin.y + gy->second})});
                }
            }
            SceneWidget* w = next.find(uid);
            scene::setNumber(*w, "x", std::round(x));
            scene::setNumber(*w, "y", std::round(y));
        }
        m_dragDoc = std::move(next);
    }
    if (active && m_drag == Drag::Resize)
    {
        SceneDoc next = m_dragFrom;
        if (const SceneWidget* o = m_dragFrom.find(m_pressed))
        {
            const double step = io.KeyShift ? 4 : 1;
            const double own = scene::widgetAngle(*o);
            const Vec d = scene::rotateVec(dx, dy, -(scene::ancestorAngle(m_dragFrom, *o) + own));
            const auto [hx, hy] = kHandles[static_cast<std::size_t>(m_handle)];
            const double sx = hx == 1 ? 1 : hx == 0 ? -1 : 0;
            const double sy = hy == 1 ? 1 : hy == 0 ? -1 : 0;
            double w = o->w();
            double h = o->h();
            if (o->kind() == "qrcode")
            {
                const double grow = std::max(sx != 0 ? sx * d.x : -1e9, sy != 0 ? sy * d.y : -1e9);
                w = h = std::max(8.0, snap(std::min(o->w(), o->h()) + grow, step));
            }
            else
            {
                if (sx != 0)
                    w = std::max(4.0, snap(o->w() + sx * d.x, step));
                if (sy != 0)
                    h = std::max(4.0, snap(o->h() + sy * d.y, step));
                if (o->kind() == "image" && o->at("keepAspect") != false && o->w() > 0 && o->h() > 0)
                {
                    const double f = sx != 0 && sy != 0 ? std::max(w / o->w(), h / o->h()) : sx != 0 ? w / o->w() : h / o->h();
                    w = std::max(4.0, std::round(o->w() * f));
                    h = std::max(4.0, std::round(o->h() * f));
                }
            }
            SceneWidget n = *o;
            scene::setNumber(n, "w", w);
            scene::setNumber(n, "h", h);
            // The opposite corner or edge stays where it is on the screen, also when turned.
            const Vec s0 = scene::drawnSize(*o);
            const Vec s1 = scene::drawnSize(n);
            const double ax = 1 - hx;
            const double ay = 1 - hy;
            const Vec r0 = scene::rotateVec(ax * s0.x - s0.x / 2, ay * s0.y - s0.y / 2, own);
            const Vec r1 = scene::rotateVec(ax * s1.x - s1.x / 2, ay * s1.y - s1.y / 2, own);
            scene::setNumber(n, "x", std::round(o->x() + s0.x / 2 + r0.x - s1.x / 2 - r1.x));
            scene::setNumber(n, "y", std::round(o->y() + s0.y / 2 + r0.y - s1.y / 2 - r1.y));
            *next.find(m_pressed) = std::move(n);
        }
        m_dragDoc = std::move(next);
    }
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && m_drag != Drag::None)
    {
        if (m_drag == Drag::Pending && m_pressedWasSelected && !io.KeyCtrl && !io.KeyShift)
            m_selection = {m_pressed};
        else if ((m_drag == Drag::Move || m_drag == Drag::Resize) && m_dragDoc)
        {
            SceneDoc next = std::move(*m_dragDoc);
            m_dragDoc.reset();
            commit(std::move(next));
        }
        else if (m_drag == Drag::Band)
        {
            const float x0 = std::min(m_dragStart.x, io.MousePos.x), x1 = std::max(m_dragStart.x, io.MousePos.x);
            const float y0 = std::min(m_dragStart.y, io.MousePos.y), y1 = std::max(m_dragStart.y, io.MousePos.y);
            if (x1 - x0 > 2 || y1 - y0 > 2)
                for (const SceneWidget* w : scene::paintOrder(*m_doc, tabOf))
                {
                    if (!pickable(*w))
                        continue;
                    const auto c = cornersOf(stage, *m_doc, *w);
                    float minX = c[0].x, maxX = c[0].x, minY = c[0].y, maxY = c[0].y;
                    for (const ImVec2& q : c)
                    {
                        minX = std::min(minX, q.x);
                        maxX = std::max(maxX, q.x);
                        minY = std::min(minY, q.y);
                        maxY = std::max(maxY, q.y);
                    }
                    if (maxX >= x0 && minX <= x1 && maxY >= y0 && minY <= y1)
                        m_selection.insert(w->uid());
                }
        }
        m_drag = Drag::None;
        m_dragDoc.reset();
    }
    // Right click: the menu of the widget under the mouse (selected first).
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
    {
        if (!hitId.empty() && !m_selection.contains(hitId))
            m_selection = {hitId};
        ImGui::OpenPopup("stagemenu");
    }

    // A widget from the palette.
    if (ImGui::BeginDragDropTarget())
    {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("B2OP_SCENE_KIND", ImGuiDragDropFlags_AcceptNoDrawDefaultRect | ImGuiDragDropFlags_AcceptBeforeDelivery))
        {
            const std::string kind(static_cast<const char*>(payload->Data), static_cast<std::size_t>(payload->DataSize));
            const SceneWidget w = scene::makeWidget(kind, 0, 0, *m_doc);
            const Vec size = scene::drawnSize(w);
            const double lineOff = kind == "line" ? w.numberOr("width", 2) / 2 : 0;
            const ImVec2 a = stage.toScreen({mouse.x - size.x / 2, mouse.y - size.y / 2});
            const ImVec2 b = stage.toScreen({mouse.x + size.x / 2, mouse.y + size.y / 2});
            dashedPolygon(draw, {a, ImVec2{b.x, a.y}, b, ImVec2{a.x, b.y}}, palette().accent, px(1.5f), px(4));
            if (payload->IsDelivery() && !m_readOnly)
            {
                SceneDoc next = *m_doc;
                const std::string uid = scene::addAt(next, kind, mouse.x, mouse.y, size.x / 2 - lineOff, size.y / 2 - lineOff);
                commit(std::move(next));
                m_selection = {uid};
            }
        }
        ImGui::EndDragDropTarget();
    }

    // Frames over the picture: widgets outside their parent, the hovered one, the selection. A
    // change above may have replaced the scene: everything is looked up again.
    const SceneDoc& now = m_dragDoc ? *m_dragDoc : *m_doc;
    hit = hitId.empty() ? nullptr : now.find(hitId);
    single = m_selection.size() == 1 ? now.find(*m_selection.begin()) : nullptr;
    const bool canResize = single && !m_readOnly && pickable(*single) && single->kind() != "line";
    const float thin = px(1);
    for (const SceneWidget& w : now.widgets)
        if (scene::isKnownKind(w.kind()) && !isHiddenHere(w.uid()) && scene::isOutside(now, w))
            dashedPolygon(draw, cornersOf(stage, now, w), withAlpha(palette().danger, 0.9f), thin * 1.5f, px(4));
    if (hit && !m_selection.contains(hit->uid()))
    {
        const auto c = cornersOf(stage, now, *hit);
        draw.AddPolyline(c.data(), 4, withAlpha(palette().accent, 0.6f), thin, ImDrawFlags_Closed);
    }
    for (const std::string& uid : m_selection)
        if (const SceneWidget* w = now.find(uid))
        {
            const auto c = cornersOf(stage, now, *w);
            draw.AddPolyline(c.data(), 4, isLocked(uid) ? palette().dimText : palette().accent, px(2), ImDrawFlags_Closed);
        }
    if (canResize)
    {
        const Vec s = scene::drawnSize(*single);
        for (const auto& [hx, hy] : kHandles)
        {
            const ImVec2 h = toIm(stage, scene::toScreen(now, *single, {hx * s.x, hy * s.y}));
            const float r = px(4);
            draw.AddRectFilled({h.x - r, h.y - r}, {h.x + r, h.y + r}, palette().accent, px(1));
            draw.AddRect({h.x - r, h.y - r}, {h.x + r, h.y + r}, IM_COL32_WHITE, px(1));
        }
    }
    for (const auto& [a, b] : m_guides)
        draw.AddLine(a, b, IM_COL32(0xFF, 0x40, 0xC0, 0xFF), thin);
    if (m_drag == Drag::Band && active)
    {
        const ImVec2 a{std::min(m_dragStart.x, io.MousePos.x), std::min(m_dragStart.y, io.MousePos.y)};
        const ImVec2 b{std::max(m_dragStart.x, io.MousePos.x), std::max(m_dragStart.y, io.MousePos.y)};
        draw.AddRectFilled(a, b, withAlpha(palette().accent, 0.12f));
        draw.AddRect(a, b, palette().accent, 0, thin);
    }
    if (m_doc->widgets.empty())
    {
        const std::string hint = tr("sceneEditor.emptyCanvas");
        const ImVec2 at = stage.toScreen({8, 52});
        const float width = static_cast<float>(scene::kScreenWidth - 16) * stage.zoom;
        draw.AddText(nullptr, 0, at, IM_COL32(0x9C, 0xA3, 0xAF, 0xFF), hint.c_str(), nullptr, width);
    }
    contextMenu();
}

void SceneEditor::contextMenu()
{
    if (!ImGui::BeginPopup("stagemenu"))
        return;
    m_menuOpen = true;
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
    if (m_selection.size() == 1 && !m_readOnly)
    {
        const std::string uid = *m_selection.begin();
        ImGui::Separator();
        if (ImGui::MenuItem(tr("sceneEditor.moveBack").c_str()))
            if (auto next = scene::moveZ(*m_doc, uid, -1))
                commit(std::move(*next));
        if (ImGui::MenuItem(tr("sceneEditor.moveForward").c_str()))
            if (auto next = scene::moveZ(*m_doc, uid, 1))
                commit(std::move(*next));
        ImGui::Separator();
        SceneEditorState& state = m_ui.sceneState();
        if (ImGui::MenuItem(tr(isHiddenHere(uid) ? "desktop.scene.showHere" : "desktop.scene.hideHere").c_str()))
            state.setHidden(m_stateKey, uid, !isHiddenHere(uid));
        if (ImGui::MenuItem(tr(isLocked(uid) ? "desktop.scene.unlock" : "desktop.scene.lock").c_str()))
            state.setLocked(m_stateKey, uid, !isLocked(uid));
    }
    ImGui::EndPopup();
}

void SceneEditor::handleKeys()
{
    const ImGuiIO& io = ImGui::GetIO();
    if (!m_focused || io.WantTextInput || !m_doc || m_drag != Drag::None)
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
        for (const SceneWidget& w : m_doc->widgets)
            if (scene::isKnownKind(w.kind()) && !isHiddenHere(w.uid()))
                m_selection.insert(w.uid());
    }
    else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        m_selection.clear();
    else if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false))
        deleteSelected();
    else if (!io.KeyCtrl)
    {
        const double step = io.KeyShift ? 4 : 1;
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
