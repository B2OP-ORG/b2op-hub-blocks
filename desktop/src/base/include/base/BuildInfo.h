#pragma once

#include <string>
#include <string_view>

namespace b2op::base
{

/// Name shown to the user.
inline constexpr std::string_view kAppName = "B2OP Hub Editor";
/// Executable, package and directory name.
inline constexpr std::string_view kAppId = "b2op-hub-editor";

/// Version from package.json, e.g. "2.19.0".
std::string_view appVersion();
/// CMake build type, e.g. "Release".
std::string_view buildType();
/// Compiler and target, e.g. "GCC 14.2.0, Linux x86_64".
std::string buildPlatform();

} // namespace b2op::base
