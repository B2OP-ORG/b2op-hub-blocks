#pragma once

#include "base/Json.h"

#include <optional>
#include <string>
#include <string_view>

// Values the way JavaScript converts them, so files keep the form Blockly gives them.
namespace b2op::blocks
{

/// String(number): "5", "0.1", "1e+21", "NaN", "Infinity".
std::string jsNumberToString(double value);
/// Number(text) for what number fields accept; nothing for NaN.
std::optional<double> jsStringToNumber(std::string_view text);
/// String(value) of a JSON value.
std::string jsString(const base::Json& value);
/// A JSON number that JSON.stringify() would write the same way: whole numbers without ".0".
base::Json jsonNumber(double value);

} // namespace b2op::blocks
