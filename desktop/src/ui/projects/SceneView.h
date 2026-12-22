#pragma once

#include "preview/LvglStage.h"
#include "scene/Model.h"
#include "ui/Textures.h"

#include <imgui.h>

#include <memory>
#include <optional>
#include <string>

namespace b2op::ui
{

/// A scene as the hub shows it, drawn by LVGL: whole-number zoom so that its pixels stay sharp
/// (fitting the room by default), panned with the mouse. Widgets of a newer version are boxes.
class SceneView
{
  public:
    SceneView();
    ~SceneView();

    /// Builds the scene again when `header` (the JSON of the scene header) or `imagesKey` changed.
    void show(std::string_view header, const std::string& imagesKey, const preview::ImageLoader& images);
    /// Zoom out, level (click: fit), zoom in, fit. For a toolbar.
    void drawZoomControls();
    static float zoomControlsWidth();
    /// The scene, in the rest of the window.
    void draw();

    /// Why the header cannot be read, or empty.
    const std::string& error() const { return m_error; }
    const std::optional<scene::SceneDoc>& doc() const { return m_doc; }
    const std::vector<base::Error>& problems() const;
    /// The zoom factor shown (fit worked out), 1 or more.
    int zoom() const { return m_shownZoom; }
    void setZoom(int zoom) { m_zoom = zoom; }

    static constexpr int kMaxZoom = 12;

  private:
    void updateTexture(int zoom);

    std::unique_ptr<preview::LvglStage> m_stage;
    std::string m_header;
    std::string m_imagesKey;
    bool m_built = false;
    std::optional<scene::SceneDoc> m_doc;
    std::string m_error;
    /// 0: fit.
    int m_zoom = 0;
    int m_shownZoom = 1;
    ImVec2 m_pan{0, 0};
    std::unique_ptr<Texture> m_texture;
    std::vector<std::uint16_t> m_texturePixels;
    int m_textureZoom = 0;
    double m_lastTime = -1;
};

} // namespace b2op::ui
