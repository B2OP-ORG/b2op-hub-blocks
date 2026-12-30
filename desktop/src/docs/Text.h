#pragma once

#include "base/Strings.h"

#include <string>
#include <string_view>
#include <vector>

// Small helpers that behave as the JavaScript they stand for, on ASCII.
namespace b2op::docs
{

constexpr bool isSpace(char c)
{
    return c == ' ' || (c >= '\t' && c <= '\r');
}

/// \w
constexpr bool isWord(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

inline std::string_view trimStart(std::string_view s)
{
    while (!s.empty() && isSpace(s.front()))
        s.remove_prefix(1);
    return s;
}

inline std::string_view trimEnd(std::string_view s)
{
    while (!s.empty() && isSpace(s.back()))
        s.remove_suffix(1);
    return s;
}

inline std::string_view trimBoth(std::string_view s)
{
    return trimEnd(trimStart(s));
}

inline std::size_t indentOf(std::string_view line)
{
    return line.size() - trimStart(line).size();
}

/// \w+ at the start.
inline std::string_view leadingWord(std::string_view s)
{
    std::size_t n = 0;
    while (n < s.size() && isWord(s[n]))
        ++n;
    return s.substr(0, n);
}

inline void replaceAll(std::string& text, std::string_view from, std::string_view to)
{
    for (std::size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size())
        text.replace(at, from.size(), to);
}

template <class Texts>
std::string join(const Texts& parts, std::string_view between)
{
    std::string out;
    bool first = true;
    for (const auto& part : parts)
    {
        if (!first)
            out += between;
        first = false;
        out += part;
    }
    return out;
}

} // namespace b2op::docs
