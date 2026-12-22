#pragma once

#include <optional>
#include <string>
#include <string_view>

// Text helpers of Blockly's Python generator and of JavaScript, as the code generator needs
// them to write what the web app writes.
namespace b2op::blocks::py
{

/// PythonGenerator.quote_(): a Python string literal, quoted like CPython's repr().
std::string quote(std::string_view text);
/// Names.safeName(): a name made of word characters ("unnamed" for an empty one).
std::string safeName(std::string_view name);
/// Blockly's utils.string.isNumber(): an optional minus, digits, optional decimals.
bool isNumber(std::string_view text);
/// JavaScript's parseInt(text, 10); nothing for NaN.
std::optional<double> parseInt(std::string_view text);
/// CodeGenerator.prefixLines(): `prefix` before every line (not after a final line break).
std::string prefixLines(std::string_view text, std::string_view prefix);
/// Blockly's utils.string.wrap(): lines longer than `limit` broken between words.
std::string wrap(std::string_view text, int limit);
/// Length in UTF-16 units, as JavaScript counts.
int jsLength(std::string_view text);
/// Leading and trailing whitespace removed (String.prototype.trim(), for ASCII whitespace).
std::string_view trim(std::string_view text);
/// Trailing whitespace removed (text.replace(/\s+$/, "")).
std::string_view trimEnd(std::string_view text);
/// ASCII lower case (Blockly compares names with toLowerCase()).
std::string lower(std::string_view text);
/// Whether `c` is \w in a JavaScript regular expression.
inline bool isWord(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}
/// Whether the whole text matches /^\w+$/.
bool isWordText(std::string_view text);

} // namespace b2op::blocks::py
