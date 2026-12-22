#pragma once

#include "scene/Model.h"

#include "base/Result.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The scene preview, drawn by real LVGL (the release and lv_conf.h of the firmware). Each stage
// owns one LVGL display of the hub's size and builds the scene on it with the same calls, in the
// same order, as the Python that sceneToPython() writes, so it looks as it does on the hub.
//
// LVGL has one global state: every stage must be used from the thread that made the first one.
// Its clock is ours, and only advance() moves it, so pictures are repeatable and an idle editor
// does no work.
namespace b2op::preview
{

/// A picture of the stage: RGB565 as the hub's LCD gets it, row by row.
struct Frame
{
    int width = 0;
    int height = 0;
    std::vector<std::uint16_t> pixels;

    /// 0xFFRRGGBB, the way the LCD shows an RGB565 pixel (low bits repeat the high ones).
    std::uint32_t argb(int x, int y) const;
    std::vector<std::uint32_t> argb() const;
};

/// The bytes of an image file as the scene names it (`src`), relative to the scene's folder;
/// nothing when there is no such file.
using ImageLoader = std::function<std::optional<std::vector<std::uint8_t>>(const std::string& src)>;

class LvglStage
{
public:
    LvglStage();
    ~LvglStage();
    LvglStage(const LvglStage&) = delete;
    LvglStage& operator=(const LvglStage&) = delete;

    /// Builds `doc` from scratch, as importing its module and calling show() does on the hub, and
    /// lets one second pass so that transitions are over. Kinds this version doesn't know are left
    /// out (the editor shows them as boxes).
    void build(const scene::SceneDoc& doc, const ImageLoader& images = {});

    /// Moves LVGL's clock on and runs its timers (animations, input, refresh).
    void advance(std::uint32_t ms);
    /// True while something moves (an animation is running): advance() changes the picture.
    bool animating() const;

    /// The current picture (drawn if something changed).
    const Frame& frame();

    /// What the hub would print or fail on (desktop.scene.problems.*): missing images, fonts it
    /// doesn't have, …
    const std::vector<base::Error>& problems() const { return m_problems; }

    /// Milliseconds LVGL's clock shows (the same for every stage).
    static std::uint32_t clock();

    struct Lvgl;

private:
    std::unique_ptr<Lvgl> m_lvgl;
    Frame m_frame;
    std::vector<base::Error> m_problems;
};

} // namespace b2op::preview
