#include "i18n/Languages.h"

#include <doctest/doctest.h>

using b2op::i18n::Language;
using Tags = std::vector<std::string>;

TEST_CASE("The language follows the setting, then the system, then English")
{
    const std::vector<Language> available{{"en", ""}, {"hu", ""}, {"pt-BR", ""}};
    const auto resolve = [&](const char* setting, const Tags& preferred) {
        return b2op::i18n::resolveLanguage(setting, preferred, available);
    };
    CHECK(resolve("hu", {"en-US"}) == "hu");
    CHECK(resolve("pt-br", {}) == "pt-BR");
    CHECK(resolve("auto", {"de-DE", "hu-HU", "en"}) == "hu");
    CHECK(resolve("auto", {"hu_HU"}) == "hu");
    CHECK(resolve("xx", {"pt-PT"}) == "pt-BR");
    CHECK(resolve("", {"en-GB"}) == "en");
    CHECK(resolve("auto", {"ja"}) == "en");
    CHECK(resolve("auto", {}) == "en");
}
