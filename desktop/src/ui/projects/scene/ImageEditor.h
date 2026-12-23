#pragma once

#include "imaging/Imaging.h"
#include "scene/Images.h"
#include "ui/Textures.h"

#include <imgui.h>

#include <memory>
#include <optional>
#include <string>

namespace b2op::project
{
class OpenProject;
struct ProjectFile;
} // namespace b2op::project

namespace b2op::ui
{

class ProjectUi;

/// Crops an image file of a project (a port of the web app's CropEditor.tsx and ImageView.tsx):
/// a rectangle on the full original, a size (fitting the screen unless chosen), smooth or sharp
/// scaling, and the result as the hub shows it. The original stays; the PNG is made again.
class ImageEditor
{
  public:
    explicit ImageEditor(ProjectUi& ui);
    ~ImageEditor();

    bool isCropping() const { return m_original.has_value(); }
    /// Crop / Restore buttons for the image's toolbar.
    void drawButtons(int project, const project::ProjectFile& file);
    /// The crop controls for the toolbar, while cropping.
    void drawCropBar(int project, const std::string& path);
    /// The original with the rectangle, and the result.
    void draw();

    /// Starts cropping image file `path` of `project` (its original, the crop it has).
    bool start(int project, const std::string& path);
    /// For tests: the rectangle and the size the result gets.
    imaging::Crop& crop() { return m_crop; }
    void setSize(int w, int h);
    void setScaling(imaging::Scaling scaling) { m_scaling = scaling; }
    bool apply(int project, const std::string& path);

  private:
    void updatePreview();
    void fitSize();

    ProjectUi& m_ui;
    std::string m_path;
    std::optional<imaging::Image> m_original;
    std::unique_ptr<Texture> m_originalTexture;
    imaging::Crop m_crop;
    imaging::Crop m_dragFrom;
    int m_width = 0;
    int m_height = 0;
    bool m_sizeChosen = false;
    bool m_keepProportions = true;
    imaging::Scaling m_scaling = imaging::Scaling::Smooth;
    std::unique_ptr<Texture> m_preview;
    std::string m_previewKey;
    // The rectangle being drawn (0), moved (1) or resized at a corner (2..5: nw, ne, sw, se).
    int m_drag = -1;
    ImVec2 m_dragStart{};
};

} // namespace b2op::ui
