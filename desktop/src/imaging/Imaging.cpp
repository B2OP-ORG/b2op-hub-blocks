#include "imaging/Imaging.h"

#include <stb_image.h>
#include <stb_image_write.h>

#include <algorithm>
#include <cmath>

namespace b2op::imaging
{

namespace
{

std::uint16_t read16(std::string_view b, std::size_t at, bool little)
{
    if (at + 2 > b.size())
        return 0;
    const auto u = [&](std::size_t i) { return static_cast<std::uint16_t>(static_cast<unsigned char>(b[at + i])); };
    return little ? static_cast<std::uint16_t>(u(0) | (u(1) << 8)) : static_cast<std::uint16_t>((u(0) << 8) | u(1));
}

std::uint32_t read32(std::string_view b, std::size_t at, bool little)
{
    if (at + 4 > b.size())
        return 0;
    const std::uint32_t lo = read16(b, at, little);
    const std::uint32_t hi = read16(b, at + 2, little);
    return little ? lo | (hi << 16) : (lo << 16) | hi;
}

/// The EXIF orientation of a JPEG (1..8), 1 when there is none.
int jpegOrientation(std::string_view b)
{
    std::size_t i = 2;
    while (i + 4 <= b.size() && static_cast<unsigned char>(b[i]) == 0xFF)
    {
        const unsigned char marker = static_cast<unsigned char>(b[i + 1]);
        const std::size_t length = read16(b, i + 2, false);
        if (marker == 0xDA || length < 2)
            break;
        if (marker == 0xE1 && b.substr(i + 4, 6) == std::string_view("Exif\0\0", 6))
        {
            const std::size_t tiff = i + 10;
            const bool little = b.substr(tiff, 2) == "II";
            const std::size_t ifd = tiff + read32(b, tiff + 4, little);
            const std::uint16_t count = read16(b, ifd, little);
            for (std::uint16_t e = 0; e < count; ++e)
            {
                const std::size_t entry = ifd + 2 + static_cast<std::size_t>(e) * 12;
                if (read16(b, entry, little) == 0x0112)
                {
                    const int value = read16(b, entry + 8, little);
                    return value >= 1 && value <= 8 ? value : 1;
                }
            }
            return 1;
        }
        i += 2 + length;
    }
    return 1;
}

/// The picture turned as EXIF orientation `o` says (what a browser shows).
Image orient(const Image& in, int o)
{
    if (o <= 1)
        return in;
    const bool swap = o >= 5;
    Image out;
    out.width = swap ? in.height : in.width;
    out.height = swap ? in.width : in.height;
    out.rgba.resize(in.rgba.size());
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x)
        {
            int sx = x, sy = y;
            switch (o)
            {
            case 2: sx = in.width - 1 - x; break;
            case 3: sx = in.width - 1 - x; sy = in.height - 1 - y; break;
            case 4: sy = in.height - 1 - y; break;
            case 5: sx = y; sy = x; break;
            case 6: sx = y; sy = in.height - 1 - x; break;
            case 7: sx = in.width - 1 - y; sy = in.height - 1 - x; break;
            case 8: sx = in.width - 1 - y; sy = x; break;
            default: break;
            }
            std::copy_n(&in.rgba[(static_cast<std::size_t>(sy) * in.width + sx) * 4], 4, &out.rgba[(static_cast<std::size_t>(y) * out.width + x) * 4]);
        }
    return out;
}

/// The source pixels (and weights) one output pixel of an axis takes.
struct Tap
{
    int index;
    float weight;
};

std::vector<std::vector<Tap>> taps(int from, int length, int out)
{
    std::vector<std::vector<Tap>> result(static_cast<std::size_t>(out));
    const double scale = static_cast<double>(length) / out;
    for (int o = 0; o < out; ++o)
    {
        std::vector<Tap>& t = result[static_cast<std::size_t>(o)];
        if (scale >= 1)
        {
            // Smaller: the average of what the pixel covers. Rounding may not lead past the end.
            const double s0 = from + o * scale;
            const double s1 = std::min<double>(from + (o + 1) * scale, from + length);
            for (int i = static_cast<int>(std::floor(s0)); i < static_cast<int>(std::ceil(s1)); ++i)
            {
                const double w = std::min<double>(s1, i + 1) - std::max<double>(s0, i);
                if (w > 0)
                    t.push_back({i, static_cast<float>(w / scale)});
            }
        }
        else
        {
            // Larger: between the two nearest pixels.
            const double c = from + (o + 0.5) * scale - 0.5;
            const int i0 = static_cast<int>(std::floor(c));
            const float f = static_cast<float>(c - i0);
            const int lo = std::clamp(i0, from, from + length - 1);
            const int hi = std::clamp(i0 + 1, from, from + length - 1);
            t.push_back({lo, 1 - f});
            t.push_back({hi, f});
        }
    }
    return result;
}

} // namespace

