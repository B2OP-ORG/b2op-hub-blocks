#include "project/Paths.h"

#include "project/ErrorKeys.h"

#include <algorithm>
#include <array>
#include <cstdint>

namespace b2op::project
{

namespace
{

bool isSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

std::string_view trimmed(std::string_view text)
{
    while (!text.empty() && isSpace(text.front()))
        text.remove_prefix(1);
    while (!text.empty() && isSpace(text.back()))
        text.remove_suffix(1);
    return text;
}

/// Code points of UTF-8 text, as UTF-16 code units would sort them.
std::vector<std::uint16_t> utf16(std::string_view text)
{
    std::vector<std::uint16_t> units;
    units.reserve(text.size());
    for (std::size_t i = 0; i < text.size();)
    {
        const auto byte = static_cast<unsigned char>(text[i]);
        std::uint32_t code = byte;
        std::size_t length = 1;
        if (byte >= 0xf0 && i + 3 < text.size())
        {
            code = (byte & 0x07u) << 18 | (static_cast<unsigned char>(text[i + 1]) & 0x3fu) << 12 |
                   (static_cast<unsigned char>(text[i + 2]) & 0x3fu) << 6 |
                   (static_cast<unsigned char>(text[i + 3]) & 0x3fu);
            length = 4;
        }
        else if (byte >= 0xe0 && i + 2 < text.size())
        {
            code = (byte & 0x0fu) << 12 | (static_cast<unsigned char>(text[i + 1]) & 0x3fu) << 6 |
                   (static_cast<unsigned char>(text[i + 2]) & 0x3fu);
            length = 3;
        }
        else if (byte >= 0xc0 && i + 1 < text.size())
        {
            code = (byte & 0x1fu) << 6 | (static_cast<unsigned char>(text[i + 1]) & 0x3fu);
            length = 2;
        }
        i += length;
        if (code >= 0x10000)
        {
            code -= 0x10000;
            units.push_back(static_cast<std::uint16_t>(0xd800 + (code >> 10)));
            units.push_back(static_cast<std::uint16_t>(0xdc00 + (code & 0x3ff)));
        }
        else
        {
            units.push_back(static_cast<std::uint16_t>(code));
        }
    }
    return units;
}

bool isAsciiAlnum(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

} // namespace

std::optional<std::string> normalizeRelPath(std::string_view path)
{
    std::string result;
    std::size_t start = 0;
    while (start <= path.size())
    {
        std::size_t end = start;
        while (end < path.size() && path[end] != '/' && path[end] != '\\')
            ++end;
        const std::string_view part = trimmed(path.substr(start, end - start));
        start = end + 1;
        if (part.empty() || part == ".")
            continue;
        if (part == "..")
            return std::nullopt;
        if (!result.empty())
            result += '/';
        result += part;
    }
    if (result.empty())
        return std::nullopt;
    return result;
}

std::string relDirname(std::string_view path)
{
    const std::size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? std::string() : std::string(path.substr(0, slash));
}

std::string relBaseName(std::string_view path)
{
    const std::size_t slash = path.rfind('/');
    return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
}

std::string relJoin(std::string_view folder, std::string_view name)
{
    return folder.empty() ? std::string(name) : std::string(folder) + "/" + std::string(name);
}

std::vector<std::string> ancestorDirs(std::string_view path)
{
    std::vector<std::string> folders;
    for (std::size_t slash = path.find('/'); slash != std::string_view::npos; slash = path.find('/', slash + 1))
        folders.emplace_back(path.substr(0, slash));
    return folders;
}

bool isWithin(std::string_view path, std::string_view folder)
{
    return path == folder || (path.size() > folder.size() && path.starts_with(folder) && path[folder.size()] == '/');
}

std::string uniqueName(std::string_view name, const std::function<bool(const std::string&)>& taken)
{
    if (!taken(std::string(name)))
        return std::string(name);
    // Like /^(.*?)(\.[^./]+)?$/: the extension is the last dot and what follows, if that has
    // neither a dot nor a slash. A name that is only an extension keeps it as the stem.
    std::string_view stem = name;
    std::string_view extension;
    const std::size_t dot = name.rfind('.');
    if (dot != std::string_view::npos && dot + 1 < name.size() && name.find('/', dot) == std::string_view::npos)
    {
        stem = name.substr(0, dot);
        extension = name.substr(dot);
    }
    for (int number = 1;; ++number)
    {
        std::string candidate = std::string(stem) + "_" + std::to_string(number) + std::string(extension);
        if (!taken(candidate))
            return candidate;
    }
}

std::string foldCase(std::string_view text)
{
    std::string result(text);
    for (char& c : result)
    {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return result;
}

bool jsLess(std::string_view a, std::string_view b)
{
    const bool ascii = std::ranges::all_of(a, [](char c) { return static_cast<unsigned char>(c) < 0x80; }) &&
                       std::ranges::all_of(b, [](char c) { return static_cast<unsigned char>(c) < 0x80; });
    if (ascii)
        return a < b;
    return utf16(a) < utf16(b);
}

std::optional<std::string> checkNamePart(std::string_view part)
{
    if (trimmed(part).empty() || part == "." || part == "..")
        return std::string(errors::kNameInvalid);
    for (const char c : part)
    {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x20 || c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' || c == '|' ||
            c == '?' || c == '*')
            return std::string(errors::kNameCharacters);
    }
    if (part.back() == '.' || part.back() == ' ')
        return std::string(errors::kNameEnd);
    // Windows reserves these names, with any extension.
    std::string stem = foldCase(part.substr(0, part.find('.')));
    while (!stem.empty() && stem.back() == ' ')
        stem.pop_back();
    static constexpr std::array<std::string_view, 4> kReserved{"con", "prn", "aux", "nul"};
    const bool numbered = stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) &&
                          stem[3] >= '0' && stem[3] <= '9';
    if (numbered || std::ranges::find(kReserved, stem) != kReserved.end())
        return std::string(errors::kNameReserved);
    return std::nullopt;
}

std::optional<std::string> checkRelPath(std::string_view path)
{
    std::size_t start = 0;
    while (true)
    {
        const std::size_t slash = path.find('/', start);
        if (auto problem = checkNamePart(path.substr(start, slash - start)))
            return problem;
        if (slash == std::string_view::npos)
            return std::nullopt;
        start = slash + 1;
    }
}

std::string sanitizeFilename(std::string_view name)
{
    // trim, lower case, runs of anything else than [a-z0-9_-] to "_", no "_" at the ends
    std::string result;
    bool replacing = false;
    for (const char raw : trimmed(name))
    {
        char c = raw;
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
        if (isAsciiAlnum(c) || c == '_' || c == '-')
        {
            result += c;
            replacing = false;
        }
        else if (!replacing)
        {
            result += '_';
            replacing = true;
        }
    }
    const std::size_t first = result.find_first_not_of('_');
    if (first == std::string::npos)
        return "program";
    result.erase(0, first);
    result.erase(result.find_last_not_of('_') + 1);
    return result;
}

std::string devJoin(std::string_view folder, std::string_view name)
{
    while (!folder.empty() && folder.back() == '/')
        folder.remove_suffix(1);
    return std::string(folder) + "/" + std::string(name);
}

std::string devParent(std::string_view path)
{
    while (!path.empty() && path.back() == '/')
        path.remove_suffix(1);
    const std::size_t slash = path.rfind('/');
    if (slash == std::string_view::npos || slash == 0)
        return "/";
    return std::string(path.substr(0, slash));
}

std::string devBaseName(std::string_view path)
{
    while (!path.empty() && path.back() == '/')
        path.remove_suffix(1);
    const std::size_t slash = path.rfind('/');
    return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
}

std::string sanitizeSegment(std::string_view part)
{
    // [^A-Za-z0-9._-]+ to "_", then leading dots to "_"
    std::string result;
    bool replacing = false;
    for (const char c : part)
    {
        if (isAsciiAlnum(c) || c == '.' || c == '_' || c == '-')
        {
            result += c;
            replacing = false;
        }
        else if (!replacing)
        {
            result += '_';
            replacing = true;
        }
    }
    const std::size_t first = result.find_first_not_of('.');
    if (first != 0)
        result = "_" + (first == std::string::npos ? std::string() : result.substr(first));
    return result.empty() ? "_" : result;
}

std::string deviceRelPath(std::string_view path)
{
    std::string result;
    std::size_t start = 0;
    while (true)
    {
        const std::size_t slash = path.find('/', start);
        if (!result.empty() || start > 0)
            result += '/';
        result += sanitizeSegment(path.substr(start, slash - start));
        if (slash == std::string_view::npos)
            return result;
        start = slash + 1;
    }
}

} // namespace b2op::project
