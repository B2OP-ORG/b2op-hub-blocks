#include "BlockCanvas.h"

#include "blocks/AutoShadow.h"
#include "blocks/ErrorKeys.h"

#include "base/Json.h"
#include "base/Log.h"
#include "i18n/Translations.h"
#include "ui/Look.h"

#include <imgui_internal.h>

#include <algorithm>
#include <map>

namespace b2op::ui
{

std::shared_ptr<const blocks::Library> blockLibrary(std::string* error)
{
    static std::map<std::string, std::shared_ptr<const blocks::Library>> loaded;
    static std::map<std::string, std::string> errors;
    const std::string language = i18n::translations().language();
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

void BlockCanvas::show(std::string_view workspaceJson)
{
    const std::string language = i18n::translations().language();
    if (workspaceJson == m_json && language == m_language && (m_workspace || !m_error.empty()))
        return;
    m_json = std::string(workspaceJson);
    m_language = language;
    load();
}

void BlockCanvas::load()
{
    m_error.clear();
    m_report = {};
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
    m_report = blocks::loadWorkspace(*m_workspace, blocks::migrateWorkspaceState(*state));
    for (const std::string& problem : m_report.problems)
        base::log::warning("blocks: {}", problem);
    // As the web app: empty inputs get their default shadows when the file opens.
    blocks::fillAllShadows(*m_workspace);
    m_text = std::make_shared<BlockTextMeasurer>(m_library->theme().fontSize);
    m_layouts = std::make_unique<blocks::LayoutCache>(blocks::Constants::make(m_library->theme(), *m_text), m_text);
    m_place = true;
}

void BlockCanvas::measure(blocks::Point& min, blocks::Point& max)
{
    min = {0, 0};
    max = {0, 0};
    bool first = true;
    for (blocks::Block* top : m_workspace->topBlocks())
    {
        const blocks::Point at = top->position();
        const blocks::Point size = m_layouts->stackSize(*top);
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

void BlockCanvas::draw(bool darkArea)
{
    if (!m_workspace || !m_layouts)
        return;
    const blocks::Theme& theme = m_library->theme();
    // The workspace from a margin around the blocks; the view scrolls within it.
    blocks::Point min, max;
    measure(min, max);
    const double margin = 400;
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const blocks::Point origin{min.x - margin, min.y - margin};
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
    }
    if (m_fit)
    {
        m_view.fit({static_cast<float>(margin - 20), static_cast<float>(margin - 20)},
                   {static_cast<float>(max.x - min.x + 40), static_cast<float>(max.y - min.y + 40)});
        m_fit = false;
    }
    const BlockAreaColours colours = blockAreaColours(theme, darkArea);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, colours.background);
    m_view.begin("blocks", contentSize);
    ImGui::PopStyleColor();
    ImGuiWindow& window = *ImGui::GetCurrentWindow();
    ImDrawList& draw = *window.DrawList;
    const ImRect clip = window.InnerRect;
    BlockView view;
    view.scale = m_view.factor();
    view.origin = m_view.toScreen({static_cast<float>(-origin.x), static_cast<float>(-origin.y)});
    BlockPainter::drawGrid(draw, theme, view, clip, colours.grid);
    m_painter.draw(draw, *m_workspace, *m_layouts, view, clip, colours);
    m_view.end();
}

} // namespace b2op::ui
