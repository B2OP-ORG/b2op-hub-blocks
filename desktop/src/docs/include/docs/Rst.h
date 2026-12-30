#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace b2op::docs
{

/// The address for a name in a docstring, or nothing if it has none.
using LinkResolver = std::function<std::optional<std::string>(std::string_view name)>;

/// A docstring (reStructuredText and Google style, as in the stubs) as Markdown. Ported from
/// src/docs/rst.ts; gives the same text.
std::string rstToMarkdown(std::string_view doc, const LinkResolver& resolve = {});

} // namespace b2op::docs
