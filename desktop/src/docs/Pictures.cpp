#include "docs/Pictures.h"

#include "base/Strings.h"

#include <algorithm>
#include <system_error>

namespace b2op::docs
{

namespace
{

/// Only names of guides: no way out of the folder.
bool isName(std::string_view name)
{
    return std::ranges::all_of(name, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '/'; });
}

} // namespace

std::filesystem::path pictureSources(const std::filesystem::path& resources)
{
    return resources / "pictures" / "sources";
}

std::optional<std::filesystem::path> findBlocksSource(const std::filesystem::path& sources, std::string_view name)
{
    if (!isName(name) || !name.starts_with("blocks/"))
        return std::nullopt;
    std::filesystem::path path = sources / base::pathFromUtf8(std::string(name) + ".py");
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec) ? std::optional(std::move(path)) : std::nullopt;
}

std::optional<PictureFile> findPicture(const std::filesystem::path& resources, std::string_view name, std::string_view language, bool dark)
{
    if (!isName(name))
        return std::nullopt;
    const bool screen = name.starts_with("screens/");
    const bool app = name.starts_with("app/");
    if (!screen && !app)
        return std::nullopt;
    for (const std::string_view lang : {language, std::string_view("en")})
    {
        std::string file(name);
        if (app)
            file += ".desktop";
        if (!screen)
            file += "." + std::string(lang);
        if (app)
            file += dark ? ".dark" : ".light";
        std::filesystem::path path = resources / "pictures" / base::pathFromUtf8(file + ".png");
        std::error_code ec;
        if (std::filesystem::is_regular_file(path, ec))
            return PictureFile{std::move(path), app ? 3.0f : 2.0f};
    }
    return std::nullopt;
}

} // namespace b2op::docs
