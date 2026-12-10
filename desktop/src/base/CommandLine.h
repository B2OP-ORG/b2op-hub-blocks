#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace b2op::base
{

/// Windows gives a new program one string and lets it split the arguments itself. Builds that
/// string for programs that follow the rules of the C runtime and CommandLineToArgvW, which
/// are practically all.
std::string windowsCommandLine(std::string_view program, const std::vector<std::string>& arguments);

} // namespace b2op::base
