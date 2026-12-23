#include "SceneEditor.h"

#include "projects/ProjectUi.h"

#include "i18n/Translations.h"
#include "project/Folder.h"
#include "project/Workbench.h"
#include "base/Files.h"
#include "base/Strings.h"
#include "scene/Images.h"
#include "ui/Textures.h"
#include "scene/Codegen.h"
#include "scene/Geometry.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/Widgets.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <array>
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

SceneEditor::~SceneEditor()
{
    *m_alive = false;
}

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
    const std::optional<SceneDoc> before = std::move(m_doc);
    m_doc = std::move(next);
    fitImages(before ? &*before : nullptr, *m_doc);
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
        // Pictures follow their widgets' sizes (a no-op when they already match).
        if (const std::optional<SceneDoc> restored = scene::splitSceneHeader(snapshot->content).doc)
            fitImages(nullptr, *restored);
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
        // Pictures follow their widgets' sizes (a no-op when they already match).
        if (const std::optional<SceneDoc> restored = scene::splitSceneHeader(snapshot->content).doc)
            fitImages(nullptr, *restored);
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

void SceneEditor::renameWidget(const std::string& uid, const std::string& name)
{
    const SceneWidget* w = m_doc ? m_doc->find(uid) : nullptr;
    if (!w || w->name() == name || m_readOnly)
        return;
    m_ui.renameSceneWithUses(m_project, m_path, {m_module, w->name(), m_module, name}, [this, uid, name] {
        if (m_doc && m_doc->find(uid))
            commit(scene::updateWidget(*m_doc, uid, {{"name", name}}));
    });
}

void SceneEditor::fitImages(const SceneDoc* before, const SceneDoc& after)
{
    std::vector<std::string> changed;
    for (const SceneWidget& w : after.widgets)
    {
        if (w.kind() != "image")
            continue;
        const SceneWidget* b = before ? before->find(w.uid()) : nullptr;
        if (!before || !b || b->w() != w.w() || b->h() != w.h())
            changed.push_back(w.uid());
    }
    if (changed.empty() || m_readOnly)
        return;
    m_ui.changeImages(
        m_project,
        [&](project::Project& p, const scene::Originals& originals, scene::NewOriginals& added) -> base::Result<> {
            for (const std::string& uid : changed)
                if (base::Result<> fitted = scene::fitSceneImage(p, m_path, uid, originals, added); !fitted)
                    return fitted;
            return {};
        },
        tr("desktop.scene.imageFailed"));
}

void SceneEditor::uploadImage(const std::string& fileName, std::string bytes, std::optional<Vec> at, std::optional<std::string> target)
{
    if (m_readOnly)
        return;
    scene::AddedImage added;
    const bool done = m_ui.changeImages(
        m_project,
        [&](project::Project& p, const scene::Originals&, scene::NewOriginals& originals) -> base::Result<> {
            base::Result<scene::AddedImage> image = scene::addSceneImage(p, m_path, fileName, bytes, originals);
            if (!image)
                return base::fail(image.error());
            added = std::move(*image);
            return {};
        },
        tr("desktop.scene.imageFailed"));
    if (!done || !m_doc)
        return;
    SceneDoc next = *m_doc;
    std::string uid;
    if (target && next.find(*target))
        uid = *target;
    else
    {
        const Vec point = at.value_or(Vec{scene::kScreenWidth / 2.0, scene::kScreenHeight / 2.0});
        uid = scene::addAt(next, "image", point.x, point.y, added.w / 2.0, added.h / 2.0);
    }
    next = scene::updateWidget(next, uid, {{"src", added.src}, {"w", added.w}, {"h", added.h}});
    commit(std::move(next));
    m_selection = {uid};
}

void SceneEditor::placeImage(const std::string& path, std::optional<Vec> at, std::optional<std::string> target)
{
    const project::OpenProject* open = m_ui.bench().find(m_project);
    const project::ProjectFile* file = open ? open->project().file(path) : nullptr;
    if (!file || !m_doc || m_readOnly)
        return;
    const auto size = imageSize(file->content);
    const int w = size ? size->first : 32;
    const int h = size ? size->second : 32;
    SceneDoc next = *m_doc;
    std::string uid;
    if (target && next.find(*target))
        uid = *target;
    else
    {
        const Vec point = at.value_or(Vec{scene::kScreenWidth / 2.0, scene::kScreenHeight / 2.0});
        uid = scene::addAt(next, "image", point.x, point.y, w / 2.0, h / 2.0);
    }
    next = scene::updateWidget(next, uid, {{"src", scene::sceneSrcFor(m_path, path)}, {"w", w}, {"h", h}});
    commit(std::move(next));
    m_selection = {uid};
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
    return 7 * iconButtonWidth() + 9 * ImGui::GetStyle().ItemSpacing.x + px(16);
}

