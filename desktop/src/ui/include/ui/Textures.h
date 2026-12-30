#pragma once

#include <imgui.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace b2op::ui
{

/// A picture for ImGui::Image(), made by the renderer in use. Its pixels stay with it, so the
/// software renderer can read them.
class Texture
{
  public:
    /// RGBA, 4 bytes per pixel, rows from the top.
    Texture(const unsigned char* rgba, int width, int height);
    /// The renderer lets it go after this frame (see collectTextures()).
    ~Texture();
    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;

    ImTextureRef ref() const
    {
        ImTextureRef ref;
        ref._TexData = m_data; // the renderer fills in its id
        return ref;
    }
    int width() const { return m_width; }
    int height() const { return m_height; }

  private:
    ImTextureData* m_data;
    int m_width;
    int m_height;
};

/// A picture file (PNG, JPEG, GIF's first frame, BMP) as a texture.
struct DecodedImage
{
    std::unique_ptr<Texture> texture;
    /// Why it could not be read, in English.
    std::string error;
};
DecodedImage decodeImage(std::string_view bytes);
/// Width and height without decoding all of it.
std::optional<std::pair<int, int>> imageSize(std::string_view bytes);

/// Once per frame, before anything is drawn: textures let go in earlier frames go to the
/// renderer to be released, and those it has released are freed.
void collectTextures();

} // namespace b2op::ui
