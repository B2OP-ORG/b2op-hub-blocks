// Pictures for scenes: reading (photos turned by their EXIF data), crops at the borders, very
// small and large sizes, transparency, sharp and smooth scaling.

#include "imaging/Imaging.h"

#include <stb_image_write.h>

#include <doctest/doctest.h>

#include <array>

using namespace b2op;
using namespace b2op::imaging;

namespace
{

/// w × h, left half red, right half blue, opaque.
Image halves(int w, int h)
{
    Image image{w, h, std::vector<std::uint8_t>(static_cast<std::size_t>(w) * h * 4)};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            std::uint8_t* p = &image.rgba[(static_cast<std::size_t>(y) * w + x) * 4];
            p[0] = x < w / 2 ? 255 : 0;
            p[2] = x < w / 2 ? 0 : 255;
            p[3] = 255;
        }
    return image;
}

std::array<int, 4> at(const Image& image, int x, int y)
{
    const std::uint8_t* p = &image.rgba[(static_cast<std::size_t>(y) * image.width + x) * 4];
    return {p[0], p[1], p[2], p[3]};
}

/// A JPEG with an EXIF orientation (APP1 written after SOI).
std::string jpegWithOrientation(const Image& image, int orientation)
{
    std::string jpg;
    stbi_write_jpg_to_func([](void* c, void* d, int n) { static_cast<std::string*>(c)->append(static_cast<const char*>(d), static_cast<std::size_t>(n)); }, &jpg,
                           image.width, image.height, 4, image.rgba.data(), 95);
    // TIFF, little-endian: header, IFD0 with one entry (0x0112, SHORT, 1, value).
    std::string tiff("II\x2a\x00\x08\x00\x00\x00", 8);
    tiff += std::string("\x01\x00", 2);
    tiff += std::string("\x12\x01\x03\x00\x01\x00\x00\x00", 8);
    tiff += static_cast<char>(orientation);
    tiff += std::string("\x00\x00\x00", 3);
    tiff += std::string("\x00\x00\x00\x00", 4);
    const std::string payload = std::string("Exif\0\0", 6) + tiff;
    const std::size_t length = payload.size() + 2;
    const std::string app1 = std::string("\xFF\xE1", 2) + static_cast<char>(length >> 8) + static_cast<char>(length & 0xFF) + payload;
    return jpg.substr(0, 2) + app1 + jpg.substr(2);
}

} // namespace

TEST_CASE("PNG goes out and comes back the same")
{
    const Image image = halves(6, 3);
    const auto back = decode(encodePng(image));
    REQUIRE(back);
    CHECK(back->width == 6);
    CHECK(back->rgba == image.rgba);
    CHECK(typeOf(encodePng(image)) == "image/png");
}

TEST_CASE("unreadable and WebP files say why")
{
    CHECK(decode("not a picture").error().key == "desktop.imaging.unreadable");
    CHECK(decode(std::string("RIFF\x10\x00\x00\x00WEBPVP8 ", 16)).error().key == "desktop.imaging.webp");
}

TEST_CASE("crops and scales")
{
    const Image image = halves(40, 20);
    SUBCASE("sharp keeps the colours exact")
    {
        const Image out = render(image, {0, 0, 40, 20}, 4, 2, Scaling::Sharp);
        CHECK(at(out, 0, 0) == std::array{255, 0, 0, 255});
        CHECK(at(out, 3, 1) == std::array{0, 0, 255, 255});
    }
    SUBCASE("smooth averages: the middle of 3 pixels over the edge is a mix")
    {
        const Image out = render(image, {0, 0, 40, 20}, 3, 1, Scaling::Smooth);
        const auto mid = at(out, 1, 0);
        CHECK(mid[0] > 100);
        CHECK(mid[2] > 100);
        CHECK(at(out, 0, 0) == std::array{255, 0, 0, 255});
    }
    SUBCASE("a crop at the border, and one past it, stays inside")
    {
        const Image out = render(image, {30, 10, 20, 20}, 10, 10, Scaling::Sharp);
        CHECK(at(out, 0, 0) == std::array{0, 0, 255, 255});
        CHECK(at(out, 9, 9) == std::array{0, 0, 255, 255});
    }
    SUBCASE("one pixel to the whole screen, and the other way round")
    {
        const Image dot = render(image, {0, 0, 1, 1}, 160, 128, Scaling::Smooth);
        CHECK(dot.width == 160);
        CHECK(at(dot, 159, 127) == std::array{255, 0, 0, 255});
        const Image big = halves(3000, 2000);
        const Image small = render(big, {0, 0, 3000, 2000}, 1, 1, Scaling::Smooth);
        CHECK(small.width == 1);
        CHECK(at(small, 0, 0)[3] == 255);
    }
    SUBCASE("smaller by any factor reads nothing past the last pixel")
    {
        // 990 rows to 425 were one row too many: 425 * (990.0 / 425) is a little more than 990.
        for (const int from : {990, 1560, 97})
        {
            const Image strip{1, from, std::vector<std::uint8_t>(static_cast<std::size_t>(from) * 4, 255)};
            for (int to = 1; to <= from; ++to)
            {
                const Image out = render(strip, {0, 0, 1, from}, 1, to, Scaling::Smooth);
                if (at(out, 0, to - 1) != std::array{255, 255, 255, 255})
                    FAIL_CHECK(from, " to ", to);
            }
        }
    }
    SUBCASE("transparent pixels don't darken their neighbours")
    {
        Image a{2, 1, {255, 255, 255, 255, 0, 0, 0, 0}};
        const Image out = render(a, {0, 0, 2, 1}, 1, 1, Scaling::Smooth);
        CHECK(at(out, 0, 0) == std::array{255, 255, 255, 128});
    }
    CHECK(fitSize(320, 100, 160, 128) == std::pair{160, 50});
    CHECK(fitSize(40, 30, 160, 128) == std::pair{40, 30});
}

TEST_CASE("a phone's photo is turned as its EXIF data says")
{
    const Image image = halves(16, 8);
    const auto plain = decode(jpegWithOrientation(image, 1));
    REQUIRE(plain);
    CHECK(plain->width == 16);
    const auto turned = decode(jpegWithOrientation(image, 6));
    REQUIRE(turned);
    CHECK(turned->width == 8);
    CHECK(turned->height == 16);
    // Turned a quarter clockwise: the red left half is now at the top.
    CHECK(at(*turned, 4, 2)[0] > 200);
    CHECK(at(*turned, 4, 13)[2] > 200);
}