void SceneEditor::drawToolbar(const project::OpenProject&, const project::ProjectFile&)
{
    if (iconButton("edit", icons::kPencil, tr("sceneEditor.editTitle"), {.active = !m_preview}))
        setPreview(false);
    ImGui::SameLine();
    if (iconButton("preview", icons::kEye, tr("sceneEditor.previewTitle"), {.active = m_preview}))
        setPreview(true);
    ImGui::SameLine();
    toolbarSeparator();
    ImGui::SameLine();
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
    // The simulation shows the scene as the hub does: nothing hidden or faded for editing.
    m_view.showDoc(m_preview ? *m_doc : displayDoc(), m_imagesKey, [&p, this](const std::string& src) -> std::optional<std::vector<std::uint8_t>> {
        const auto image = scene::resolveSceneSrc(m_path, src);
        const project::ProjectFile* f = image ? p.file(*image) : nullptr;
        if (!f)
            return std::nullopt;
        return std::vector<std::uint8_t>(f->content.begin(), f->content.end());
    });
    drawParts(m_documentId);
}

void SceneEditor::setPreview(bool preview)
{
    if (preview == m_preview)
        return;
    m_preview = preview;
    m_tool.clear();
    m_drag = Drag::None;
    m_dragDoc.reset();
    release();
    m_events = {tr("sceneEditor.previewStart")};
}

void SceneEditor::press(preview::LvglStage::Button button)
{
    m_view.press(button);
}

void SceneEditor::release()
{
    m_view.release();
    m_heldKey.reset();
}

void SceneEditor::previewKeys()
{
    using Button = preview::LvglStage::Button;
    if (!m_focused || ImGui::GetIO().WantTextInput)
        return;
    // The web app's keys: arrows, Enter or Space (centre), Esc (left).
    static const std::array<std::pair<ImGuiKey, Button>, 8> keys = {{{ImGuiKey_UpArrow, Button::Up},
                                                                    {ImGuiKey_DownArrow, Button::Down},
                                                                    {ImGuiKey_LeftArrow, Button::Left},
                                                                    {ImGuiKey_Escape, Button::Left},
                                                                    {ImGuiKey_RightArrow, Button::Right},
                                                                    {ImGuiKey_Enter, Button::Center},
                                                                    {ImGuiKey_KeypadEnter, Button::Center},
                                                                    {ImGuiKey_Space, Button::Center}}};
    for (const auto& [key, button] : keys)
    {
        if (ImGui::IsKeyPressed(key, false) && !m_heldKey)
        {
            press(button);
            m_heldKey = key;
        }
        else if (m_heldKey == key && ImGui::IsKeyReleased(key))
            release();
    }
}

void SceneEditor::drawButtons()
{
    using Button = preview::LvglStage::Button;
    // The hub's buttons as a cross, and what reached the program beside them.
    const float size = ImGui::GetFrameHeight() * 1.3f;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const ImVec2 start = ImGui::GetCursorPos();
    const auto pad = [&](const char* id, const char* icon, Button button, float column, float row, const std::string& tip) {
        ImGui::SetCursorPos({start.x + column * (size + spacing), start.y + row * (size + spacing)});
        ImGui::Button((std::string(icon) + "##" + id).c_str(), {size, size});
        if (ImGui::IsItemActivated())
        {
            press(button);
            m_heldButton = true;
        }
        if (ImGui::IsItemDeactivated() && m_heldButton)
        {
            release();
            m_heldButton = false;
        }
        if (ImGui::IsItemHovered())
            tooltip(tip);
    };
    pad("up", icons::kChevronUp, Button::Up, 1, 0, tr("desktop.scene.buttons.up"));
    pad("left", icons::kChevronLeft, Button::Left, 0, 1, tr("desktop.scene.buttons.left"));
    pad("center", icons::kCircle, Button::Center, 1, 1, tr("desktop.scene.buttons.center"));
    pad("right", icons::kChevronRight, Button::Right, 2, 1, tr("desktop.scene.buttons.right"));
    pad("down", icons::kChevronDown, Button::Down, 1, 2, tr("desktop.scene.buttons.down"));
    const float padWidth = 3 * size + 2 * spacing;
    ImGui::SetCursorPos({start.x + padWidth + spacing * 2, start.y});
    ImGui::BeginChild("events", {0, 3 * size + 2 * spacing}, ImGuiChildFlags_Borders);
    for (const std::string& line : m_events)
        ImGui::TextUnformatted(line.c_str());
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1)
        ImGui::SetScrollHereY(1);
    ImGui::EndChild();
}

