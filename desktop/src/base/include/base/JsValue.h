#pragma once

#include "base/Json.h"

#include <optional>
#include <string>
#include <string_view>

// Values the way JavaScript converts them, so files keep the form Blockly gives them.
namespace b2op::base
{

/// String(number): "5", "0.1", "1e+21", "NaN", "Infinity".
std::string jsNumberToString(double value);
/// Number(text) for what number fields accept; nothing for NaN.
std::optional<double> jsStringToNumber(std::string_view text);
/// String(value) of a JSON value.
std::string jsString(const Json& value);
/// JSON.stringify() of a string: escapes as JavaScript does, other characters as they are.
std::string jsonQuote(std::string_view text);
/// JSON.stringify(value, null, indent): numbers as JavaScript writes them, members in order.
std::string jsonStringify(const Json& value, int indent = 0);
/// A JSON number that JSON.stringify() would write the same way: whole numbers without ".0".
Json jsonNumber(double value);

} // namespace b2op::base
