#include "BlocksTestSupport.h"

#include "i18n/Translations.h"

#include <map>
#include <stdexcept>

namespace b2op::blocks::test
{

namespace
{

/// The app's catalogs, for texts like "every hub" in fields.
const bool translations = [] {
    i18n::setTranslations(i18n::Translations::load(std::filesystem::path(B2OP_SOURCE_DIR) / "data" / "generated" / "i18n").value());
    return true;
}();

} // namespace

std::shared_ptr<const Library> library(const std::string& language)
{
    static std::map<std::string, std::shared_ptr<const Library>> cache;
    auto& slot = cache[language];
    if (!slot)
    {
        auto loaded = Library::load(dataDir(), language);
        if (!loaded)
            throw std::runtime_error(loaded.error().detail);
        slot = *loaded;
    }
    return slot;
}

base::Json readSample(const std::string& name)
{
    return base::readJsonFile(dataDir() / "samples" / (name + ".json")).value();
}

} // namespace b2op::blocks::test
