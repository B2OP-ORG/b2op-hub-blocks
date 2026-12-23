#include "ImageEditor.h"

#include "projects/ProjectUi.h"

#include "i18n/Translations.h"
#include "project/Workbench.h"
#include "scene/Model.h"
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

constexpr int kTextureLimit = 2048;
constexpr float kPreviewZoom = 2;

std::unique_ptr<Texture> textureOf(const imaging::Image& image)
{
    return std::make_unique<Texture>(image.rgba.data(), image.width, image.height);
}

void checkerboard(ImDrawList& draw, ImVec2 a, ImVec2 b)
{
    const float cell = px(8);
    draw.PushClipRect(a, b, true);
    for (float y = a.y; y < b.y; y += cell)
        for (float x = a.x; x < b.x; x += cell)
        {
            const bool dark = (static_cast<int>((x - a.x) / cell) + static_cast<int>((y - a.y) / cell)) % 2 == 1;
            draw.AddRectFilled({x, y}, {x + cell, y + cell}, dark ? mix(palette().surface, palette().border, 0.5f) : palette().surface);
        }
    draw.PopClipRect();
}

} // namespace

ImageEditor::ImageEditor(ProjectUi& ui) : m_ui(ui) {}
ImageEditor::~ImageEditor() = default;

bool ImageEditor::start(int project, const std::string& path)
{
    const project::OpenProject* open = m_ui.bench().find(project);
    if (!open)
        return false;
    scene::NewOriginals found;
    const std::optional<base::Json> source = scene::sourceOf(open->project(), path, found);
    if (!source)
    {
        m_ui.dialogs().message(tr("image.cropFailed"), tr("image.dataMissing"));
        return false;
    }
    const std::string hash = source->value("hash", "");
    std::optional<std::string> bytes = found.contains(hash) ? std::optional(found.at(hash)) : m_ui.bench().original(project, hash);
    base::Result<imaging::Image> image = bytes ? imaging::decode(*bytes) : base::Result<imaging::Image>(base::fail("image.originalMissing"));
    if (!image)
    {
        m_ui.dialogs().message(tr("image.cropFailed"), tr(image.error()));
        return false;
    }
    m_path = path;
    m_original = std::move(*image);
    // Very large photos are shown from a smaller copy.
    const auto [tw, th] = imaging::fitSize(m_original->width, m_original->height, kTextureLimit, kTextureLimit);
    m_originalTexture = textureOf(tw == m_original->width ? *m_original
                                                          : imaging::render(*m_original, {0, 0, m_original->width, m_original->height}, tw, th,
                                                                            imaging::Scaling::Smooth));
    m_crop = scene::cropOf(*source);
    m_sizeChosen = false;
    m_scaling = imaging::Scaling::Smooth;
    fitSize();
    m_previewKey.clear();
    return true;
}

void ImageEditor::fitSize()
{
    const auto [w, h] = imaging::fitSize(m_crop.w, m_crop.h, scene::kScreenWidth, scene::kScreenHeight);
    m_width = w;
    m_height = h;
}

void ImageEditor::setSize(int w, int h)
{
    m_width = std::max(1, w);
    m_height = std::max(1, h);
    m_sizeChosen = true;
}

bool ImageEditor::apply(int project, const std::string& path)
{
    if (!m_original)
        return false;
    const imaging::Crop crop = m_crop;
    const std::optional<std::pair<int, int>> size = m_sizeChosen ? std::optional(std::pair{m_width, m_height}) : std::nullopt;
    const imaging::Scaling scaling = m_scaling;
    const bool done = m_ui.changeImages(
        project,
        [&](project::Project& p, const scene::Originals& originals, scene::NewOriginals& added) {
            return scene::cropImageFile(p, path, crop, size, scaling, originals, added);
        },
        tr("image.cropFailed"));
    if (done)
    {
        m_original.reset();
        m_originalTexture.reset();
        m_preview.reset();
    }
    return done;
}

