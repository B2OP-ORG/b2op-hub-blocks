#pragma once

#include "base/Result.h"

#include <imgui.h>

#include <memory>
#include <string>
#include <string_view>

struct SDL_Window;

namespace b2op::ui
{

/// Shows ImGui's output in a window.
class Renderer
{
  public:
    virtual ~Renderer() = default;
    Renderer() = default;
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    virtual bool usesGraphicsCard() const = 0;
    /// For the log: "opengl (AMD Radeon …)".
    virtual std::string description() const = 0;
    /// Before ImGui::NewFrame().
    virtual void beginFrame() {}
    /// Draws and shows the frame. False when the renderer does not work any more.
    virtual bool draw(const ImDrawData& data, ImU32 background) = 0;
    /// The content of the window may be lost: show everything again next time.
    virtual void invalidate() {}
    /// draw() waits for the display, so the caller need not limit the frame rate.
    virtual bool waitsForDisplay() const { return false; }
};

/// Own rasterizer and the window's surface. Works everywhere.
base::Result<std::unique_ptr<Renderer>> makeSoftwareRenderer(SDL_Window* window);
/// SDL's 2D renderer on a graphics card. Without `acceptEmulated` it must be a real one: a
/// driver that emulates it is slower than our own renderer.
base::Result<std::unique_ptr<Renderer>> makeGpuRenderer(SDL_Window* window, bool acceptEmulated);

} // namespace b2op::ui
