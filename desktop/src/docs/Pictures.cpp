#include "docs/Pictures.h"

#include "base/Strings.h"

#include <algorithm>
#include <system_error>

namespace b2op::docs
{

std::optional<PictureFile> findPicture(const std::filesystem::path& resources, std::string_view name, std::string_view language, bool dark)
{
    // Only names of guides: no way out of the folder.
    if (!std::ranges::all_of(name, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '/'; }))
        return std::nullopt;
    const bool screen = name.starts_with("screens/");
    const bool app = name.starts_with("app/");
    if (!screen && !app && !name.starts_with("blocks/"))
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
            return PictureFile{std::move(path), app ? 1.5f : 2.0f};
    }
    return std::nullopt;
}

} // namespace b2op::docs
