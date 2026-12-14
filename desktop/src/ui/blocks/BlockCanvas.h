#pragma once

#include "BlockPainter.h"
#include "blocks/Layout.h"
#include "blocks/Library.h"
#include "blocks/Model.h"
#include "blocks/Serialize.h"
#include "ui/CanvasView.h"

#include <memory>
#include <string>
#include <string_view>

namespace b2op::ui
{

/// The block library in the app's language, read once from the resources.
std::shared_ptr<const blocks::Library> blockLibrary(std::string* error = nullptr);

/// The blocks of a file, drawn as Blockly's zelos renderer draws them. Read-only for now: the
/// block editor shows what the file holds.
class BlockCanvas
{
  public:
    /// Shows the workspace JSON of a blocks file's header; loads again only when it changed.
    void show(std::string_view workspaceJson);
    /// The canvas in the rest of the window.
    void draw(bool darkArea);
    /// Shows the blocks from their top left again, at this zoom.
    void setZoom(float zoom)
    {
        m_startZoom = zoom;
        m_place = true;
    }
    /// Zoom buttons for a toolbar.
    void drawZoomControls();
    static float zoomControlsWidth();

    /// Why the blocks can't be shown, or empty.
    const std::string& error() const { return m_error; }
    const blocks::LoadReport& report() const { return m_report; }
    blocks::Workspace* workspace() const { return m_workspace.get(); }
    /// Blocks drawn in the last frame.
    int drawnBlocks() const { return m_painter.drawnBlocks(); }

  private:
    void load();
    /// Workspace rectangle of all stacks.
    void measure(blocks::Point& min, blocks::Point& max);

    std::string m_json;
    std::string m_language;
    std::shared_ptr<const blocks::Library> m_library;
    std::unique_ptr<blocks::Workspace> m_workspace;
    std::shared_ptr<BlockTextMeasurer> m_text;
    std::unique_ptr<blocks::LayoutCache> m_layouts;
    BlockPainter m_painter;
    CanvasView m_view;
    blocks::LoadReport m_report;
    std::string m_error;
    bool m_place = true;
    int m_placeFrames = 0;
    float m_startZoom = 0;
    bool m_fit = false;
};

} // namespace b2op::ui
