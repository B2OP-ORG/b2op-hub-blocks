#include "i18n/Translations.h"

#include "TestSupport.h"
#include "base/ErrorKeys.h"
#include "base/Files.h"
#include "base/Json.h"
#include "base/Paths.h"
#include "base/Strings.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <regex>

using namespace b2op;
using i18n::Translations;
namespace fs = std::filesystem;

namespace
{

Translations small()
{
    const test::TemporaryDirectory directory;
    REQUIRE(base::writeFile(directory.path() / "languages.json",
                            R"([{"code":"en","name":"English"},{"code":"hu","name":"Magyar"}])"));
    REQUIRE(base::writeFile(directory.path() / "en.json",
                            R"({"ok":"OK","only":"English only","hi":"Hello {{name}}, {{name}}! {{x}}.",
                                "files_one":"{{count}} file","files_other":"{{count}} files in {{dir}}"})"));
    REQUIRE(base::writeFile(directory.path() / "hu.json",
                            R"({"ok":"Rendben","files_one":"egy fájl","files_other":"{{count}} fájl"})"));
    return Translations::load(directory.path()).value();
}

Translations real()
{
    return Translations::load(*base::locatePaths().value().resources / "generated" / "i18n").value();
}

} // namespace

TEST_CASE("Texts, values and plurals")
{
    Translations t = small();
    CHECK(t.text("ok") == "OK");
    CHECK(t.text("hi", {{"name", "Ő{{x}}"}, {"x", 5}}) == "Hello Ő{{x}}, Ő{{x}}! 5.");
    CHECK(t.text("files", {{"count", 1}}) == "1 file");
    CHECK(t.text("files", {{"count", 0}, {"dir", "/sd"}}) == "0 files in /sd");
    CHECK(t.text("files", {{"count", 12}, {"dir", "/sd"}}) == "12 files in /sd");
}

TEST_CASE("Switching the language, with English as fallback")
{
    Translations t = small();
    t.setLanguage("hu");
    CHECK(t.language() == "hu");
    CHECK(t.text("ok") == "Rendben");
    CHECK(t.text("files", {{"count", 1}}) == "egy fájl");
    CHECK(t.text("only") == "English only");
    CHECK(t.find("only") == nullptr);
    t.setLanguage("xx");
    CHECK(t.language() == "en");
}

TEST_CASE("A missing text shows its key")
{
    const Translations t = small();
    const std::string& first = t.text("no.such.key");
    CHECK(first == "no.such.key");
    CHECK(&t.text("no.such.key") == &first);
    CHECK(t.text("no.such.key", {{"count", 2}}) == "no.such.key");
}

TEST_CASE("Damaged catalogs are an error")
{
    const test::TemporaryDirectory directory;
    CHECK_FALSE(Translations::load(directory.path()));
    REQUIRE(base::writeFile(directory.path() / "languages.json", R"([{"code":"en","name":"English"}])"));
    REQUIRE(base::writeFile(directory.path() / "en.json", "{"));
    CHECK(Translations::load(directory.path()).error().key == base::errors::kInvalidJson);
}

TEST_CASE("Every text the program uses exists in every language")
{
    const Translations t = real();
    REQUIRE(t.languages().size() >= 2);

    // Any literal in the sources that looks like a key of a section in the catalog.
    const std::regex literal(
        R"re("((?:desktop|common|components|settings|sidebar|console|device|deviceErrors|deviceFiles|devices|inspector|runs)\.[A-Za-z0-9_.]+)")re");
    std::size_t found = 0;
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(B2OP_SOURCE_DIR))
    {
        if (entry.path().extension() != ".cpp" && entry.path().extension() != ".h")
            continue;
        const std::string source = base::readFile(entry.path()).value();
        for (std::sregex_iterator match(source.begin(), source.end(), literal), end; match != end; ++match)
        {
            const std::string key = (*match)[1];
            // File names, and the beginning of keys that are put together.
            if (key.ends_with(".json") || key.ends_with('.'))
                continue;
            ++found;
            for (const i18n::Language& language : t.languages())
            {
                CAPTURE(entry.path().filename().string());
                CAPTURE(language.code);
                CAPTURE(key);
                CHECK((t.has(language.code, key) || t.has(language.code, key + "_other")));
            }
        }
    }
    CHECK(found > 20);
}

TEST_CASE("Hungarian is complete for the desktop texts")
{
    const Translations t = real();
    const base::Json english =
        base::readJsonFile(*base::locatePaths().value().resources / "generated" / "i18n" / "en.json").value();
    for (const auto& [key, text] : english.items())
    {
        if (!key.starts_with("desktop."))
            continue;
        CAPTURE(key);
        CHECK(t.has("hu", key));
    }
}

TEST_CASE("Errors become sentences")
{
    i18n::setTranslations(real());
    const base::Error error = base::fail(base::errors::kToolTooOld, "detail",
                                         {{"tool", "python3"}, {"version", "3.8.1"}, {"needed", "3.10+"}})
                                  .error();
    CHECK(i18n::tr(error) == "python3 3.8.1 is too old. Needed: 3.10+.");
    i18n::translations().setLanguage("hu");
    CHECK(i18n::tr("desktop.editor.quitBody", {{"count", 2}}) ==
          "2 fájlnak vannak mentetlen módosításai. Ezek elvesznek.");
    i18n::translations().setLanguage("en");
}