void ImageEditor::drawButtons(int project, const project::ProjectFile& file)
{
    const project::OpenProject* open = m_ui.bench().find(project);
    if (!open || open->isReadOnly())
        return;
    if (iconButton("crop", icons::kScissors, tr("image.cropTitle")))
        start(project, file.path);
    const base::Json& sources = open->project().sources;
    if (sources.is_object() && sources.contains(file.path) && sources[file.path].contains("crop"))
    {
        ImGui::SameLine();
        if (iconButton("restore", icons::kRotateCcw, tr("image.restoreTitle")))
            m_ui.changeImages(
                project,
                [&](project::Project& p, const scene::Originals& originals, scene::NewOriginals& added) {
                    return scene::cropImageFile(p, file.path, std::nullopt, std::nullopt, imaging::Scaling::Smooth, originals, added);
                },
                tr("image.restoreFailed"));
    }
}

void ImageEditor::drawCropBar(int project, const std::string& path)
{
    if (!m_original)
        return;
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", tr("image.cropSize", {{"w", m_crop.w}, {"h", m_crop.h}, {"sw", m_original->width}, {"sh", m_original->height}}).c_str());
    ImGui::SameLine();
    if (button(tr("image.all"), {.small = true, .tooltip = tr("image.allTitle").c_str()}))
    {
        m_crop = {0, 0, m_original->width, m_original->height};
        if (!m_sizeChosen)
            fitSize();
    }
    ImGui::SameLine();
    toolbarSeparator();
    // The size the picture gets: fitting the screen unless chosen.
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr("desktop.image.size").c_str());
    ImGui::SameLine();
    double w = m_width;
    double h = m_height;
    ImGui::SetNextItemWidth(px(64));
    if (numberField("##w", w, {.min = 1, .max = 2000}))
    {
        setSize(static_cast<int>(w), m_keepProportions ? std::max(1, static_cast<int>(std::lround(w * m_crop.h / m_crop.w))) : m_height);
    }
    ImGui::SameLine();
    ImGui::TextUnformatted("×");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(px(64));
    if (numberField("##h", h, {.min = 1, .max = 2000}))
    {
        setSize(m_keepProportions ? std::max(1, static_cast<int>(std::lround(h * m_crop.w / m_crop.h))) : m_width, static_cast<int>(h));
    }
    ImGui::SameLine();
    ImGui::Checkbox(tr("desktop.image.keepProportions").c_str(), &m_keepProportions);
    ImGui::SameLine();
    if (iconButton("fitscreen", icons::kMaximize2, tr("desktop.image.fitScreen"), {.active = !m_sizeChosen}))
    {
        m_sizeChosen = false;
        fitSize();
    }
    ImGui::SameLine();
    std::string scaling = m_scaling == imaging::Scaling::Smooth ? "smooth" : "sharp";
    const std::vector<Option> scalings{{"smooth", tr("desktop.image.smooth")}, {"sharp", tr("desktop.image.sharp")}};
    ImGui::SetNextItemWidth(px(110));
    if (selectField("##scaling", scaling, scalings))
        m_scaling = scaling == "smooth" ? imaging::Scaling::Smooth : imaging::Scaling::Sharp;
    ImGui::SameLine();
    toolbarSeparator();
    ImGui::SameLine();
    if (button(tr("image.apply"), {.kind = ButtonKind::Primary, .icon = icons::kCheck, .small = true, .tooltip = tr("image.applyTitle").c_str()}))
        apply(project, path);
    ImGui::SameLine();
    if (button(tr("common.cancel"), {.icon = icons::kX, .small = true, .tooltip = tr("image.cancelTitle").c_str()}))
    {
        m_original.reset();
        m_originalTexture.reset();
        m_preview.reset();
    }
}

