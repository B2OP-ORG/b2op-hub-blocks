#include "base/BuildInfo.h"

#include "VersionInfo.h"

#include <fmt/format.h>

namespace b2op::base
{

std::string_view appVersion()
{
    return B2OP_VERSION;
}

std::string_view buildType()
{
    return B2OP_BUILD_TYPE;
}

std::string buildPlatform()
{
#if defined(_MSC_VER)
    const std::string compiler = fmt::format("MSVC {}", _MSC_FULL_VER);
#elif defined(__clang__)
    const std::string compiler = fmt::format("Clang {}.{}.{}", __clang_major__, __clang_minor__, __clang_patchlevel__);
#else
    const std::string compiler = fmt::format("GCC {}.{}.{}", __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__);
#endif
#if defined(_WIN32)
    constexpr std::string_view system = "Windows";
#else
    constexpr std::string_view system = "Linux";
#endif
#if defined(__x86_64__) || defined(_M_X64)
    constexpr std::string_view architecture = "x86_64";
#elif defined(__aarch64__) || defined(_M_ARM64)
    constexpr std::string_view architecture = "aarch64";
#else
    constexpr std::string_view architecture = "unknown architecture";
#endif
    return fmt::format("{}, {} {}", compiler, system, architecture);
}

} // namespace b2op::base
