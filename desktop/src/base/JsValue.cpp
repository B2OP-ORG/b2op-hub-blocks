#include "base/JsValue.h"

#include <array>
#include <charconv>
#include <cmath>
#include <cstdlib>

namespace b2op::base
{

std::string jsNumberToString(double value)
{
    if (std::isnan(value))
        return "NaN";
    if (std::isinf(value))
        return value > 0 ? "Infinity" : "-Infinity";
    if (value == 0)
        return "0";
    // Shortest digits that read back as the same number, then JavaScript's layout
    // (ECMAScript Number::toString): plain between 1e-7 and 1e21, else d.ddde±x.
    std::array<char, 64> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::scientific);
    if (error != std::errc())
        return "NaN";
    std::string text(buffer.data(), end);
    const bool negative = text[0] == '-';
    if (negative)
        text.erase(0, 1);
    const std::size_t e = text.find('e');
    std::string digits = text.substr(0, e);
    const int exponent = std::atoi(text.c_str() + e + 1);
    digits.erase(std::remove(digits.begin(), digits.end(), '.'), digits.end());
    const int k = static_cast<int>(digits.size());
    const int n = exponent + 1;
    std::string out;
    if (k <= n && n <= 21)
        out = digits + std::string(static_cast<std::size_t>(n - k), '0');
    else if (0 < n && n <= 21)
        out = digits.substr(0, static_cast<std::size_t>(n)) + "." + digits.substr(static_cast<std::size_t>(n));
    else if (-6 < n && n <= 0)
        out = "0." + std::string(static_cast<std::size_t>(-n), '0') + digits;
    else
    {
        const int shown = n - 1;
        out = digits.substr(0, 1);
        if (k > 1)
            out += "." + digits.substr(1);
        out += "e";
        out += shown >= 0 ? "+" : "-";
        out += std::to_string(std::abs(shown));
    }
    return negative ? "-" + out : out;
}

std::optional<double> jsStringToNumber(std::string_view text)
{
    // Number(): surrounding white space is ignored, "" is 0, "Infinity" counts, hex too.
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; };
    while (!text.empty() && space(text.front()))
        text.remove_prefix(1);
    while (!text.empty() && space(text.back()))
        text.remove_suffix(1);
    if (text.empty())
        return 0.0;
    bool negative = false;
    std::string_view body = text;
    if (body.front() == '+' || body.front() == '-')
    {
        negative = body.front() == '-';
        body.remove_prefix(1);
    }
    if (body == "Infinity")
        return negative ? -INFINITY : INFINITY;
    if (body.size() > 2 && body[0] == '0' && (body[1] == 'x' || body[1] == 'X') && text.front() != '+' && text.front() != '-')
    {
        std::uint64_t value = 0;
        const auto [end, error] = std::from_chars(body.data() + 2, body.data() + body.size(), value, 16);
        if (error != std::errc() || end != body.data() + body.size())
            return std::nullopt;
        return static_cast<double>(value);
    }
    // Digits, an optional point and an exponent; no "inf", "nan" or hex floats.
    for (char c : body)
        if (!(std::isdigit(static_cast<unsigned char>(c)) || c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-'))
            return std::nullopt;
    if (body == "." || body.empty())
        return std::nullopt;
    double value = 0;
    const auto [end, error] = std::from_chars(body.data(), body.data() + body.size(), value);
    if (end != body.data() + body.size() || (error != std::errc() && error != std::errc::result_out_of_range))
        return std::nullopt;
    if (error == std::errc::result_out_of_range)
        value = (body.find('e') != std::string_view::npos || body.find('E') != std::string_view::npos) && body.find("e-") != std::string_view::npos ? 0.0 : INFINITY;
    return negative ? -value : value;
}

std::string jsString(const base::Json& value)
{
    if (value.is_string())
        return value.get<std::string>();
    if (value.is_boolean())
        return value.get<bool>() ? "true" : "false";
    if (value.is_number_integer())
        return std::to_string(value.get<std::int64_t>());
    if (value.is_number_unsigned())
        return std::to_string(value.get<std::uint64_t>());
    if (value.is_number_float())
        return jsNumberToString(value.get<double>());
    if (value.is_null())
        return "null";
    if (value.is_array())
    {
        std::string out;
        for (std::size_t i = 0; i < value.size(); ++i)
            out += (i ? "," : "") + (value[i].is_null() ? std::string() : jsString(value[i]));
        return out;
    }
    return "[object Object]";
}

Json jsonNumber(double value)
{
    if (!std::isfinite(value))
        return nullptr; // what JSON.stringify writes
    if (value == std::trunc(value) && std::abs(value) < 9007199254740992.0)
        return static_cast<std::int64_t>(value);
    return value;
}

std::string jsonQuote(std::string_view text)
{
    std::string out = "\"";
    for (char ch : text)
    {
        const auto c = static_cast<unsigned char>(ch);
        switch (c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        default:
            if (c < 0x20)
            {
                static constexpr char hex[] = "0123456789abcdef";
                out += "\\u00";
                out += hex[c >> 4];
                out += hex[c & 15];
            }
            else
                out += ch;
        }
    }
    return out + "\"";
}

namespace
{

void stringify(const Json& v, int indent, int depth, std::string& out)
{
    const auto newline = [&](int level) {
        if (indent <= 0)
            return;
        out += '\n';
        out.append(static_cast<std::size_t>(indent * level), ' ');
    };
    switch (v.type())
    {
    case Json::value_t::object:
    {
        if (v.empty())
        {
            out += "{}";
            return;
        }
        out += '{';
        bool first = true;
        for (const auto& [key, member] : v.items())
        {
            if (!first)
                out += ',';
            first = false;
            newline(depth + 1);
            out += jsonQuote(key);
            out += indent > 0 ? ": " : ":";
            stringify(member, indent, depth + 1, out);
        }
        newline(depth);
        out += '}';
        return;
    }
    case Json::value_t::array:
    {
        if (v.empty())
        {
            out += "[]";
            return;
        }
        out += '[';
        for (std::size_t i = 0; i < v.size(); ++i)
        {
            if (i)
                out += ',';
            newline(depth + 1);
            stringify(v[i], indent, depth + 1, out);
        }
        newline(depth);
        out += ']';
        return;
    }
    case Json::value_t::string:
        out += jsonQuote(v.get_ref<const std::string&>());
        return;
    case Json::value_t::boolean:
        out += v.get<bool>() ? "true" : "false";
        return;
    case Json::value_t::number_integer:
        out += std::to_string(v.get<std::int64_t>());
        return;
    case Json::value_t::number_unsigned:
        out += std::to_string(v.get<std::uint64_t>());
        return;
    case Json::value_t::number_float:
    {
        // Infinity and NaN are null in JSON.
        const double d = v.get<double>();
        out += std::isfinite(d) ? jsNumberToString(d) : "null";
        return;
    }
    default:
        out += "null";
        return;
    }
}

} // namespace

std::string jsonStringify(const Json& value, int indent)
{
    std::string out;
    stringify(value, indent, 0, out);
    return out;
}

} // namespace b2op::base
