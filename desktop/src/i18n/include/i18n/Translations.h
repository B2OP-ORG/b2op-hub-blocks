#pragma once

#include "base/Result.h"
#include "i18n/Languages.h"

#include <concepts>
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// Texts from the web app's catalogs, exported to data/generated/i18n/. Of i18next's features
// tr() has the two that the catalogs use: {{name}} values, and plurals with the forms "one"
// and "other". The export fails on anything else (scripts/export-desktop.mjs).
//
// Everything here belongs to the main thread.
namespace b2op::i18n
{

/// Value for a {{placeholder}}.
struct Value
{
    Value(std::string_view placeholder, std::string_view text) : name(placeholder), value(text) {}
    Value(std::string_view placeholder, const std::string& text) : name(placeholder), value(text) {}
    Value(std::string_view placeholder, const char* text) : name(placeholder), value(text) {}
    template <std::integral T>
    Value(std::string_view placeholder, T n)
        : name(placeholder), value(std::to_string(n)), number(static_cast<long long>(n))
    {
    }

    std::string_view name;
    std::string value;
    std::optional<long long> number;
};

class Translations
{
  public:
    /// Reads all catalogs from a folder with languages.json, en.json, ….
    static base::Result<Translations> load(const std::filesystem::path& directory);

    const std::vector<Language>& languages() const { return m_languages; }
    const std::string& language() const { return m_language; }
    /// Unknown codes select English.
    void setLanguage(std::string_view code);

    /// The text in the current language, else in English, else the key itself.
    const std::string& text(std::string_view key) const;
    /// Same with values. A value called "count" also selects between <key>_one and <key>_other.
    std::string text(std::string_view key, std::initializer_list<Value> values) const;
    /// Text in the current language only.
    const std::string* find(std::string_view key) const;
    bool has(std::string_view language, std::string_view key) const;

  private:
    struct Hash
    {
        using is_transparent = void;
        std::size_t operator()(std::string_view text) const { return std::hash<std::string_view>{}(text); }
    };
    using Catalog = std::unordered_map<std::string, std::string, Hash, std::equal_to<>>;

    const std::string* lookUp(std::string_view key) const;
    const std::string& missing(std::string_view key) const;

    std::vector<Language> m_languages;
    std::unordered_map<std::string, Catalog, Hash, std::equal_to<>> m_catalogs;
    std::string m_language{kEnglish};
    /// Keys without a text. Also what text() returns references to for them.
    mutable std::unordered_set<std::string> m_missing;
};

/// The app's translations, used by tr(). Set once at the start.
void setTranslations(Translations translations);
Translations& translations();

/// The text for a key, e.g. tr("common.ok"). The reference stays valid.
const std::string& tr(std::string_view key);
/// tr("projects.fileCount", {{"count", 3}})
std::string tr(std::string_view key, std::initializer_list<Value> values);
/// Sentence for the user, without the technical detail.
std::string tr(const base::Error& error);

} // namespace b2op::i18n
