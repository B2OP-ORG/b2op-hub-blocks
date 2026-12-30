#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace b2op::i18n
{

struct Language
{
    /// BCP 47 tag: "en", "hu", "pt-BR".
    std::string code;
    /// The language's own name.
    std::string name;
};

/// Settings value for "follow the system".
inline constexpr std::string_view kAutomatic = "auto";
/// Source of all texts, and the fallback for missing ones.
inline constexpr std::string_view kEnglish = "en";

/// The language to show: the setting if it is available, otherwise the first of the user's
/// preferred languages that is (exact tag first, then "pt-PT" → "pt" → "pt-BR"), otherwise
/// English. Same rules as resolveLanguage() in the web app.
std::string resolveLanguage(std::string_view setting, std::span<const std::string> preferred,
                            std::span<const Language> available);

} // namespace b2op::i18n
