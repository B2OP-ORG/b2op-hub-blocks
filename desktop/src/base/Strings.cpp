#include "base/Strings.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace b2op::base
{

std::string_view trim(std::string_view text)
{
    constexpr std::string_view whitespace = " \t\r\n\f\v";
    const std::size_t first = text.find_first_not_of(whitespace);
    if (first == std::string_view::npos)
        return {};
    return text.substr(first, text.find_last_not_of(whitespace) - first + 1);
}

std::vector<std::string_view> split(std::string_view text, char separator)
{
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    while (true)
    {
        const std::size_t end = text.find(separator, start);
        if (end == std::string_view::npos)
        {
            parts.push_back(text.substr(start));
            return parts;
        }
        parts.push_back(text.substr(start, end - start));
        start = end + 1;
    }
}

std::vector<std::string_view> splitLines(std::string_view text)
{
    if (text.empty())
        return {};
    std::vector<std::string_view> lines = split(text, '\n');
    if (lines.back().empty())
        lines.pop_back();
    for (std::string_view& line : lines)
    {
        if (line.ends_with('\r'))
            line.remove_suffix(1);
    }
    return lines;
}

#ifdef _WIN32

std::wstring toWide(std::string_view utf8)
{
    if (utf8.empty())
        return {};
    const int inputSize = static_cast<int>(utf8.size());
    const int size = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), inputSize, nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), inputSize, wide.data(), size);
    return wide;
}

std::string fromWide(std::wstring_view wide)
{
    if (wide.empty())
        return {};
    const int inputSize = static_cast<int>(wide.size());
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), inputSize, nullptr, 0, nullptr, nullptr);
    std::string utf8(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), inputSize, utf8.data(), size, nullptr, nullptr);
    return utf8;
}

std::string pathToUtf8(const std::filesystem::path& path)
{
    return fromWide(path.native());
}

std::filesystem::path pathFromUtf8(std::string_view text)
{
    return std::filesystem::path(toWide(text));
}

#else

// File names on Linux are bytes, UTF-8 by convention. Passing them through unchanged keeps
// files with a broken name usable.
std::string pathToUtf8(const std::filesystem::path& path)
{
    return path.native();
}

std::filesystem::path pathFromUtf8(std::string_view text)
{
    return std::filesystem::path(text);
}

#endif

} // namespace b2op::base
