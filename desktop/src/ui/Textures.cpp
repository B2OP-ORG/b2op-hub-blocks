#include "ui/Textures.h"

#include <imgui_internal.h>
#include <stb_image.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace b2op::ui
{

namespace
{

/// Let go during a frame: that frame may still draw them.
std::vector<ImTextureData*>& released()
{
    static std::vector<ImTextureData*> textures;
    return textures;
}

/// Textures that wait for the renderer to release them.
std::vector<ImTextureData*>& graveyard()
{
    static std::vector<ImTextureData*> textures;
    return textures;
}

void release(ImTextureData* data)
{
    if (ImGui::GetCurrentContext())
        ImGui::UnregisterUserTexture(data);
    IM_DELETE(data);
}

} // namespace

Texture::Texture(const unsigned char* rgba, int width, int height)
    : m_data(IM_NEW(ImTextureData)()), m_width(width), m_height(height)
{
    m_data->Create(ImTextureFormat_RGBA32, width, height);
    // A picture: drawn at its size it is copied, not used as the alpha of a glyph.
    m_data->UseColors = true;
    std::memcpy(m_data->GetPixels(), rgba, static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
    ImGui::RegisterUserTexture(m_data);
}

Texture::~Texture()
{
    if (!ImGui::GetCurrentContext())
    {
        release(m_data);
        return;
    }
    // What was drawn of it before, in this frame, is still to be rendered (a document closed by
    // its tab's button, after it was drawn): the renderer lets it go only from the next frame on.
    released().push_back(m_data);
}

void collectTextures()
{
    // A new frame: nothing draws the textures let go before.
    for (ImTextureData* data : released())
    {
        // Never handed to a renderer: nothing to wait for.
        if (data->Status == ImTextureStatus_WantCreate || data->Status == ImTextureStatus_Destroyed)
            release(data);
        else
        {
            data->SetStatus(ImTextureStatus_WantDestroy);
            graveyard().push_back(data);
        }
    }
    released().clear();
    std::erase_if(graveyard(), [](ImTextureData* data) {
        if (data->Status != ImTextureStatus_Destroyed && data->TexID != ImTextureID_Invalid)
            return false;
        release(data);
        return true;
    });
}

DecodedImage decodeImage(std::string_view bytes)
{
    DecodedImage result;
    int width = 0;
    int height = 0;
    int channels = 0;
    stbi_uc* pixels = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()),
                                            static_cast<int>(bytes.size()), &width, &height, &channels, 4);
    if (!pixels)
    {
        const char* reason = stbi_failure_reason();
        result.error = reason ? reason : "unknown format";
        return result;
    }
    result.texture = std::make_unique<Texture>(pixels, width, height);
    stbi_image_free(pixels);
    return result;
}

std::optional<std::pair<int, int>> imageSize(std::string_view bytes)
{
    int width = 0;
    int height = 0;
    int channels = 0;
    if (!stbi_info_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()), static_cast<int>(bytes.size()), &width,
                               &height, &channels))
        return std::nullopt;
    return std::pair(width, height);
}

} // namespace b2op::ui
