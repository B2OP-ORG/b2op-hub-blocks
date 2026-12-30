#include "ui/render/Rasterizer.h"
#include "ui/render/Renderer.h"

#include "base/Log.h"

#include <SDL3/SDL.h>

#include <cstring>
#include <vector>

namespace b2op::ui
{

namespace
{

class SoftwareRenderer final : public Renderer
{
  public:
    explicit SoftwareRenderer(SDL_Window* window) : m_window(window)
    {
        ImGuiIO& io = ImGui::GetIO();
        io.BackendRendererName = "b2op_software";
        io.BackendFlags |= kFlags;
    }
    ~SoftwareRenderer() override
    {
        m_rasterizer.releaseTextures();
        ImGuiIO& io = ImGui::GetIO();
        io.BackendRendererName = nullptr;
        io.BackendFlags &= ~kFlags;
        SDL_DestroyWindowSurface(m_window);
    }

    bool usesGraphicsCard() const override { return false; }
    std::string description() const override { return "software"; }
    void invalidate() override { m_showAll = true; }

    bool draw(const ImDrawData& data, ImU32 background) override
    {
        const std::span<const PixelRect> changed = m_rasterizer.render(data, background);
        // After a change of the window's size the surface is a new one.
        if (!SDL_WindowHasSurface(m_window) || m_width != m_rasterizer.width() || m_height != m_rasterizer.height())
            m_showAll = true;
        m_width = m_rasterizer.width();
        m_height = m_rasterizer.height();
        if (m_width == 0 || (changed.empty() && !m_showAll))
            return true;

        SDL_Surface* surface = SDL_GetWindowSurface(m_window);
        if (!surface)
        {
            base::log::error("No window surface: {}", SDL_GetError());
            return false;
        }
        m_areas.clear();
        const SDL_Rect whole{0, 0, std::min(m_width, surface->w), std::min(m_height, surface->h)};
        if (m_showAll)
        {
            m_areas.push_back(whole);
        }
        else
        {
            for (const PixelRect& area : changed)
            {
                const SDL_Rect wanted{area.left, area.top, area.width(), area.height()};
                SDL_Rect visible;
                if (SDL_GetRectIntersection(&wanted, &whole, &visible))
                    m_areas.push_back(visible);
            }
        }
        if (!copy(*surface))
            return false;
        m_showAll = false;
        if (SDL_UpdateWindowSurfaceRects(m_window, m_areas.data(), static_cast<int>(m_areas.size())))
            return true;
        base::log::error("The window cannot be updated: {}", SDL_GetError());
        return false;
    }

  private:
    static constexpr ImGuiBackendFlags kFlags =
        ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;

    bool copy(SDL_Surface& surface)
    {
        if (!SDL_LockSurface(&surface))
            return false;
        const bool sameFormat =
            surface.format == SDL_PIXELFORMAT_XRGB8888 || surface.format == SDL_PIXELFORMAT_ARGB8888;
        const int size = SDL_BYTESPERPIXEL(surface.format);
        bool good = true;
        for (const SDL_Rect& area : m_areas)
        {
            const std::uint32_t* from = m_rasterizer.pixels() + static_cast<std::ptrdiff_t>(area.y) * m_width + area.x;
            auto* to = static_cast<char*>(surface.pixels) + static_cast<std::ptrdiff_t>(area.y) * surface.pitch +
                       static_cast<std::ptrdiff_t>(area.x) * size;
            if (!sameFormat)
            {
                good &= SDL_ConvertPixels(area.w, area.h, SDL_PIXELFORMAT_ARGB8888, from, m_width * 4, surface.format,
                                          to, surface.pitch);
                continue;
            }
            for (int y = 0; y < area.h; ++y)
            {
                std::memcpy(to, from, static_cast<std::size_t>(area.w) * 4);
                from += m_width;
                to += surface.pitch;
            }
        }
        SDL_UnlockSurface(&surface);
        return good;
    }

    SDL_Window* m_window;
    Rasterizer m_rasterizer;
    std::vector<SDL_Rect> m_areas;
    int m_width = 0;
    int m_height = 0;
    bool m_showAll = true;
};

} // namespace

base::Result<std::unique_ptr<Renderer>> makeSoftwareRenderer(SDL_Window* window)
{
    if (!SDL_GetWindowSurface(window))
        return base::fail("desktop.errors.drawing", SDL_GetError());
    return std::make_unique<SoftwareRenderer>(window);
}

} // namespace b2op::ui
