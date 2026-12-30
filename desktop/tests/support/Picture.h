#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace b2op::test
{

/// Opaque picture in memory, 0xFFRRGGBB.
struct Picture
{
    int width = 0;
    int height = 0;
    std::vector<std::uint32_t> pixels;

    std::uint32_t at(int x, int y) const { return pixels[static_cast<std::size_t>(y) * width + x]; }
};

/// QOI (https://qoiformat.org): small, lossless, and simple enough to need no library. GIMP,
/// ImageMagick and others open it.
void writeQoi(const std::filesystem::path& file, const Picture& picture);
Picture readQoi(const std::filesystem::path& file);

struct Difference
{
    /// Largest difference of a colour channel.
    int largest = 0;
    /// Pixels where a channel differs by more than the tolerance.
    int count = 0;
};
Difference compare(const Picture& a, const Picture& b, int tolerance);

/// Compares with tests/data/pictures/<name>.qoi. If they differ, the new picture is written to
/// the build folder; with B2OP_UPDATE_PICTURES=1 in the environment, it becomes the reference.
/// Returns an empty text or what is wrong.
std::string checkPicture(const std::string& name, const Picture& picture, int tolerance = 3, int allowedPixels = 0);

} // namespace b2op::test