std::string typeOf(std::string_view b)
{
    if (b.starts_with("\x89PNG"))
        return "image/png";
    if (b.size() >= 3 && static_cast<unsigned char>(b[0]) == 0xFF && static_cast<unsigned char>(b[1]) == 0xD8 && static_cast<unsigned char>(b[2]) == 0xFF)
        return "image/jpeg";
    if (b.starts_with("GIF8"))
        return "image/gif";
    if (b.starts_with("BM"))
        return "image/bmp";
    if (b.size() >= 12 && b.starts_with("RIFF") && b.substr(8, 4) == "WEBP")
        return "image/webp";
    return {};
}

base::Result<Image> decode(std::string_view bytes)
{
    const std::string type = typeOf(bytes);
    if (type == "image/webp")
        return base::fail("desktop.imaging.webp", "WebP");
    int w = 0, h = 0, channels = 0;
    stbi_uc* pixels = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()), static_cast<int>(bytes.size()), &w, &h, &channels, 4);
    if (!pixels)
    {
        const char* reason = stbi_failure_reason();
        return base::fail("desktop.imaging.unreadable", reason ? reason : "unknown format");
    }
    Image image{w, h, std::vector<std::uint8_t>(pixels, pixels + static_cast<std::size_t>(w) * h * 4)};
    stbi_image_free(pixels);
    if (type == "image/jpeg")
        image = orient(image, jpegOrientation(bytes));
    return image;
}

Image render(const Image& source, const Crop& crop, int width, int height, Scaling scaling)
{
    width = std::max(1, width);
    height = std::max(1, height);
    // The part, inside the picture.
    Crop c = crop;
    c.x = std::clamp(c.x, 0, std::max(0, source.width - 1));
    c.y = std::clamp(c.y, 0, std::max(0, source.height - 1));
    c.w = std::clamp(c.w, 1, source.width - c.x);
    c.h = std::clamp(c.h, 1, source.height - c.y);
    Image out{width, height, std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
    const auto px = [&](int x, int y) { return &source.rgba[(static_cast<std::size_t>(y) * source.width + x) * 4]; };
    if (scaling == Scaling::Sharp)
    {
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const int sx = std::min(c.x + c.w - 1, c.x + static_cast<int>(std::floor((x + 0.5) * c.w / width)));
                const int sy = std::min(c.y + c.h - 1, c.y + static_cast<int>(std::floor((y + 0.5) * c.h / height)));
                std::copy_n(px(sx, sy), 4, &out.rgba[(static_cast<std::size_t>(y) * width + x) * 4]);
            }
        return out;
    }
    // Smooth: separable, with alpha premultiplied so that transparent edges don't darken.
    const auto columns = taps(c.x, c.w, width);
    const auto rows = taps(c.y, c.h, height);
    std::vector<float> across(static_cast<std::size_t>(width) * c.h * 4);
    for (int y = 0; y < c.h; ++y)
        for (int x = 0; x < width; ++x)
        {
            float acc[4] = {};
            for (const Tap& t : columns[static_cast<std::size_t>(x)])
            {
                const std::uint8_t* p = px(t.index, c.y + y);
                const float a = p[3] / 255.0f;
                acc[0] += p[0] * a * t.weight;
                acc[1] += p[1] * a * t.weight;
                acc[2] += p[2] * a * t.weight;
                acc[3] += p[3] * t.weight;
            }
            std::copy_n(acc, 4, &across[(static_cast<std::size_t>(y) * width + x) * 4]);
        }
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
        {
            float acc[4] = {};
            for (const Tap& t : rows[static_cast<std::size_t>(y)])
            {
                const float* p = &across[(static_cast<std::size_t>(t.index - c.y) * width + x) * 4];
                for (int k = 0; k < 4; ++k)
                    acc[k] += p[k] * t.weight;
            }
            std::uint8_t* o = &out.rgba[(static_cast<std::size_t>(y) * width + x) * 4];
            const float a = acc[3] / 255.0f;
            for (int k = 0; k < 3; ++k)
                o[k] = static_cast<std::uint8_t>(std::clamp(a > 0 ? std::round(acc[k] / a) : 0.0f, 0.0f, 255.0f));
            o[3] = static_cast<std::uint8_t>(std::clamp(std::round(acc[3]), 0.0f, 255.0f));
        }
    return out;
}

std::string encodePng(const Image& image)
{
    std::string png;
    stbi_write_png_to_func(
        [](void* context, void* data, int size) { static_cast<std::string*>(context)->append(static_cast<const char*>(data), static_cast<std::size_t>(size)); },
        &png, image.width, image.height, 4, image.rgba.data(), image.width * 4);
    return png;
}

std::pair<int, int> fitSize(int w, int h, int maxW, int maxH)
{
    const double s = std::min({1.0, static_cast<double>(maxW) / w, static_cast<double>(maxH) / h});
    return {std::max(1, static_cast<int>(std::round(w * s))), std::max(1, static_cast<int>(std::round(h * s)))};
}

} // namespace b2op::imaging
