#pragma once

#include "preview/LvglStage.h"
#include "scene/Geometry.h"
#include "scene/Model.h"
#include "ui/Textures.h"

#include <imgui.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace b2op::ui
{

/// A scene as the hub shows it, drawn by LVGL: whole-number zoom so that its pixels stay sharp
/// (fitting the room by default), panned with the mouse. Widgets of a newer version are boxes.
/// The scene editor draws its frames and handles over it.
class SceneView
{
  public:
    SceneView();
    ~SceneView();

    /// Builds the scene again when `header` (the JSON of the scene header) or `imagesKey` changed.
    void show(std::string_view header, const std::string& imagesKey, const preview::ImageLoader& images);
    /// Builds `doc` again when it or `imagesKey` changed.
    void showDoc(const scene::SceneDoc& doc, const std::string& imagesKey, const preview::ImageLoader& images);
    /// Zoom out, level (click: fit), zoom in, fit. For a toolbar.
    void drawZoomControls();
    static float zoomControlsWidth();

    /// Where the stage is on the screen this frame, for drawing over it.
    struct Stage
    {
        /// Screen position of the LCD's top-left pixel.
        ImVec2 origin;
        float zoom = 1;
        ImVec2 areaMin;
        ImVec2 areaMax;
        ImDrawList* draw = nullptr;

        ImVec2 toScreen(scene::Vec p) const { return {origin.x + static_cast<float>(p.x) * zoom, origin.y + static_cast<float>(p.y) * zoom}; }
        scene::Vec toScene(ImVec2 p) const { return {(p.x - origin.x) / zoom, (p.y - origin.y) / zoom}; }
    };
    struct Look
    {
        /// The editor: the left button is its own (pan with the middle one or Space), and
        /// there is room around the screen for widgets outside it.
        bool editing = false;
        /// Runs LVGL's clock with the real time (the button simulation).
        bool live = false;
        /// Draws over the picture; the stage's input area is the last item then.
        std::function<void(const Stage&)> overlay;
    };
    /// The scene, in the rest of the window.
    void draw(const Look& look);
    void draw();

    /// The hub's buttons, for the simulation (see LvglStage).
    void press(preview::LvglStage::Button button);
    void release();
    std::vector<preview::LvglStage::Event> takeEvents();

    /// Why the header cannot be read, or empty.
    const std::string& error() const { return m_error; }
    const std::optional<scene::SceneDoc>& doc() const { return m_doc; }
    const std::vector<base::Error>& problems() const;
    /// The zoom factor shown (fit worked out), 1 or more.
    int zoom() const { return m_shownZoom; }
    void setZoom(int zoom) { m_zoom = zoom; }

    static constexpr int kMaxZoom = 12;
    /// LCD pixels of room around the screen while editing.
    static constexpr int kMargin = 16;

  private:
    void build(const preview::ImageLoader& images);
    void updateTexture(int zoom);

    std::unique_ptr<preview::LvglStage> m_stage;
    std::string m_header;
    std::string m_built;
    std::string m_imagesKey;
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
