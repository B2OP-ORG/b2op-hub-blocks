#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// Text inside the program is UTF-8 in std::string. Paths are std::filesystem::path, and these
// functions are the only way between the two: path::string() loses characters on Windows.
namespace b2op::base
{

std::string pathToUtf8(const std::filesystem::path& path);
std::filesystem::path pathFromUtf8(std::string_view text);

std::string_view trim(std::string_view text);
/// Splits at every separator; the result always has one more entry than there are separators.
std::vector<std::string_view> split(std::string_view text, char separator);
/// Lines without their "\n" or "\r\n". A final line break does not add an empty line.
std::vector<std::string_view> splitLines(std::string_view text);

#ifdef _WIN32
std::wstring toWide(std::string_view utf8);
std::string fromWide(std::wstring_view wide);
#endif

} // namespace b2op::base
