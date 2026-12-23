#pragma once

#include "preview/LvglStage.h"

#include "lvgl.h"

#include <deque>
#include <map>
#include <string>
#include <vector>

namespace b2op::preview
{

/// A closed line's fill: its triangles (as _fill_tris() gets them) and colour.
struct Fill
{
    std::vector<std::int32_t> triangles;
    lv_color_t color{};
};

/// An image widget's PNG, kept while the widget shows it (image_dsc_t in the Python).
struct Image
{
    std::vector<std::uint8_t> bytes;
    lv_image_dsc_t dsc{};
};

/// A widget whose use reaches the program: what the generated module's _emit() gets.
struct EventSource
{
    LvglStage::Lvgl* lvgl = nullptr;
    std::string name;
    std::string kind;
    /// Menu list buttons: the item.
    int index = 0;
    std::string text;
    /// Tab views: the tabs' names.
    std::vector<std::string> items;
};

/// One stage's LVGL objects and what they point to.
struct LvglStage::Lvgl
{
    lv_display_t* display = nullptr;
    std::vector<std::uint32_t> buffer;
    std::uint32_t stride = 0;
    bool drawn = false;
    lv_indev_t* indev = nullptr;
    std::uint32_t lastKey = LV_KEY_ENTER;
    /// A hub button held down; seen: LVGL has read it pressed.
    bool keyDown = false;
    bool keySeen = true;
    std::vector<LvglStage::Event> events;

    /// The firmware's base group (the default while a module is imported) and the scene's group.
    lv_group_t* base = nullptr;
    lv_group_t* group = nullptr;
    lv_obj_t* root = nullptr;

    // Kept alive for LVGL, which holds pointers to them. Deques: elements never move.
    std::deque<std::vector<lv_point_precise_t>> points;
    std::deque<Fill> fills;
    std::deque<Image> images;
    /// set_qr()'s table: widget name → (qrcode, box).
    std::map<std::string, std::pair<lv_obj_t*, std::int32_t>> qrBoxes;
    std::deque<EventSource> sources;

    void createInput();
    void clear();
};

/// Builds the scene on the stage's display and shows it. Returns what would go wrong on the hub.
std::vector<base::Error> buildScene(LvglStage::Lvgl& lvgl, const scene::SceneDoc& doc, const ImageLoader& images);

} // namespace b2op::preview
