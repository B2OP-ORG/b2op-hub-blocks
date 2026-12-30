#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

// The pictures of the guides. Blocks are drawn from their source, a Python program; the others are
// files made by desktop/tests/guide-pictures. The web app has files for all of them, with the same
// rules in src/docs/pictures/index.ts.
namespace b2op::docs
{

struct PictureFile
{
    std::filesystem::path path;
    /// Pixels for one unit of the page at scale 1.
    float density = 1;
};

/// The file for a name as guides write it. "screens/menu": the hub's screen. "app/run": this
/// program, in a language, dark or light. English when the language has none; nothing when there
/// is no such picture.
std::optional<PictureFile> findPicture(const std::filesystem::path& resources, std::string_view name, std::string_view language, bool dark);

/// What the pictures are made from, below the resources.
std::filesystem::path pictureSources(const std::filesystem::path& resources);
/// The Python program that "blocks/motor-run" shows as blocks, or nothing.
std::optional<std::filesystem::path> findBlocksSource(const std::filesystem::path& sources, std::string_view name);

} // namespace b2op::docs