void ImageEditor::updatePreview()
{
    const std::string key = std::to_string(m_crop.x) + "," + std::to_string(m_crop.y) + "," + std::to_string(m_crop.w) + "," + std::to_string(m_crop.h) + "," +
                            std::to_string(m_width) + "," + std::to_string(m_height) + "," + std::to_string(static_cast<int>(m_scaling));
    if (key == m_previewKey)
        return;
    m_previewKey = key;
    m_preview = textureOf(imaging::render(*m_original, m_crop, m_width, m_height, m_scaling));
}

void ImageEditor::draw()
{
    if (!m_original)
        return;
    const imaging::Image& original = *m_original;
    const float W = static_cast<float>(original.width);
    const float H = static_cast<float>(original.height);
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float previewWidth = scene::kScreenWidth * kPreviewZoom + px(32);

    // ── The original with the rectangle ──
    ImGui::BeginChild("crop", {std::max(1.0f, avail.x - previewWidth), avail.y}, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoNavInputs);
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float pad = px(24);
    const float ds = std::max(0.01f, std::min({8.0f, (room.x - 2 * pad) / W, (room.y - 2 * pad) / H}));
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 at{std::floor(origin.x + (room.x - W * ds) / 2), std::floor(origin.y + (room.y - H * ds) / 2)};
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    checkerboard(draw, at, {at.x + W * ds, at.y + H * ds});
    draw.AddImage(m_originalTexture->ref(), at, {at.x + W * ds, at.y + H * ds});
    ImGui::SetCursorScreenPos({at.x - pad / 2, at.y - pad / 2});
    ImGui::InvisibleButton("area", {W * ds + pad, H * ds + pad});
    const ImGuiIO& io = ImGui::GetIO();
    const auto pointAt = [&](ImVec2 p) {
        return std::pair{std::clamp(static_cast<int>(std::lround((p.x - at.x) / ds)), 0, original.width),
                         std::clamp(static_cast<int>(std::lround((p.y - at.y) / ds)), 0, original.height)};
    };
    const ImVec2 r0{at.x + m_crop.x * ds, at.y + m_crop.y * ds};
    const ImVec2 r1{at.x + (m_crop.x + m_crop.w) * ds, at.y + (m_crop.y + m_crop.h) * ds};
    const std::array<ImVec2, 4> corners = {r0, ImVec2{r1.x, r0.y}, ImVec2{r0.x, r1.y}, r1};
    const bool whole = m_crop.x == 0 && m_crop.y == 0 && m_crop.w == original.width && m_crop.h == original.height;
    if (ImGui::IsItemActivated())
    {
        m_dragFrom = m_crop;
        m_dragStart = io.MousePos;
        m_drag = 0;
        for (int i = 0; i < 4; ++i)
            if (std::abs(io.MousePos.x - corners[static_cast<std::size_t>(i)].x) <= px(8) && std::abs(io.MousePos.y - corners[static_cast<std::size_t>(i)].y) <= px(8))
                m_drag = 2 + i;
        if (m_drag == 0 && !whole && io.MousePos.x >= r0.x && io.MousePos.x <= r1.x && io.MousePos.y >= r0.y && io.MousePos.y <= r1.y)
            m_drag = 1;
    }
    if (ImGui::IsItemActive() && m_drag >= 0)
    {
        const auto [x, y] = pointAt(io.MousePos);
        const auto [x0, y0] = pointAt(m_dragStart);
        if (ImGui::IsKeyPressed(ImGuiKey_Escape))
        {
            // Esc while dragging: back to the rectangle from before.
            m_crop = m_dragFrom;
            m_drag = -1;
        }
        else if (m_drag == 0)
        {
            imaging::Crop c{std::min(x, x0), std::min(y, y0), std::abs(x - x0), std::abs(y - y0)};
            if (io.KeyShift)
                c.w = c.h = std::min({std::max(c.w, c.h), x < x0 ? x0 : original.width - x0, y < y0 ? y0 : original.height - y0});
            if (x < x0)
                c.x = x0 - c.w;
            if (y < y0)
                c.y = y0 - c.h;
            if (c.w >= 1 && c.h >= 1)
                m_crop = c;
        }
        else if (m_drag == 1)
        {
            const imaging::Crop o = m_dragFrom;
            m_crop.x = std::clamp(o.x + x - x0, 0, original.width - o.w);
            m_crop.y = std::clamp(o.y + y - y0, 0, original.height - o.h);
        }
        else
        {
            // The corner opposite the handle stays.
            const imaging::Crop o = m_dragFrom;
            const int corner = m_drag - 2;
            const int fx = corner == 0 || corner == 2 ? o.x + o.w : o.x;
            const int fy = corner == 0 || corner == 1 ? o.y + o.h : o.y;
            m_crop = {std::min(x, fx), std::min(y, fy), std::max(1, std::abs(x - fx)), std::max(1, std::abs(y - fy))};
        }
        if (!m_sizeChosen)
            fitSize();
        else if (m_keepProportions)
            m_height = std::max(1, static_cast<int>(std::lround(static_cast<double>(m_width) * m_crop.h / m_crop.w)));
    }
    if (ImGui::IsItemDeactivated())
        m_drag = -1;
    if (ImGui::IsItemHovered())
        ImGui::SetMouseCursor(whole ? ImGuiMouseCursor_Arrow : ImGuiMouseCursor_ResizeAll);
    // Shade outside the rectangle, its frame and corners.
    const ImU32 shade = IM_COL32(0, 0, 0, 140);
    const ImVec2 i0 = at;
    const ImVec2 i1{at.x + W * ds, at.y + H * ds};
    draw.AddRectFilled(i0, {i1.x, r0.y}, shade);
    draw.AddRectFilled({i0.x, r1.y}, i1, shade);
    draw.AddRectFilled({i0.x, r0.y}, {r0.x, r1.y}, shade);
    draw.AddRectFilled({r1.x, r0.y}, {i1.x, r1.y}, shade);
    draw.AddRect(r0, r1, palette().accent, 0, px(1.5f));
    for (const ImVec2& c : corners)
    {
        const float h = px(5);
        draw.AddRectFilled({c.x - h, c.y - h}, {c.x + h, c.y + h}, palette().accent);
        draw.AddRect({c.x - h, c.y - h}, {c.x + h, c.y + h}, IM_COL32_WHITE, 0, px(1.5f));
    }
    ImGui::EndChild();

    // ── The result, on the hub's screen ──
    ImGui::SameLine();
    ImGui::BeginChild("result", {0, avail.y});
    if (!m_sizeChosen)
        fitSize();
    if (m_drag < 0)
        updatePreview();
    sectionTitle(tr("desktop.image.preview"));
    const ImVec2 screen = ImGui::GetCursorScreenPos();
    const ImVec2 size{scene::kScreenWidth * kPreviewZoom, scene::kScreenHeight * kPreviewZoom};
    ImDrawList& d = *ImGui::GetWindowDrawList();
    d.AddRectFilled({screen.x - px(6), screen.y - px(6)}, {screen.x + size.x + px(6), screen.y + size.y + px(6)}, IM_COL32(0x1F, 0x29, 0x33, 0xFF), px(6));
    checkerboard(d, screen, {screen.x + size.x, screen.y + size.y});
    if (m_preview)
    {
        // As LVGL draws it: one image pixel is one screen pixel, from the top-left corner.
        d.PushClipRect(screen, {screen.x + size.x, screen.y + size.y}, true);
        d.AddImage(m_preview->ref(), screen, {screen.x + m_width * kPreviewZoom, screen.y + m_height * kPreviewZoom});
        d.PopClipRect();
    }
    ImGui::Dummy({size.x, size.y + px(8)});
    helpText(tr("desktop.image.previewNote", {{"w", m_width}, {"h", m_height}}));
    if (m_width > scene::kScreenWidth || m_height > scene::kScreenHeight)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, palette().warnText);
        ImGui::TextWrapped("%s", tr("desktop.scene.imageTooLarge").c_str());
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();
}

} // namespace b2op::ui
