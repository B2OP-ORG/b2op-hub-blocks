#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

// Positions and file names as a language server sees them.
namespace b2op::lsp
{

/// How a server counts characters in a line: negotiated at the start.
enum class Encoding
{
    Utf8,
    Utf16,
    Utf32,
};
/// The name in the protocol: "utf-8", "utf-16", "utf-32".
std::string_view encodingName(Encoding encoding);
std::optional<Encoding> encodingFromName(std::string_view name);

/// A place in a text: line and column in code points, both from 0.
struct Position
{
    std::size_t line = 0;
    std::size_t column = 0;
    bool operator==(const Position&) const = default;
    auto operator<=>(const Position&) const = default;
};

struct Range
{
    Position start;
    Position end;
    bool operator==(const Range&) const = default;
};

/// Code points of a line (UTF-8) → the server's units, for column `column`. Past the end: the
/// line's length.
std::size_t toUnits(std::string_view line, std::size_t column, Encoding encoding);
/// The server's units → code points. Inside a character (half a surrogate pair, a byte inside
/// a sequence): that character's start.
std::size_t fromUnits(std::string_view line, std::size_t units, Encoding encoding);

/// Line `line` of a text, without its line break ("\n" or "\r\n"). Past the end: empty.
std::string_view lineOf(std::string_view text, std::size_t line);
/// Byte offset of a position in a text (UTF-8), clamped to the text.
std::size_t offsetOf(std::string_view text, Position position);
/// Number of code points in UTF-8 text.
std::size_t codePointCount(std::string_view utf8);

/// "file:///home/a/b%20c.py", "file:///C:/a/b.py".
std::string pathToUri(const std::filesystem::path& path);
/// Nothing for other schemes.
std::optional<std::filesystem::path> uriToPath(std::string_view uri);

} // namespace b2op::lsp
