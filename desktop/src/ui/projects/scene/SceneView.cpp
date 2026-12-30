#include "SceneView.h"

#include "i18n/Translations.h"
#include "ui/FramePacer.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/Widgets.h"

#include <algorithm>
#include <cmath>

namespace b2op::ui
{

using i18n::tr;

namespace
{

const std::vector<base::Error> kNoProblems;

float levelWidth()
{
    return px(44);
}

} // namespace

SceneView::SceneView() = default;
SceneView::~SceneView() = default;

const std::vector<base::Error>& SceneView::problems() const
{
    return m_stage && m_doc ? m_stage->problems() : kNoProblems;
}

void SceneView::show(std::string_view header, const std::string& imagesKey, const preview::ImageLoader& images)
{
    // Parsed once: a header without uids gets new ones each time.
    if ((m_doc || !m_error.empty()) && header == m_header && imagesKey == m_imagesKey)
        return;
    m_header = std::string(header);
    base::Result<scene::SceneDoc> doc = scene::parseScene(header);
    if (!doc)
    {
        m_doc.reset();
        m_built.clear();
        m_error = tr("desktop.scene.broken", {{"error", tr(doc.error())}});
        return;
    }
    m_error.clear();
    showDoc(*doc, imagesKey, images);
}

void SceneView::showDoc(const scene::SceneDoc& doc, const std::string& imagesKey, const preview::ImageLoader& images)
{
    std::string json = scene::sceneJson(doc);
    if (m_doc && json == m_built && imagesKey == m_imagesKey)
        return;
    m_error.clear();
    m_built = std::move(json);
    m_imagesKey = imagesKey;
    m_doc = doc;
    build(images);
}

void SceneView::build(const preview::ImageLoader& images)
{
    if (!m_stage)
        m_stage = std::make_unique<preview::LvglStage>();
    m_stage->build(*m_doc, images);
    m_lastTime = -1;
}

void SceneView::press(preview::LvglStage::Button button)
{
    if (m_stage)
        m_stage->press(button);
}

void SceneView::release()
{
    if (m_stage)
        m_stage->release();
}

std::vector<preview::LvglStage::Event> SceneView::takeEvents()
{
    return m_stage ? m_stage->takeEvents() : std::vector<preview::LvglStage::Event>{};
}

float SceneView::zoomControlsWidth()
{
    return 3 * iconButtonWidth() + levelWidth() + 3 * ImGui::GetStyle().ItemSpacing.x;
}

void SceneView::drawZoomControls()
{
    ImGui::PushID("zoom");
    if (iconButton("out", icons::kZoomOut, tr("components.zoom.out"), {.enabled = m_shownZoom > 1}))
        m_zoom = m_shownZoom - 1;
    ImGui::SameLine();
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {0, px(3)});
    const std::string level = tr("desktop.scene.zoomLevel", {{"zoom", m_shownZoom}});
    if (ImGui::Button((level + "###level").c_str(), {levelWidth(), px(24)}))
    {
        m_zoom = 0;
        m_pan = {0, 0};
    }
    ImGui::PopStyleVar(2);
    tooltip(tr("desktop.scene.fit"));
    ImGui::SameLine();
    if (iconButton("in", icons::kZoomIn, tr("components.zoom.in"), {.enabled = m_shownZoom < kMaxZoom}))
        m_zoom = m_shownZoom + 1;
    ImGui::SameLine();
    if (iconButton("fit", icons::kMaximize2, tr("desktop.scene.fit"), {.active = m_zoom == 0}))
    {
        m_zoom = 0;
        m_pan = {0, 0};
    }
    ImGui::PopID();
}

void SceneView::updateTexture(int zoom)
{
    const preview::Frame& frame = m_stage->frame();
    if (m_texture && m_textureZoom == zoom && frame.pixels == m_texturePixels)
        return;
    m_texturePixels = frame.pixels;
    m_textureZoom = zoom;
    // Whole pixels at the zoom, so that the renderer copies it without blurring.
    const int width = frame.width * zoom;
    const int height = frame.height * zoom;
    std::vector<unsigned char> rgba(static_cast<std::size_t>(width) * height * 4);
    for (int y = 0; y < frame.height; ++y)
        for (int x = 0; x < frame.width; ++x)
        {
            const std::uint32_t c = frame.argb(x, y);
            const unsigned char pixel[4] = {static_cast<unsigned char>(c >> 16), static_cast<unsigned char>(c >> 8), static_cast<unsigned char>(c), 0xFF};
            for (int dy = 0; dy < zoom; ++dy)
            {
                unsigned char* row = rgba.data() + (static_cast<std::size_t>(y * zoom + dy) * width + static_cast<std::size_t>(x) * zoom) * 4;
                for (int dx = 0; dx < zoom; ++dx)
                    std::copy(pixel, pixel + 4, row + static_cast<std::size_t>(dx) * 4);
            }
        }
    m_texture = std::make_unique<Texture>(rgba.data(), width, height);
}

void SceneView::draw()
{
    draw(Look{});
}

