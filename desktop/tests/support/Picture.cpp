#include "Picture.h"

#include "base/Files.h"
#include "base/Paths.h"
#include "base/Strings.h"

#include <fmt/format.h>

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace b2op::test
{

namespace
{

struct Pixel
{
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;

    explicit Pixel(std::uint32_t value)
        : r(static_cast<std::uint8_t>(value >> 16)), g(static_cast<std::uint8_t>(value >> 8)),
          b(static_cast<std::uint8_t>(value))
    {
    }
    Pixel() = default;
    std::uint32_t value() const { return 0xFF000000u | static_cast<std::uint32_t>(r) << 16 | g << 8 | b; }
    int hash() const { return (r * 3 + g * 5 + b * 7 + 255 * 11) % 64; }
    friend bool operator==(const Pixel&, const Pixel&) = default;
};

void appendNumber(std::string& out, std::uint32_t number)
{
    for (int shift = 24; shift >= 0; shift -= 8)
        out += static_cast<char>(number >> shift);
}

} // namespace

void writeQoi(const std::filesystem::path& file, const Picture& picture)
{
    std::string out = "qoif";
    appendNumber(out, static_cast<std::uint32_t>(picture.width));
    appendNumber(out, static_cast<std::uint32_t>(picture.height));
    out += "\x03";
    out += '\0';
    Pixel seen[64];
    Pixel previous;
    int run = 0;
    const auto endRun = [&] {
        if (run > 0)
            out += static_cast<char>(0xC0 | (run - 1));
        run = 0;
    };
    for (const std::uint32_t value : picture.pixels)
    {
        const Pixel pixel(value);
        if (pixel == previous)
        {
            if (++run == 62)
                endRun();
            continue;
        }
        endRun();
        Pixel& slot = seen[pixel.hash()];
        const int dr = static_cast<std::int8_t>(pixel.r - previous.r);
        const int dg = static_cast<std::int8_t>(pixel.g - previous.g);
        const int db = static_cast<std::int8_t>(pixel.b - previous.b);
        if (slot == pixel && (pixel.r | pixel.g | pixel.b))
        {
            out += static_cast<char>(pixel.hash());
        }
        else if (dg >= -32 && dg < 32 && dr - dg >= -8 && dr - dg < 8 && db - dg >= -8 && db - dg < 8)
        {
            out += static_cast<char>(0x80 | (dg + 32));
            out += static_cast<char>((dr - dg + 8) << 4 | (db - dg + 8));
        }
        else
        {
            out += static_cast<char>(0xFE);
            out += static_cast<char>(pixel.r);
            out += static_cast<char>(pixel.g);
            out += static_cast<char>(pixel.b);
        }
        slot = pixel;
        previous = pixel;
    }
    endRun();
    out.append(7, '\0');
    out += '\x01';
    if (!base::writeFile(file, out))
        throw std::runtime_error("cannot write " + base::pathToUtf8(file));
}

Picture readQoi(const std::filesystem::path& file)
{
    const std::string text = base::readFile(file).value();
    const auto byte = [&](std::size_t i) { return static_cast<std::uint8_t>(text.at(i)); };
    const auto number = [&](std::size_t i) {
        return byte(i) << 24 | byte(i + 1) << 16 | byte(i + 2) << 8 | byte(i + 3);
    };
    if (!text.starts_with("qoif"))
        throw std::runtime_error("not a QOI file: " + base::pathToUtf8(file));
    Picture picture{number(4), number(8), {}};
    const std::size_t count = static_cast<std::size_t>(picture.width) * picture.height;
    picture.pixels.reserve(count);
    Pixel seen[64];
    Pixel pixel;
    std::size_t at = 14;
    while (picture.pixels.size() < count)
    {
        const int code = byte(at++);
        int repeat = 1;
        if (code == 0xFE)
        {
            pixel.r = byte(at++);
            pixel.g = byte(at++);
            pixel.b = byte(at++);
        }
        else if (code >> 6 == 0)
        {
            pixel = seen[code];
        }
        else if (code >> 6 == 1)
        {
            pixel.r = static_cast<std::uint8_t>(pixel.r + ((code >> 4) & 3) - 2);
            pixel.g = static_cast<std::uint8_t>(pixel.g + ((code >> 2) & 3) - 2);
            pixel.b = static_cast<std::uint8_t>(pixel.b + (code & 3) - 2);
        }
        else if (code >> 6 == 2)
        {
            const int dg = (code & 63) - 32;
            const int rest = byte(at++);
            pixel.r = static_cast<std::uint8_t>(pixel.r + dg + (rest >> 4) - 8);
            pixel.g = static_cast<std::uint8_t>(pixel.g + dg);
            pixel.b = static_cast<std::uint8_t>(pixel.b + dg + (rest & 15) - 8);
        }
        else
        {
            repeat = (code & 63) + 1;
        }
        seen[pixel.hash()] = pixel;
        picture.pixels.insert(picture.pixels.end(), static_cast<std::size_t>(repeat), pixel.value());
    }
    return picture;
}

Difference compare(const Picture& a, const Picture& b, int tolerance)
{
    Difference result;
    if (a.width != b.width || a.height != b.height)
        return {255, static_cast<int>(std::max(a.pixels.size(), b.pixels.size()))};
    for (std::size_t i = 0; i < a.pixels.size(); ++i)
    {
        int worst = 0;
        for (int shift = 0; shift < 24; shift += 8)
        {
            const int x = static_cast<int>((a.pixels[i] >> shift) & 0xFF);
            const int y = static_cast<int>((b.pixels[i] >> shift) & 0xFF);
            worst = std::max(worst, std::abs(x - y));
        }
        result.largest = std::max(result.largest, worst);
        result.count += worst > tolerance;
    }
    return result;
}

std::string checkPicture(const std::string& name, const Picture& picture, int tolerance, int allowedPixels)
{
    const std::filesystem::path reference = std::filesystem::path(B2OP_TEST_DATA) / "pictures" / (name + ".qoi");
    if (std::getenv("B2OP_UPDATE_PICTURES"))
    {
        writeQoi(reference, picture);
        return {};
    }
    std::string problem;
    if (!std::filesystem::exists(reference))
    {
        problem = "there is no reference picture";
    }
    else
    {
        const Difference difference = compare(readQoi(reference), picture, tolerance);
        if (difference.count <= allowedPixels)
            return {};
        problem = fmt::format("{} pixels differ, by up to {}", difference.count, difference.largest);
    }
    const std::filesystem::path actual =
        base::locatePaths().value().executable.parent_path() / "pictures" / (name + ".qoi");
    writeQoi(actual, picture);
    return fmt::format("{}: {}; see {}", name, problem, base::pathToUtf8(actual));
}

} // namespace b2op::test
