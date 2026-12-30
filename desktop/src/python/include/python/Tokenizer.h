#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Python highlighting, one line at a time. A line's tokens depend only on its text and the
// state the line before ended in, so an editor colours again only the lines that changed and
// those after them whose starting state changed.
namespace b2op::python
{

/// What a piece of code is, for colouring. The names follow TextMate scopes loosely.
enum class Token : std::uint8_t
{
    Text,           ///< whitespace and anything unknown
    Identifier,     ///< a plain name
    Keyword,        ///< def, class, lambda, global, …
    Control,        ///< if, for, return, import, …
    WordOperator,   ///< and, or, not, is, in
    Constant,       ///< None, True, False, Ellipsis, __debug__
    Self,           ///< self, cls
    BuiltinFunction,///< print, len, range, …
    BuiltinType,    ///< int, str, list, Exception, …
    FunctionName,   ///< after def, and names that are called
    ClassName,      ///< after class
    Decorator,      ///< @name, also dotted
    Number,
    String,
    Escape,         ///< \n in a string, {{ in an f-string
    FormatBrace,    ///< the braces around an f-string's expression
    Comment,
    Operator,       ///< + - * / = < > … and -> :=
    Punctuation,    ///< , : ; .
    Bracket,        ///< ( ) [ ] { }
};
inline constexpr std::size_t kTokenCount = static_cast<std::size_t>(Token::Bracket) + 1;
/// Stable names, e.g. for theme files and tests.
std::string_view tokenName(Token token);

/// Where a line ends: 0 in code, 1…8 inside a triple-quoted string that goes on.
using LineState = std::uint8_t;
inline constexpr LineState kMaxLineState = 8;

/// Colours one line (without its line break): `tokens` gets one entry per code point. Returns
/// the state at the end of the line, which is the state of the next one.
LineState tokenizeLine(std::u32string_view line, LineState state, std::span<Token> tokens);

/// A run of code points of the same token.
struct Span
{
    std::uint32_t line = 0;
    std::uint32_t start = 0; ///< in code points
    std::uint32_t length = 0;
    Token token = Token::Text;
};
/// The whole text (UTF-8), runs of whitespace left out. For tests and tools.
std::vector<Span> tokenize(std::string_view utf8);

/// UTF-8 → code points. Broken bytes become U+FFFD.
std::u32string toCodePoints(std::string_view utf8);

} // namespace b2op::python
