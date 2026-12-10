#include "ui/render/Renderer.h"

#include "base/Log.h"

#include <SDL3/SDL.h>
#include <backends/imgui_impl_sdlrenderer3.h>
#ifdef _WIN32
#include <d3d11.h>
#include <dxgi.h>
#endif

#include <algorithm>
#include <array>
#include <string_view>

namespace b2op::ui
{

namespace
{

/// The drivers we try. Few and well tested ones, instead of everything SDL offers.
#ifdef _WIN32
constexpr const char* kDrivers = "direct3d11,opengl";
#else
constexpr const char* kDrivers = "opengl,opengles2";
#endif

/// Name of the graphics card, or an empty text if it is not known.
std::string cardName(SDL_Renderer* renderer)
{
    const std::string_view driver = SDL_GetRendererName(renderer);
    if (driver.starts_with("opengl"))
    {
        using GetString = const unsigned char*(SDLCALL*)(unsigned);
        constexpr unsigned rendererName = 0x1F01; // GL_RENDERER
        const auto getString = reinterpret_cast<GetString>(SDL_GL_GetProcAddress("glGetString"));
        const unsigned char* const name = getString ? getString(rendererName) : nullptr;
        return name ? reinterpret_cast<const char*>(name) : "";
    }
#ifdef _WIN32
    if (driver == "direct3d11")
    {
        auto* device = static_cast<ID3D11Device*>(SDL_GetPointerProperty(
            SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_D3D11_DEVICE_POINTER, nullptr));
        IDXGIDevice* dxgi = nullptr;
        IDXGIAdapter* adapter = nullptr;
        DXGI_ADAPTER_DESC description{};
        std::string name;
        if (device && SUCCEEDED(device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgi))) &&
            SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&description)))
        {
            for (const wchar_t c : std::wstring_view(description.Description))
            {
                if (c == 0)
                    break;
                name += c < 128 ? static_cast<char>(c) : '?';
            }
        }
        if (adapter)
            adapter->Release();
        if (dxgi)
            dxgi->Release();
        return name;
    }
#endif
    return {};
}

/// Drivers that do the work of a graphics card on the processor.
bool isEmulated(std::string_view card)
{
    constexpr std::array<std::string_view, 6> names{"llvmpipe",     "softpipe",    "SwiftShader",
                                                    "Basic Render", "GDI Generic", "Software Rasterizer"};
    return std::ranges::any_of(names, [&](std::string_view name) { return card.find(name) != std::string_view::npos; });
}

class GpuRenderer final : public Renderer
{
  public:
    GpuRenderer(SDL_Renderer* renderer, std::string card)
        : m_renderer(renderer), m_description(std::string(SDL_GetRendererName(renderer)) + " (" + card + ")")
    {
        ImGui_ImplSDLRenderer3_Init(renderer);
        m_waits = SDL_SetRenderVSync(renderer, 1);
    }
    ~GpuRenderer() override
    {
        ImGui_ImplSDLRenderer3_Shutdown();
        SDL_DestroyRenderer(m_renderer);
    }

    bool usesGraphicsCard() const override { return true; }
    std::string description() const override { return m_description; }
    bool waitsForDisplay() const override { return m_waits; }
    void beginFrame() override { ImGui_ImplSDLRenderer3_NewFrame(); }

    bool draw(const ImDrawData& data, ImU32 background) override
    {
        const ImVec4 colour = ImGui::ColorConvertU32ToFloat4(background);
        bool good = SDL_SetRenderScale(m_renderer, data.FramebufferScale.x, data.FramebufferScale.y);
        good &= SDL_SetRenderDrawColorFloat(m_renderer, colour.x, colour.y, colour.z, 1);
        good &= SDL_RenderClear(m_renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(const_cast<ImDrawData*>(&data), m_renderer);
        good &= SDL_RenderPresent(m_renderer);
        if (!good)
            base::log::error("The graphics card failed: {}", SDL_GetError());
        return good;
    }

  private:
    SDL_Renderer* m_renderer;
    std::string m_description;
    bool m_waits = false;
};

} // namespace

base::Result<std::unique_ptr<Renderer>> makeGpuRenderer(SDL_Window* window, bool acceptEmulated)
{
    SDL_Renderer* renderer = SDL_CreateRenderer(window, kDrivers);
    if (!renderer)
        return base::fail("desktop.errors.drawing", SDL_GetError());
    const std::string card = cardName(renderer);
    if (!acceptEmulated && isEmulated(card))
    {
        SDL_DestroyRenderer(renderer);
        return base::fail("desktop.errors.drawing", "only an emulated graphics card: " + card);
    }
    return std::make_unique<GpuRenderer>(renderer, card);
}

} // namespace b2op::ui
