#include "Libraries.h"

#include <SDL3/SDL_version.h>
#ifndef _WIN32
#include <curl/curl.h>
#endif

#include <fmt/format.h>

namespace b2op::app
{

std::string libraryVersions()
{
    const int sdl = SDL_GetVersion();
    std::string text =
        fmt::format("SDL {}.{}.{}", SDL_VERSIONNUM_MAJOR(sdl), SDL_VERSIONNUM_MINOR(sdl), SDL_VERSIONNUM_MICRO(sdl));
#ifndef _WIN32
    text += fmt::format(", libcurl {}", curl_version_info(CURLVERSION_NOW)->version);
#endif
    return text;
}

} // namespace b2op::app
