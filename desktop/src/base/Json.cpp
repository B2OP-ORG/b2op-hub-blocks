#include "base/Json.h"

#include "base/ErrorKeys.h"
#include "base/Files.h"
#include "base/Strings.h"

#include <fmt/format.h>

namespace b2op::base
{

Result<Json> parseJson(std::string_view text)
{
    try
    {
        return Json::parse(text);
    }
    catch (const Json::exception& exception)
    {
        return fail(errors::kInvalidJson, exception.what());
    }
}

std::string formatJson(const Json& value)
{
    // "replace" instead of an exception for text that is not valid UTF-8.
    return value.dump(2, ' ', false, Json::error_handler_t::replace) + '\n';
}

Result<Json> readJsonFile(const std::filesystem::path& file)
{
    const Result<std::string> text = readFile(file);
    if (!text)
        return fail(text.error());
    Result<Json> value = parseJson(*text);
    if (!value)
        value.error().detail = fmt::format("{}: {}", pathToUtf8(file), value.error().detail);
    return value;
}

Result<> writeJsonFile(const std::filesystem::path& file, const Json& value)
{
    return writeFile(file, formatJson(value));
}

} // namespace b2op::base