void SceneView::draw(const Look& look)
{
    if (!m_doc || !m_stage)
        return;
    ImGui::BeginChild("scene", {0, 0}, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 room = ImGui::GetContentRegionAvail();
    // Fit: the screen (and the room around it while editing) with a margin.
    const float margin = px(16);
    const float around = look.editing ? 2.0f * kMargin : 0.0f;
    const int fit = std::clamp(static_cast<int>(std::min((room.x - 2 * margin) / (scene::kScreenWidth + around), (room.y - 2 * margin) / (scene::kScreenHeight + around))), 1, kMaxZoom);
    const int zoom = m_zoom > 0 ? std::clamp(m_zoom, 1, kMaxZoom) : fit;

    // Animations (a spinner) move on with the real time while the scene is in view; the
    // simulation always runs.
    const double now = ImGui::GetTime();
    if (m_stage->animating() || look.live)
    {
        if (m_lastTime >= 0)
            m_stage->advance(static_cast<std::uint32_t>(std::clamp((now - m_lastTime) * 1000, 0.0, 100.0)));
        wantFrameIn(1.0 / 30);
    }
    m_lastTime = now;
    updateTexture(zoom);

    // The view: pan with the left button (not while editing), the middle one, or Space and the
    // left; zoom with Ctrl and the wheel around the mouse.
    ImGui::InvisibleButton("stage", {std::max(room.x, 1.0f), std::max(room.y, 1.0f)},
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    const ImGuiIO& io = ImGui::GetIO();
    const bool space = hovered && ImGui::IsKeyDown(ImGuiKey_Space) && !io.WantTextInput;
    const bool panning = active && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0) ||
                                    ((!look.editing || space) && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)));
    if (panning)
    {
        m_pan.x += io.MouseDelta.x;
        m_pan.y += io.MouseDelta.y;
    }
    if (hovered)
    {
        if (panning || space)
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        if (!look.editing && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
        {
            m_zoom = 0;
            m_pan = {0, 0};
        }
    }
    const float sw = static_cast<float>(scene::kScreenWidth * zoom);
    const float sh = static_cast<float>(scene::kScreenHeight * zoom);
    const auto topLeft = [&](int z, ImVec2 pan) {
        return ImVec2{std::floor(origin.x + (room.x - static_cast<float>(scene::kScreenWidth * z)) / 2 + pan.x),
                      std::floor(origin.y + (room.y - static_cast<float>(scene::kScreenHeight * z)) / 2 + pan.y)};
    };
    if (hovered && io.KeyCtrl && io.MouseWheel != 0)
    {
        const int next = std::clamp(zoom + (io.MouseWheel > 0 ? 1 : -1), 1, kMaxZoom);
        if (next != zoom)
        {
            // The scene pixel under the mouse stays there.
            const ImVec2 at = topLeft(zoom, m_pan);
            const float sx = (io.MousePos.x - at.x) / static_cast<float>(zoom);
            const float sy = (io.MousePos.y - at.y) / static_cast<float>(zoom);
            const ImVec2 plain = topLeft(next, {0, 0});
            m_pan = {io.MousePos.x - sx * static_cast<float>(next) - plain.x, io.MousePos.y - sy * static_cast<float>(next) - plain.y};
            m_zoom = next;
        }
    }
    m_shownZoom = zoom;

    const ImVec2 at = topLeft(zoom, m_pan);
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    if (look.editing)
    {
        // The hub around its screen.
        const float b = px(6);
        draw.AddRectFilled({at.x - b, at.y - b}, {at.x + sw + b, at.y + sh + b}, IM_COL32(0x1F, 0x29, 0x33, 0xFF), px(6));
    }
    draw.AddRect({at.x - 1, at.y - 1}, {at.x + sw + 1, at.y + sh + 1}, palette().border);
    draw.AddImage(m_texture->ref(), at, {at.x + sw, at.y + sh});

    const Stage stage{at, static_cast<float>(zoom), origin, {origin.x + room.x, origin.y + room.y}, &draw};
    // Widgets of a newer version: a box where they are, with their kind.
    for (const scene::SceneWidget& w : m_doc->widgets)
    {
        if (scene::isKnownKind(w.kind()))
            continue;
        const scene::Vec p = scene::absolutePos(*m_doc, w);
        const ImVec2 a = stage.toScreen(p);
        const ImVec2 b = stage.toScreen({p.x + std::max(1.0, w.w()), p.y + std::max(1.0, w.h())});
        draw.AddRectFilled(a, b, withAlpha(palette().warnBg, 0.8f));
        draw.AddRect(a, b, palette().warnBorder, 0, px(1));
        draw.PushClipRect(a, b, true);
        const std::string label = tr("desktop.scene.unknownKind", {{"kind", w.kind()}});
        draw.AddText({a.x + px(3), a.y + px(2)}, palette().warnText, label.c_str());
        draw.PopClipRect();
    }
    if (look.overlay && !panning && !space)
        look.overlay(stage);
    ImGui::EndChild();
}

} // namespace b2op::ui
