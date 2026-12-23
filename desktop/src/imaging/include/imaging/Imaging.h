#pragma once

#include "base/Result.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Pictures for scenes (ports of src/ui/image/imageOps.ts): read PNG, JPEG, GIF and BMP (a photo
// turned as its EXIF data says, as a browser shows it), cut out a part, scale it, write PNG.
namespace b2op::imaging
{

/// 8-bit RGBA, rows from the top.
struct Image
{
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
};

/// A part of a picture, in its pixels.
struct Crop
{
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    bool operator==(const Crop&) const = default;
};

enum class Scaling
{
    /// Averages (smaller) or blends (larger): photos.
    Smooth,
    /// The nearest pixel: pixel art, icons.
    Sharp,
};

/// The picture in `bytes`. Fails with desktop.imaging.webp for WebP (to be converted first) and
/// desktop.imaging.unreadable for anything else it can't read.
base::Result<Image> decode(std::string_view bytes);
/// `crop` of `source` scaled to `width` × `height`.
Image render(const Image& source, const Crop& crop, int width, int height, Scaling scaling);
std::string encodePng(const Image& image);

/// The largest size of aspect w : h within maxW × maxH, never larger than w × h.
std::pair<int, int> fitSize(int w, int h, int maxW, int maxH);
/// The MIME type of picture bytes by their first bytes ("image/png", …), or empty.
std::string typeOf(std::string_view bytes);

} // namespace b2op::imaging
