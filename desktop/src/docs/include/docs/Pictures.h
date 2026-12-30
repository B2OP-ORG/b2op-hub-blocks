#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

// The pictures of the guides, made by desktop/tests/guide-pictures and scripts/guide-pictures.mjs.
// The web app has the same rules in src/docs/pictures/index.ts.
namespace b2op::docs
{

struct PictureFile
{
    std::filesystem::path path;
    /// Pixels for one unit of the page at scale 1.
    float density = 1;
};

/// The file for a name as guides write it. "blocks/motor": blocks, in a language. "screens/menu":
/// the hub's screen. "app/run": this program, in a language, dark or light. English when the
/// language has none; nothing when there is no such picture.
std::optional<PictureFile> findPicture(const std::filesystem::path& resources, std::string_view name, std::string_view language, bool dark);

} // namespace b2op::docs
