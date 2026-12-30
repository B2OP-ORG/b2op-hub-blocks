#pragma once

#include "base/Result.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>
#include <string_view>

namespace b2op::base
{

/// Always the ordered variant: files shared with the web app keep their key order.
using Json = nlohmann::ordered_json;

Result<Json> parseJson(std::string_view text);
/// Same layout as the web app's JSON.stringify(value, null, 2), plus a final line break.
std::string formatJson(const Json& value);

Result<Json> readJsonFile(const std::filesystem::path& file);
Result<> writeJsonFile(const std::filesystem::path& file, const Json& value);

} // namespace b2op::base
