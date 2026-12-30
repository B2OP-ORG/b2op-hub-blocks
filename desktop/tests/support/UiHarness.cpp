#include "UiHarness.h"

#include "base/Paths.h"
#include "i18n/Translations.h"
#include "ui/Look.h"
#include "ui/Textures.h"

#include <stdexcept>
#include <string>

namespace b2op::test
{

UiHarness::UiHarness(ImVec2 size, float scale, bool dark)
{
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = size;
    io.DeltaTime = 1.0f / 60;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigInputTextCursorBlink = false;

    const std::filesystem::path resources = base::locatePaths().value().resources.value();
    base::Result<i18n::Translations> translations = i18n::Translations::load(resources / "generated" / "i18n");
    if (!translations)
        throw std::runtime_error(translations.error().detail);
    i18n::setTranslations(std::move(*translations));
    if (const base::Result<> look = ui::loadLook(resources); !look)
        throw std::runtime_error(look.error().detail);
    ui::applyLook(dark, scale);
}

UiHarness::~UiHarness()
{
    m_rasterizer.releaseTextures();
    // Pictures that waited for the renderer to let them go.
    ui::collectTextures();
    ImGui::DestroyContext();
}

void UiHarness::frames(int count)
{
    for (int i = 0; i < count; ++i)
    {
        if (beforeFrame)
            beforeFrame();
        ImGui::NewFrame();
        if (content)
            content();
        ImGui::Render();
        m_rasterizer.updateTextures(ImGui::GetPlatformIO().Textures);
    }
}

const ui::Rasterizer::Statistics& UiHarness::draw()
{
    m_rasterizer.render(*ImGui::GetDrawData(), ui::palette().appBg);
    return m_rasterizer.statistics();
}

Picture UiHarness::picture()
{
    frames(4);
    draw();
    const std::uint32_t* pixels = m_rasterizer.pixels();
    const std::size_t count = static_cast<std::size_t>(m_rasterizer.width()) * m_rasterizer.height();
    return {m_rasterizer.width(), m_rasterizer.height(), {pixels, pixels + count}};
}

// ImGui spreads events over frames so that none gets lost; two frames are enough for one.

void UiHarness::moveMouse(ImVec2 position)
{
    ImGui::GetIO().AddMousePosEvent(position.x, position.y);
    frames(2);
}

void UiHarness::press(ImGuiMouseButton button)
{
    ImGui::GetIO().AddMouseButtonEvent(button, true);
    frames(2);
}

void UiHarness::release(ImGuiMouseButton button)
{
    ImGui::GetIO().AddMouseButtonEvent(button, false);
    frames(2);
}

void UiHarness::click(ImVec2 position, ImGuiMouseButton button)
{
    moveMouse(position);
    press(button);
    release(button);
    // Two clicks shortly after each other should not become a double click.
    frames(30);
}

void UiHarness::doubleClick(ImVec2 position)
{
    moveMouse(position);
    for (int i = 0; i < 2; ++i)
    {
        press();
        release();
    }
    frames(30);
}

void UiHarness::drag(ImVec2 from, ImVec2 to)
{
    moveMouse(from);
    press();
    constexpr int steps = 8;
    for (int i = 1; i <= steps; ++i)
    {
        const float t = static_cast<float>(i) / steps;
        moveMouse({from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t});
    }
    release();
}

void UiHarness::wheel(float steps)
{
    ImGui::GetIO().AddMouseWheelEvent(0, steps);
    frames(2);
}

void UiHarness::key(ImGuiKeyChord chord)
{
    ImGuiIO& io = ImGui::GetIO();
    const ImGuiKeyChord mods = chord & ImGuiMod_Mask_;
    const auto setMods = [&](bool down) {
        for (const ImGuiKey mod : {ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt, ImGuiMod_Super})
        {
            if (mods & mod)
                io.AddKeyEvent(mod, down);
        }
    };
    const auto plain = static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_);
    setMods(true);
    io.AddKeyEvent(plain, true);
    frames(2);
    io.AddKeyEvent(plain, false);
    setMods(false);
    frames(2);
}

void UiHarness::type(std::string_view text)
{
    ImGui::GetIO().AddInputCharactersUTF8(std::string(text).c_str());
    frames(3);
}

void UiHarness::resize(ImVec2 size)
{
    ImGui::GetIO().DisplaySize = size;
    frames(2);
}

} // namespace b2op::test