void SceneEditor::drawStage(const SceneView::Stage& stage)
{
    if (m_preview)
    {
        m_stageFocused = ImGui::IsWindowFocused();
        if (ImGui::IsItemClicked())
            ImGui::SetWindowFocus();
        for (const preview::LvglStage::Event& e : m_view.takeEvents())
        {
            m_events.push_back(m_module + ".on(\"" + e.widget + "\") → cb(" + e.args + ")");
            if (m_events.size() > 200)
                m_events.erase(m_events.begin());
        }
        return;
    }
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

    // A drawing tool takes the stage.
    if (!m_tool.empty())
    {
        drawTool(stage);
        return;
    }

    // The handles of the single selected widget: resize, rotate, line points, crop edges.
    const SceneWidget* single = m_selection.size() == 1 ? shown.find(*m_selection.begin()) : nullptr;
    const bool editable = single && !m_readOnly && pickable(*single);
    const Grab grab = hovered && editable && m_drag == Drag::None ? grabAt(stage, shown, *single, io.MousePos) : Grab{};
    switch (grab.kind)
    {
    case Grab::Kind::Resize:
        ImGui::SetMouseCursor(grab.index % 4 == 0 ? ImGuiMouseCursor_ResizeNWSE : grab.index % 4 == 2 ? ImGuiMouseCursor_ResizeNESW
                              : grab.index % 4 == 1                                  ? ImGuiMouseCursor_ResizeNS
                                                                                     : ImGuiMouseCursor_ResizeEW);
        tooltip(tr("sceneEditor.resize"));
        break;
    case Grab::Kind::Crop:
        ImGui::SetMouseCursor(grab.index % 2 == 0 ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
        tooltip(tr("sceneEditor.cropArc"));
        break;
    case Grab::Kind::Rotate:
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        tooltip(tr("components.rotateTitle"));
        break;
    case Grab::Kind::Point:
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        tooltip(tr(scene::points(*single).size() > 2 ? "sceneEditor.movePointRemovable" : "sceneEditor.movePoint"));
        break;
    case Grab::Kind::Mid:
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        tooltip(tr("sceneEditor.addPoint"));
        break;
    case Grab::Kind::None:
        break;
    }
    // A double click on a line's point takes it away.
    if (grab.kind == Grab::Kind::Point && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
    {
        std::vector<scene::Point> pts = scene::points(*single);
        if (pts.size() > 2)
        {
            pts.erase(pts.begin() + grab.index);
            SceneWidget w = *single;
            scene::setPoints(w, pts);
            w = scene::normalizeLine(w);
            commit(scene::updateWidget(*m_doc, w.uid(), {{"x", w.at("x")}, {"y", w.at("y")}, {"points", w.at("points")}}));
            m_drag = Drag::None;
            return;
        }
    }

    // Press: on a handle, a widget or the empty stage.
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
    {
        m_dragStart = io.MousePos;
        m_dragFrom = *m_doc;
        m_dragDoc.reset();
        const bool add = io.KeyCtrl || io.KeyShift;
        if (grab.kind != Grab::Kind::None)
        {
            m_pressed = single->uid();
            m_handle = grab.index;
            if (grab.kind == Grab::Kind::Resize)
                m_drag = Drag::Resize;
            else if (grab.kind == Grab::Kind::Crop)
                m_drag = Drag::Crop;
            else if (grab.kind == Grab::Kind::Rotate)
            {
                m_drag = Drag::Rotate;
                const Vec s = scene::drawnSize(*single);
                const Vec centre = scene::toScreen(shown, *single, {s.x / 2, s.y / 2});
                m_pivot = {mouse.x - centre.x, mouse.y - centre.y};
            }
            else
            {
                // A middle handle puts a new point there and drags it.
                m_drag = Drag::Point;
                if (grab.kind == Grab::Kind::Mid)
                {
                    SceneWidget* w = m_dragFrom.find(m_pressed);
                    std::vector<scene::Point> pts = scene::points(*w);
                    const scene::Point a = pts[static_cast<std::size_t>(grab.index)];
                    const scene::Point b = pts[static_cast<std::size_t>(grab.index) + 1];
                    pts.insert(pts.begin() + grab.index + 1, {scene::jsRound((a[0] + b[0]) / 2), scene::jsRound((a[1] + b[1]) / 2)});
                    scene::setPoints(*w, pts);
                    m_handle = grab.index + 1;
                }
            }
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
    if (active && (m_drag == Drag::Rotate || m_drag == Drag::Point || m_drag == Drag::Crop))
        dragHandle(stage, dx, dy);
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && m_drag != Drag::None)
    {
        if (m_drag == Drag::Pending && m_pressedWasSelected && !io.KeyCtrl && !io.KeyShift)
            m_selection = {m_pressed};
        else if ((m_drag == Drag::Move || m_drag == Drag::Resize || m_drag == Drag::Rotate || m_drag == Drag::Point || m_drag == Drag::Crop) && m_dragDoc)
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
        m_rotateLabel.reset();
    }
    // Right click: the menu of the widget under the mouse (selected first).
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
    {
        if (!hitId.empty() && !m_selection.contains(hitId))
            m_selection = {hitId};
        ImGui::OpenPopup("stagemenu");
    }

    // A picture: from the explorer, or files from the system (claimed while the mouse is here).
    // On an image widget it shows there, else a new image widget takes it.
    const SceneWidget* under = hitId.empty() ? nullptr : m_doc->find(hitId);
    const std::optional<std::string> imageTarget = under && under->kind() == "image" ? std::optional(hitId) : std::nullopt;
    if (hovered && !m_readOnly)
        m_ui.claimImageDrop([alive = m_alive, this, at = mouse, imageTarget](const std::vector<std::filesystem::path>& paths) {
            if (!*alive || paths.empty())
                return;
            base::Result<std::string> bytes = base::readFile(paths.front());
            if (bytes)
                uploadImage(base::pathToUtf8(paths.front().filename()), std::move(*bytes), at, imageTarget);
        });
    if (ImGui::BeginDragDropTarget())
    {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("b2op-project-file", ImGuiDragDropFlags_AcceptBeforeDelivery))
        {
            // "f:<project>:<path>"
            const std::string row(static_cast<const char*>(payload->Data));
            const std::size_t first = row.find(':');
            const std::size_t second = first == std::string::npos ? std::string::npos : row.find(':', first + 1);
            if (second != std::string::npos && row.starts_with("f:") && std::atoi(row.substr(first + 1, second - first - 1).c_str()) == m_project)
            {
                const std::string path = row.substr(second + 1);
                if (project::binaryTypeOf(path).starts_with("image/") && payload->IsDelivery())
                    placeImage(path, mouse, imageTarget);
            }
        }
        ImGui::EndDragDropTarget();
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
    if (single && !m_readOnly && pickable(*single))
        drawHandles(stage, now, *single);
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
    if (m_preview)
    {
        previewKeys();
        return;
    }
    if (!m_focused || io.WantTextInput || !m_doc || m_drag != Drag::None)
        return;
    const auto chord = [](ImGuiKeyChord c) { return ImGui::IsKeyChordPressed(c, ImGuiInputFlags_Repeat, ImGuiKeyOwner_Any); };
    // A drawing tool: Esc drops the points or leaves the tool, Enter ends a polyline,
    // Backspace takes its last point back.
    if (!m_tool.empty())
    {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        {
            if (!m_drawPoints.empty() || m_drawStart)
            {
                m_drawPoints.clear();
                m_drawStart.reset();
            }
            else
                setTool("");
        }
        else if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) && m_tool == "polyline")
            finishPolyline(false);
        else if (ImGui::IsKeyPressed(ImGuiKey_Backspace) && m_tool == "polyline" && !m_drawPoints.empty())
            m_drawPoints.pop_back();
        return;
    }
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
