#pragma once

#include <expected>
#include <string>
#include <utility>
#include <vector>

namespace b2op::base
{

/// What went wrong, for the user and for the log.
struct Error
{
    /// Key in the translation catalogs (see ErrorKeys.h).
    std::string key;
    /// Technical detail in English: system error text, file name, program output.
    std::string detail;
    /// Values for the {{placeholders}} of the translated message.
    std::vector<std::pair<std::string, std::string>> values;
};

/// Return type of every function that can fail. Result<> carries no value.
template <class T = void>
using Result = std::expected<T, Error>;

/// `return fail(errors::kFileRead, "...");`
[[nodiscard]] inline std::unexpected<Error> fail(std::string key, std::string detail = {},
                                                 std::vector<std::pair<std::string, std::string>> values = {})
{
    return std::unexpected(Error{std::move(key), std::move(detail), std::move(values)});
}

/// Passes the error of another result on: `if (!r) return fail(r.error());`
[[nodiscard]] inline std::unexpected<Error> fail(Error error)
{
    return std::unexpected(std::move(error));
}

} // namespace b2op::base
