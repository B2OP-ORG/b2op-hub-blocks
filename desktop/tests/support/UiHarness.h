#pragma once

#include "Picture.h"
#include "ui/render/Rasterizer.h"

#include <imgui.h>

#include <functional>
#include <string_view>

namespace b2op::test
{

/// ImGui without a window: input from code, output into memory.
class UiHarness
{
  public:
    explicit UiHarness(ImVec2 size = {1280, 800}, float scale = 1, bool dark = true);
    ~UiHarness();
    UiHarness(const UiHarness&) = delete;
    UiHarness& operator=(const UiHarness&) = delete;

    /// What is called in every frame.
    std::function<void()> content;
    /// Called before ImGui starts a frame, where styles may change.
    std::function<void()> beforeFrame;

    /// Runs frames of 1/60 s.
    void frames(int count = 1);
    /// Runs frames until ImGui has settled, then draws.
    Picture picture();
    /// Draws the last frame again, with tiles that did not change left alone.
    const ui::Rasterizer::Statistics& draw();
    ui::Rasterizer& rasterizer() { return m_rasterizer; }

    void moveMouse(ImVec2 position);
    void press(ImGuiMouseButton button = ImGuiMouseButton_Left);
    void release(ImGuiMouseButton button = ImGuiMouseButton_Left);
    void click(ImVec2 position, ImGuiMouseButton button = ImGuiMouseButton_Left);
    void doubleClick(ImVec2 position);
    void drag(ImVec2 from, ImVec2 to);
    void wheel(float steps);
    /// A key with modifiers, e.g. ImGuiMod_Ctrl | ImGuiKey_S.
    void key(ImGuiKeyChord chord);
    void type(std::string_view text);

    void resize(ImVec2 size);

  private:
    ui::Rasterizer m_rasterizer;
};

} // namespace b2op::test
