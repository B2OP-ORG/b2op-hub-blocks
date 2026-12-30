#include "i18n/Translations.h"

#include "base/Json.h"
#include "base/Log.h"
#include "base/Strings.h"

#include <span>
#include <utility>

namespace b2op::i18n
{

namespace
{

std::string fill(std::string_view text, std::span<const Value> values)
{
    std::string result;
    while (true)
    {
        const std::size_t open = text.find("{{");
        const std::size_t close = open == std::string_view::npos ? open : text.find("}}", open);
        if (close == std::string_view::npos)
            return result.append(text);
        const std::string_view name = text.substr(open + 2, close - open - 2);
        result.append(text.substr(0, open));
        for (const Value& value : values)
        {
            if (value.name == name)
                result.append(value.value);
        }
        text.remove_prefix(close + 2);
    }
}

} // namespace

base::Result<Translations> Translations::load(const std::filesystem::path& directory)
{
    Translations result;
    const base::Result<base::Json> languages = base::readJsonFile(directory / "languages.json");
    if (!languages)
        return base::fail(languages.error());
    for (const base::Json& entry : *languages)
    {
        Language language{entry.value("code", ""), entry.value("name", "")};
        const base::Result<base::Json> messages =
            base::readJsonFile(directory / base::pathFromUtf8(language.code + ".json"));
        if (!messages)
            return base::fail(messages.error());
        Catalog& catalog = result.m_catalogs[language.code];
        for (const auto& [key, text] : messages->items())
        {
            if (text.is_string())
                catalog.emplace(key, text.get<std::string>());
        }
        result.m_languages.push_back(std::move(language));
    }
    return result;
}

void Translations::setLanguage(std::string_view code)
{
    m_language = m_catalogs.contains(code) ? code : kEnglish;
}

const std::string* Translations::find(std::string_view key) const
{
    const auto catalog = m_catalogs.find(m_language);
    if (catalog == m_catalogs.end())
        return nullptr;
    const auto found = catalog->second.find(key);
    return found == catalog->second.end() ? nullptr : &found->second;
}

bool Translations::has(std::string_view language, std::string_view key) const
{
    const auto catalog = m_catalogs.find(language);
    return catalog != m_catalogs.end() && catalog->second.contains(key);
}

const std::string* Translations::lookUp(std::string_view key) const
{
    if (const std::string* text = find(key))
        return text;
    const auto english = m_catalogs.find(kEnglish);
    if (english == m_catalogs.end())
        return nullptr;
    const auto found = english->second.find(key);
    if (found == english->second.end())
        return nullptr;
    if (m_missing.emplace(key).second)
        base::log::warning("No text for \"{}\" in \"{}\"", key, m_language);
    return &found->second;
}

const std::string& Translations::missing(std::string_view key) const
{
    const auto [entry, isNew] = m_missing.emplace(key);
    if (isNew)
        base::log::warning("No text for \"{}\"", key);
    return *entry;
}

const std::string& Translations::text(std::string_view key) const
{
    const std::string* text = lookUp(key);
    return text ? *text : missing(key);
}

std::string Translations::text(std::string_view key, std::initializer_list<Value> values) const
{
    const std::string* text = nullptr;
    for (const Value& value : values)
    {
        // The rule of both English and Hungarian.
        if (value.name == "count" && value.number)
            text = lookUp(std::string(key) + (*value.number == 1 ? "_one" : "_other"));
    }
    if (!text)
        text = &this->text(key);
    return fill(*text, values);
}

namespace
{

Translations& instance()
{
    static Translations translations;
    return translations;
}

} // namespace

void setTranslations(Translations translations)
{
    instance() = std::move(translations);
}

Translations& translations()
{
    return instance();
}

const std::string& tr(std::string_view key)
{
    return instance().text(key);
}

std::string tr(std::string_view key, std::initializer_list<Value> values)
{
    return instance().text(key, values);
}

std::string tr(const base::Error& error)
{
    std::vector<Value> values;
    for (const auto& [name, value] : error.values)
        values.emplace_back(name, value);
    return fill(tr(error.key), values);
}

} // namespace b2op::i18n
