#include "base/Version.h"

#include <fmt/format.h>

#include <charconv>

namespace b2op::base
{

namespace
{

bool isDigit(char c)
{
    return c >= '0' && c <= '9';
}

bool isSuffixChar(char c)
{
    return isDigit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-';
}

/// Reads a number at the start of `text` and removes it.
std::optional<int> takeNumber(std::string_view& text)
{
    int value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || !isDigit(text.front()))
        return std::nullopt;
    text.remove_prefix(static_cast<std::size_t>(end - text.data()));
    return value;
}

/// Reads a version at the start of `text` and removes it. `parts` is the count of numbers.
std::optional<Version> takeVersion(std::string_view& text, int& parts)
{
    Version version;
    int* const numbers[] = {&version.major, &version.minor, &version.patch};
    parts = 0;
    for (int* number : numbers)
    {
        std::string_view rest = text;
        if (parts > 0)
        {
            if (!rest.starts_with('.'))
                break;
            rest.remove_prefix(1);
        }
        if (rest.empty())
            break;
        const std::optional<int> value = takeNumber(rest);
        if (!value)
            break;
        *number = *value;
        text = rest;
        ++parts;
    }
    if (parts == 0)
        return std::nullopt;
    if (text.size() > 1 && text[0] == '-' && isSuffixChar(text[1]))
    {
        std::size_t end = 1;
        while (end < text.size() && isSuffixChar(text[end]))
            ++end;
        version.preRelease = text.substr(1, end - 1);
        text.remove_prefix(end);
    }
    return version;
}

} // namespace

std::optional<Version> Version::parse(std::string_view text)
{
    int parts = 0;
    std::optional<Version> version = takeVersion(text, parts);
    return text.empty() ? version : std::nullopt;
}

std::optional<Version> Version::find(std::string_view text)
{
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        // Only at the start of a number, so that "14.2" is not read as "4.2".
        if (!isDigit(text[i]) || (i > 0 && (isDigit(text[i - 1]) || text[i - 1] == '.')))
            continue;
        std::string_view rest = text.substr(i);
        int parts = 0;
        std::optional<Version> version = takeVersion(rest, parts);
        if (version && parts >= 2)
            return version;
    }
    return std::nullopt;
}

std::string Version::toString() const
{
    return fmt::format("{}.{}.{}{}{}", major, minor, patch, preRelease.empty() ? "" : "-", preRelease);
}

std::strong_ordering operator<=>(const Version& a, const Version& b)
{
    if (const auto order = a.major <=> b.major; order != 0)
        return order;
    if (const auto order = a.minor <=> b.minor; order != 0)
        return order;
    if (const auto order = a.patch <=> b.patch; order != 0)
        return order;
    if (a.preRelease.empty() || b.preRelease.empty())
        return a.preRelease.empty() <=> b.preRelease.empty();
    return a.preRelease <=> b.preRelease;
}

} // namespace b2op::base
