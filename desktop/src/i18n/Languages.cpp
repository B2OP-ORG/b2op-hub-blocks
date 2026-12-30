#include "i18n/Languages.h"

#include <algorithm>
#include <optional>

namespace b2op::i18n
{

namespace
{

std::string lowerCase(std::string_view text)
{
    std::string result(text);
    for (char& c : result)
    {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
        else if (c == '_') // "hu_HU", as in LANG
            c = '-';
    }
    return result;
}

std::string_view baseOf(std::string_view tag)
{
    return tag.substr(0, tag.find('-'));
}

} // namespace

std::string resolveLanguage(std::string_view setting, std::span<const std::string> preferred,
                            std::span<const Language> available)
{
    const auto find = [&](auto&& matches) -> std::optional<std::string> {
        const auto found =
            std::ranges::find_if(available, [&](const Language& l) { return matches(lowerCase(l.code)); });
        return found == available.end() ? std::nullopt : std::optional(found->code);
    };

    if (!setting.empty() && setting != kAutomatic)
    {
        const std::string wanted = lowerCase(setting);
        if (auto exact = find([&](const std::string& code) { return code == wanted; }))
            return *exact;
    }
    for (const std::string& tag : preferred)
    {
        const std::string wanted = lowerCase(tag);
        const std::string_view base = baseOf(wanted);
        if (auto exact = find([&](const std::string& code) { return code == wanted; }))
            return *exact;
        if (auto plain = find([&](const std::string& code) { return code == base; }))
            return *plain;
        if (auto sibling = find([&](const std::string& code) { return baseOf(code) == base; }))
            return *sibling;
    }
    return std::string(kEnglish);
}

} // namespace b2op::i18n
