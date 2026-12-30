#include "lsp/Text.h"

#include "base/Strings.h"

#include <fmt/format.h>

namespace b2op::lsp
{

namespace
{

/// Length of the UTF-8 sequence that starts with `b`; 1 for broken bytes.
std::size_t sequenceLength(unsigned char b)
{
    if (b < 0x80)
        return 1;
    if ((b >> 5) == 6)
        return 2;
    if ((b >> 4) == 14)
        return 3;
    if ((b >> 3) == 30)
        return 4;
    return 1;
}

/// Units of one character in an encoding.
std::size_t units(std::size_t bytes, Encoding encoding)
{
    switch (encoding)
    {
    case Encoding::Utf8:
        return bytes;
    case Encoding::Utf16:
        return bytes == 4 ? 2 : 1;
    case Encoding::Utf32:
        break;
    }
    return 1;
}

int hexValue(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

} // namespace

std::string_view encodingName(Encoding encoding)
{
    switch (encoding)
    {
    case Encoding::Utf8:
        return "utf-8";
    case Encoding::Utf16:
        return "utf-16";
    case Encoding::Utf32:
        break;
    }
    return "utf-32";
}

std::optional<Encoding> encodingFromName(std::string_view name)
{
    for (const Encoding e : {Encoding::Utf8, Encoding::Utf16, Encoding::Utf32})
    {
        if (encodingName(e) == name)
            return e;
    }
    return std::nullopt;
}

std::size_t toUnits(std::string_view line, std::size_t column, Encoding encoding)
{
    std::size_t result = 0;
    for (std::size_t i = 0; i < line.size() && column > 0; --column)
    {
        const std::size_t length = std::min(sequenceLength(static_cast<unsigned char>(line[i])), line.size() - i);
        result += units(length, encoding);
        i += length;
    }
    return result;
}

std::size_t fromUnits(std::string_view line, std::size_t wanted, Encoding encoding)
{
    std::size_t column = 0;
    std::size_t counted = 0;
    for (std::size_t i = 0; i < line.size();)
    {
        const std::size_t length = std::min(sequenceLength(static_cast<unsigned char>(line[i])), line.size() - i);
        const std::size_t next = counted + units(length, encoding);
        if (next > wanted)
            return column;
        counted = next;
        ++column;
        i += length;
    }
    return column;
}

std::string_view lineOf(std::string_view text, std::size_t line)
{
    std::size_t start = 0;
    for (; line > 0; --line)
    {
        const std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos)
            return {};
        start = end + 1;
    }
    std::size_t end = text.find('\n', start);
    if (end == std::string_view::npos)
        end = text.size();
    if (end > start && text[end - 1] == '\r')
        --end;
    return text.substr(start, end - start);
}

std::size_t offsetOf(std::string_view text, Position position)
{
    std::size_t start = 0;
    for (std::size_t line = position.line; line > 0; --line)
    {
        const std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos)
            return text.size();
        start = end + 1;
    }
    std::size_t i = start;
    for (std::size_t column = position.column; column > 0 && i < text.size() && text[i] != '\n'; --column)
    {
        if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
            break;
        i += std::min(sequenceLength(static_cast<unsigned char>(text[i])), text.size() - i);
    }
    return i;
}

std::size_t codePointCount(std::string_view utf8)
{
    std::size_t count = 0;
    for (std::size_t i = 0; i < utf8.size(); ++count)
        i += std::min(sequenceLength(static_cast<unsigned char>(utf8[i])), utf8.size() - i);
    return count;
}

std::string pathToUri(const std::filesystem::path& path)
{
    std::string text = base::pathToUtf8(path.lexically_normal());
#ifdef _WIN32
    for (char& c : text)
    {
        if (c == '\\')
            c = '/';
    }
    if (text.size() >= 2 && text[1] == ':')
        text = "/" + text;
#endif
    std::string uri = "file://";
    for (const char c : text)
    {
        const auto b = static_cast<unsigned char>(c);
        const bool plain = (b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || (b >= '0' && b <= '9') ||
                           std::string_view("-._~/").find(c) != std::string_view::npos;
        // A drive letter's colon stays: "file:///C:/…", as servers write it too.
        const bool driveColon = c == ':' && uri.size() == 9;
        if (plain || driveColon)
            uri += c;
        else
            uri += fmt::format("%{:02X}", b);
    }
    return uri;
}

std::optional<std::filesystem::path> uriToPath(std::string_view uri)
{
    constexpr std::string_view kScheme = "file://";
    if (uri.size() < kScheme.size() || uri.substr(0, kScheme.size()) != kScheme)
        return std::nullopt;
    uri.remove_prefix(kScheme.size());
    // An authority (host) other than empty or "localhost" is not a local file.
    const std::size_t slash = uri.find('/');
    if (slash == std::string_view::npos)
        return std::nullopt;
    const std::string_view host = uri.substr(0, slash);
    if (!host.empty() && host != "localhost")
        return std::nullopt;
    uri.remove_prefix(slash);
    std::string text;
    for (std::size_t i = 0; i < uri.size(); ++i)
    {
        if (uri[i] == '%' && i + 2 < uri.size() && hexValue(uri[i + 1]) >= 0 && hexValue(uri[i + 2]) >= 0)
        {
            text += static_cast<char>(hexValue(uri[i + 1]) * 16 + hexValue(uri[i + 2]));
            i += 2;
        }
        else
            text += uri[i];
    }
#ifdef _WIN32
    // "/C:/a" → "C:/a"
    if (text.size() >= 3 && text[0] == '/' && text[2] == ':')
        text.erase(0, 1);
#endif
    return base::pathFromUtf8(text).lexically_normal();
}

} // namespace b2op::lsp
